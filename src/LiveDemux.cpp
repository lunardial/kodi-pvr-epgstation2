/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#include "LiveDemux.h"

#include "Mpeg2Field.h"
#include "mpegts/debug.h"

#include <chrono>
#include <cstring>

#include <kodi/General.h>

namespace epgstation2
{

namespace
{
constexpr size_t kReadChunk = 64 * 1024;
// Data already handed to the parser is dropped once this much has piled up in front.
constexpr size_t kKeepBehind = 512 * 1024;
// Packets waiting for Kodi; reading pauses beyond this (Kodi reads much faster than
// the broadcast arrives, so this only matters if playback is stuck).
constexpr size_t kMaxQueuedPackets = 8000;
// How long OpenLiveStream() may wait for the first key frame.
constexpr auto kOpenTimeout = std::chrono::seconds(6);
constexpr uint16_t kNoPid = 0xffff;

void TsDemuxLog(int level, char* msg)
{
  if (!msg)
    return;
  size_t len = std::strlen(msg);
  if (len > 0 && msg[len - 1] == '\n')
    msg[len - 1] = '\0';
  kodi::Log(level == DEMUX_DBG_ERROR ? ADDON_LOG_ERROR : ADDON_LOG_DEBUG, "TSDemux: %s", msg);
}

bool IsVideo(TSDemux::STREAM_TYPE type)
{
  switch (type)
  {
    case TSDemux::STREAM_TYPE_VIDEO_MPEG1:
    case TSDemux::STREAM_TYPE_VIDEO_MPEG2:
    case TSDemux::STREAM_TYPE_VIDEO_H264:
    case TSDemux::STREAM_TYPE_VIDEO_HEVC:
      return true;
    default:
      return false;
  }
}

bool IsAudio(TSDemux::STREAM_TYPE type)
{
  switch (type)
  {
    case TSDemux::STREAM_TYPE_AUDIO_MPEG1:
    case TSDemux::STREAM_TYPE_AUDIO_MPEG2:
    case TSDemux::STREAM_TYPE_AUDIO_AAC:
    case TSDemux::STREAM_TYPE_AUDIO_AAC_ADTS:
    case TSDemux::STREAM_TYPE_AUDIO_AAC_LATM:
    case TSDemux::STREAM_TYPE_AUDIO_AC3:
    case TSDemux::STREAM_TYPE_AUDIO_EAC3:
      return true;
    default:
      return false;
  }
}

double ToStreamTime(int64_t pts)
{
  if (pts == PTS_UNSET)
    return STREAM_NOPTS_VALUE;
  return static_cast<double>(pts) * STREAM_TIME_BASE / PTS_TIME_BASE;
}
} // namespace

LiveDemux::LiveDemux(kodi::addon::CInstancePVRClient& client) : m_client(client)
{
  TSDemux::DBGLevel(DEMUX_DBG_ERROR);
  TSDemux::SetDBGMsgCallback(TsDemuxLog);
}

LiveDemux::~LiveDemux()
{
  Close();
}

bool LiveDemux::Open(const std::string& url)
{
  Close();

  const auto started = std::chrono::steady_clock::now();
  auto file = std::make_unique<kodi::vfs::CFile>();
  if (!file->OpenFile(url, ADDON_READ_NO_CACHE))
  {
    kodi::Log(ADDON_LOG_ERROR, "Failed to open live stream %s", url.c_str());
    return false;
  }

  m_file = std::move(file);
  m_buffer.clear();
  m_bufferPos = 0;
  {
    std::lock_guard<std::mutex> lock(m_streamsMutex);
    m_properties.clear();
    m_videoPid = kNoPid;
    m_audioPid = kNoPid;
    m_hasStreams = false;
    m_videoInfo = false;
    m_audioInfo = false;
    m_started = false;
    m_startPts = PTS_UNSET;
    m_videoAligned = false;
    m_audioAligned = false;
    m_videoIsMpeg2 = false;
  }
  m_fieldPending = false;
  m_fieldData.clear();
  m_context = std::make_unique<TSDemux::AVContext>(this, 0, 0);
  m_stop = false;
  m_thread = std::thread([this] { Process(); });

  // Kodi asks for the stream properties right after this returns: wait until the
  // first key frame has been parsed so that they are complete.
  bool ready = false;
  {
    std::unique_lock<std::mutex> lock(m_streamsMutex);
    ready = m_streamsReady.wait_for(lock, kOpenTimeout,
                                    [this] { return m_started || m_stop.load(); }) &&
            m_started;
  }

  const double waited =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
  if (!ready)
  {
    kodi::Log(ADDON_LOG_ERROR, "Live stream did not start within %.1f s: %s", waited,
              url.c_str());
    Close();
    return false;
  }
  kodi::Log(ADDON_LOG_DEBUG, "Live demux started in %.2f s (video pid %d, audio pid %d)", waited,
            m_videoPid == kNoPid ? -1 : m_videoPid, m_audioPid == kNoPid ? -1 : m_audioPid);
  return true;
}

void LiveDemux::Close()
{
  Abort();
  if (m_thread.joinable())
    m_thread.join();
  Flush();
  m_context.reset();
  if (m_file)
    m_file->Close();
  m_file.reset();
  m_buffer.clear();
  m_buffer.shrink_to_fit();
}

void LiveDemux::Abort()
{
  m_stop = true;
  m_queueChanged.notify_all();
  m_streamsReady.notify_all();
}

void LiveDemux::Flush()
{
  std::lock_guard<std::mutex> lock(m_queueMutex);
  for (DEMUX_PACKET* packet : m_queue)
    m_client.FreeDemuxPacket(packet);
  m_queue.clear();
  m_queueChanged.notify_all();
}

bool LiveDemux::GetStreamProperties(std::vector<kodi::addon::PVRStreamProperties>& properties)
{
  std::lock_guard<std::mutex> lock(m_streamsMutex);
  properties = m_properties;
  return !m_properties.empty();
}

DEMUX_PACKET* LiveDemux::Read()
{
  {
    std::unique_lock<std::mutex> lock(m_queueMutex);
    m_queueChanged.wait_for(lock, std::chrono::milliseconds(100),
                            [this] { return !m_queue.empty() || m_stop.load(); });
    if (!m_queue.empty())
    {
      DEMUX_PACKET* packet = m_queue.front();
      m_queue.pop_front();
      m_queueChanged.notify_all();
      return packet;
    }
  }
  // Nothing yet: an empty packet tells Kodi to ask again.
  return m_client.AllocateDemuxPacket(0);
}

bool LiveDemux::ReadAV(uint64_t pos, unsigned char* buffer, size_t len)
{
  // A live stream can only be read forward.
  if (pos < m_bufferPos)
    return false;

  // Drop what the parser has moved past.
  const size_t behind = static_cast<size_t>(pos - m_bufferPos);
  if (behind > kKeepBehind && behind <= m_buffer.size())
  {
    m_buffer.erase(m_buffer.begin(), m_buffer.begin() + static_cast<std::ptrdiff_t>(behind));
    m_bufferPos = pos;
  }

  while (m_bufferPos + m_buffer.size() < pos + len)
  {
    if (m_stop || !m_file)
      return false;
    const size_t old = m_buffer.size();
    m_buffer.resize(old + kReadChunk);
    const ssize_t read = m_file->Read(m_buffer.data() + old, kReadChunk);
    if (read <= 0)
    {
      m_buffer.resize(old);
      kodi::Log(ADDON_LOG_DEBUG, "Live stream ended");
      return false;
    }
    m_buffer.resize(old + static_cast<size_t>(read));
  }

  std::memcpy(buffer, m_buffer.data() + (pos - m_bufferPos), len);
  return true;
}

void LiveDemux::Process()
{
  while (!m_stop)
  {
    int ret = m_context->TSResync();
    if (ret != TSDemux::AVCONTEXT_CONTINUE)
      break;

    ret = m_context->ProcessTSPacket();

    if (m_context->HasPIDStreamData())
    {
      TSDemux::ElementaryStream* es = m_context->GetPIDStream();
      TSDemux::STREAM_PKT pkt;
      while (es && !m_stop && es->GetStreamPacket(&pkt))
        HandlePacket(es, pkt);
    }

    if (m_context->HasPIDPayload())
    {
      ret = m_context->ProcessTSPayload();
      if (ret == TSDemux::AVCONTEXT_PROGRAM_CHANGE)
        SetupStreams();
    }

    if (ret == TSDemux::AVCONTEXT_TS_ERROR)
      m_context->Shift();
    else
      m_context->GoNext();
  }

  // Wake up Open() if the stream ended before it started.
  m_stop = true;
  m_streamsReady.notify_all();
  m_queueChanged.notify_all();
}

void LiveDemux::SetupStreams()
{
  // Keep the first video and the first audio stream of the program; captions and data
  // broadcasting are left out.
  TSDemux::ElementaryStream* video = nullptr;
  TSDemux::ElementaryStream* audio = nullptr;
  for (TSDemux::ElementaryStream* es : m_context->GetStreams())
  {
    if (!video && IsVideo(es->stream_type))
      video = es;
    else if (!audio && IsAudio(es->stream_type))
      audio = es;
  }

  const uint16_t videoPid = video ? video->pid : kNoPid;
  const uint16_t audioPid = audio ? audio->pid : kNoPid;

  bool changed = false;
  {
    std::lock_guard<std::mutex> lock(m_streamsMutex);
    changed = !m_hasStreams || videoPid != m_videoPid || audioPid != m_audioPid;
    if (changed)
    {
      for (TSDemux::ElementaryStream* es : m_context->GetStreams())
        if (es != video && es != audio)
          m_context->StopStreaming(es->pid);

      m_properties.clear();
      m_videoPid = videoPid;
      m_videoIsMpeg2 = video && (video->stream_type == TSDemux::STREAM_TYPE_VIDEO_MPEG2 ||
                                 video->stream_type == TSDemux::STREAM_TYPE_VIDEO_MPEG1);
      m_audioPid = audioPid;
      m_videoInfo = false;
      m_audioInfo = false;
      for (TSDemux::ElementaryStream* es : {video, audio})
      {
        if (!es)
          continue;
        const kodi::addon::PVRCodec codec = m_client.GetCodecByName(es->GetStreamCodecName());
        kodi::addon::PVRStreamProperties props;
        props.SetPID(es->pid);
        props.SetCodecId(codec.GetCodecId());
        props.SetCodecType(codec.GetCodecType());
        m_properties.push_back(props);
        kodi::Log(ADDON_LOG_DEBUG, "Live stream: pid %d %s", es->pid, es->GetStreamCodecName());
      }
      m_hasStreams = true;
    }
  }

  for (TSDemux::ElementaryStream* es : {video, audio})
  {
    if (!es)
      continue;
    m_context->StartStreaming(es->pid);
    if (es->has_stream_info)
      UpdateProperties(es);
  }

  if (changed && m_started)
    PushStreamChange();
}

void LiveDemux::UpdateProperties(TSDemux::ElementaryStream* es)
{
  std::lock_guard<std::mutex> lock(m_streamsMutex);
  for (auto& props : m_properties)
  {
    if (props.GetPID() != es->pid)
      continue;

    const TSDemux::STREAM_INFO& info = es->stream_info;
    if (info.language[0])
      props.SetLanguage(std::string(info.language, strnlen(info.language, 3)));
    if (props.GetCodecType() == PVR_CODEC_TYPE_VIDEO)
    {
      props.SetFPSScale(info.fps_scale);
      props.SetFPSRate(info.fps_rate);
      props.SetHeight(info.height);
      props.SetWidth(info.width);
      props.SetAspect(info.aspect);
      m_videoInfo = es->has_stream_info;
    }
    else if (props.GetCodecType() == PVR_CODEC_TYPE_AUDIO)
    {
      // Channels and sample rate are left out on purpose: the audio of a broadcast
      // describes itself (dual mono, 5.1, ... can change at any program or commercial),
      // and a decoder opened with fixed values fails on anything else. FFmpeg's demuxer
      // does the same.
      m_audioInfo = es->has_stream_info;
    }
    break;
  }
}

void LiveDemux::HandlePacket(TSDemux::ElementaryStream* es, const TSDemux::STREAM_PKT& pkt)
{
  if (pkt.streamChange)
  {
    UpdateProperties(es);
    // Audio format changes are handled by the decoder (see UpdateProperties).
    if (m_started && es->pid == m_videoPid)
      PushStreamChange();
  }

  {
    std::lock_guard<std::mutex> lock(m_streamsMutex);
    const bool isVideo = es->pid == m_videoPid;
    if (!isVideo && es->pid != m_audioPid)
      return;
    if (!m_started)
    {
      // The parser hands out video only from a key frame (with its sequence header) on.
      // Start there; audio from before it is of no use.
      if (!isVideo && m_videoPid != kNoPid)
        return;
      m_started = true;
      m_startPts = pkt.pts;
      m_videoAligned = !isVideo || pkt.pts == PTS_UNSET;
      m_audioAligned = isVideo ? m_audioPid == kNoPid || pkt.pts == PTS_UNSET : true;
      kodi::Log(ADDON_LOG_DEBUG, "Live stream starts at %s pts %.3f s",
                isVideo ? "video" : "audio", static_cast<double>(pkt.pts) / PTS_TIME_BASE);
      m_streamsReady.notify_all();
    }
    else if (pkt.pts != PTS_UNSET && (!m_videoAligned || !m_audioAligned))
    {
      // Video and audio of the same moment are not next to each other in a broadcast,
      // so the packets right after the key frame belong to other times: B frames shown
      // before the key frame (they need the previous pictures and cannot be decoded)
      // and audio from a little before or after. Drop what lies before the key frame,
      // otherwise Kodi starts with video and audio apart and catches up while playing.
      bool& aligned = isVideo ? m_videoAligned : m_audioAligned;
      if (!aligned)
      {
        // Video: the second field of the key frame has its time, keep it.
        const bool before = isVideo ? pkt.pts < m_startPts
                                    : pkt.pts + static_cast<int64_t>(pkt.duration) <= m_startPts;
        if (before && m_startPts - pkt.pts < 10 * PTS_TIME_BASE)
          return;
        aligned = true;
        kodi::Log(ADDON_LOG_DEBUG, "Live stream: first %s pts %.3f s (%+.3f s from start)",
                  isVideo ? "video" : "audio", static_cast<double>(pkt.pts) / PTS_TIME_BASE,
                  static_cast<double>(pkt.pts - m_startPts) / PTS_TIME_BASE);
      }
    }
  }

  if (es->pid == m_videoPid && m_videoIsMpeg2)
  {
    // Join the two fields of a field-coded frame (same time, opposite parity).
    const auto structure = mpeg2::GetPictureStructure(pkt.data, pkt.size);
    if (m_fieldPending && mpeg2::IsField(structure) &&
        static_cast<int>(structure) != m_fieldStructure && pkt.pts == m_fieldPts)
    {
      m_fieldData.insert(m_fieldData.end(), pkt.data, pkt.data + pkt.size);
      m_fieldPending = false;
      Emit(pkt.pid, m_fieldData.data(), m_fieldData.size(), m_fieldPts, m_fieldDts,
           m_fieldDuration);
      return;
    }
    if (m_fieldPending)
    {
      m_fieldPending = false;
      Emit(pkt.pid, m_fieldData.data(), m_fieldData.size(), m_fieldPts, m_fieldDts,
           m_fieldDuration);
    }
    if (mpeg2::IsField(structure))
    {
      m_fieldPending = true;
      m_fieldStructure = static_cast<int>(structure);
      m_fieldData.assign(pkt.data, pkt.data + pkt.size);
      m_fieldPts = pkt.pts;
      m_fieldDts = pkt.dts;
      m_fieldDuration = pkt.duration;
      return;
    }
  }

  Emit(pkt.pid, pkt.data, pkt.size, pkt.pts, pkt.dts, pkt.duration);
}

void LiveDemux::Emit(uint16_t pid,
                     const unsigned char* data,
                     size_t size,
                     int64_t pts,
                     int64_t dts,
                     uint64_t duration)
{
  DEMUX_PACKET* packet = m_client.AllocateDemuxPacket(static_cast<int>(size));
  if (!packet)
    return;
  if (size > 0 && data)
    std::memcpy(packet->pData, data, size);
  packet->iStreamId = static_cast<int>(pid);
  packet->iSize = static_cast<int>(size);
  packet->duration = static_cast<double>(duration) * STREAM_TIME_BASE / PTS_TIME_BASE;
  packet->dts = ToStreamTime(dts);
  packet->pts = ToStreamTime(pts);
  Push(packet);
}

void LiveDemux::PushStreamChange()
{
  DEMUX_PACKET* packet = m_client.AllocateDemuxPacket(0);
  if (!packet)
    return;
  packet->iStreamId = DEMUX_SPECIALID_STREAMCHANGE;
  Push(packet);
}

void LiveDemux::Push(DEMUX_PACKET* packet)
{
  std::unique_lock<std::mutex> lock(m_queueMutex);
  m_queueChanged.wait(lock, [this] { return m_queue.size() < kMaxQueuedPackets || m_stop.load(); });
  if (m_stop)
  {
    m_client.FreeDemuxPacket(packet);
    return;
  }
  m_queue.push_back(packet);
  m_queueChanged.notify_all();
}

} // namespace epgstation2
