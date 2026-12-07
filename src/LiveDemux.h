/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include "mpegts/tsDemuxer.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <kodi/Filesystem.h>
#include <kodi/addon-instance/PVR.h>

namespace epgstation2
{

// Live TV from Mirakurun, demultiplexed by the add-on.
//
// When Kodi demultiplexes a Japanese broadcast itself, it has to work through a dozen
// streams (captions, data broadcasting, ...) and keeps rebuilding its stream list; on
// terrestrial and BS channels this regularly ends with Kodi's 5 second start-up
// timeout. Here the add-on reads the transport stream (with the TSDemux library), keeps
// only the first video and the first audio stream, and hands Kodi ready-made packets
// starting at a key frame, together with the stream properties.
class ATTR_DLL_LOCAL LiveDemux : public TSDemux::TSDemuxer
{
public:
  explicit LiveDemux(kodi::addon::CInstancePVRClient& client);
  ~LiveDemux();

  // Opens the stream and waits (a few seconds at most) until the streams are known.
  bool Open(const std::string& url);
  void Close();
  bool IsOpen() const { return m_thread.joinable(); }

  bool GetStreamProperties(std::vector<kodi::addon::PVRStreamProperties>& properties);
  DEMUX_PACKET* Read();
  void Flush();
  void Abort();

  // TSDemux::TSDemuxer: the library reads the stream through this.
  bool ReadAV(uint64_t pos, unsigned char* buffer, size_t len) override;

private:
  void Process();
  void SetupStreams();
  void HandlePacket(TSDemux::ElementaryStream* es, const TSDemux::STREAM_PKT& pkt);
  void UpdateProperties(TSDemux::ElementaryStream* es);
  void Emit(uint16_t pid, const unsigned char* data, size_t size, int64_t pts, int64_t dts,
            uint64_t duration);
  void Push(DEMUX_PACKET* packet);
  void PushStreamChange();

  kodi::addon::CInstancePVRClient& m_client;
  std::unique_ptr<kodi::vfs::CFile> m_file;
  std::unique_ptr<TSDemux::AVContext> m_context;
  std::thread m_thread;
  std::atomic<bool> m_stop{false};

  // Raw stream data; m_buffer[0] is at stream position m_bufferPos.
  std::vector<unsigned char> m_buffer;
  uint64_t m_bufferPos = 0;

  // Streams handed to Kodi (video first, then audio).
  std::mutex m_streamsMutex;
  std::condition_variable m_streamsReady;
  std::vector<kodi::addon::PVRStreamProperties> m_properties;
  uint16_t m_videoPid = 0xffff;
  uint16_t m_audioPid = 0xffff;
  bool m_hasStreams = false;
  bool m_videoInfo = false;
  bool m_audioInfo = false;
  bool m_started = false; // packets are passed on from the first video key frame on
  // Presentation time of that key frame (90 kHz). Until both streams have reached it,
  // earlier packets are dropped so that video and audio start together.
  int64_t m_startPts = PTS_UNSET;
  bool m_videoAligned = false;
  bool m_audioAligned = false;

  // MPEG-2 field pictures: the first field of a frame waits here for the second one,
  // so that Kodi gets both in one packet (as FFmpeg's demuxer would hand them over).
  bool m_videoIsMpeg2 = false;
  bool m_fieldPending = false;
  int m_fieldStructure = 0;
  std::vector<unsigned char> m_fieldData;
  int64_t m_fieldPts = 0;
  int64_t m_fieldDts = 0;
  uint64_t m_fieldDuration = 0;

  // Packets waiting for DemuxRead().
  std::mutex m_queueMutex;
  std::condition_variable m_queueChanged;
  std::deque<DEMUX_PACKET*> m_queue;
};

} // namespace epgstation2
