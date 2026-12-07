/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#include "PvrClient.h"

#include "Genre.h"
#include "TitleUtil.h"

#include <algorithm>
#include <chrono>
#include <exception>
#include <limits>
#include <set>

#include <kodi/Filesystem.h>
#include <kodi/General.h>

using namespace epgstation2;

namespace
{
constexpr const char* kGroupOrder[] = {"GR", "BS", "CS", "SKY"};

// How much of the Mirakurun stream the live proxy hands Kodi at once (see LiveProxy).
// About one second starts playback quickly and keeps it from stalling afterwards.
constexpr double kLivePrebufferSeconds = 1.0;
} // namespace

CPvrClient::CPvrClient(const kodi::addon::IInstanceInfo& instance)
  : CInstancePVRClient(instance), m_settings(Settings::Load()), m_api(m_settings.serverUrl, &HttpRequest)
{
}

CPvrClient::~CPvrClient()
{
  m_stopUpdate = true;
  m_updateCondition.notify_all();
  if (m_updateThread.joinable())
    m_updateThread.join();
  m_liveProxy.Stop();
  m_liveDemux.Close();
}

namespace
{
std::string Base64Encode(const std::string& in)
{
  static const char* kTable = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve(((in.size() + 2) / 3) * 4);
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3)
  {
    const unsigned v = (static_cast<unsigned char>(in[i]) << 16) |
                       (static_cast<unsigned char>(in[i + 1]) << 8) |
                       static_cast<unsigned char>(in[i + 2]);
    out += kTable[(v >> 18) & 0x3F];
    out += kTable[(v >> 12) & 0x3F];
    out += kTable[(v >> 6) & 0x3F];
    out += kTable[v & 0x3F];
  }
  if (i < in.size())
  {
    unsigned v = static_cast<unsigned char>(in[i]) << 16;
    if (i + 1 < in.size())
      v |= static_cast<unsigned char>(in[i + 1]) << 8;
    out += kTable[(v >> 18) & 0x3F];
    out += kTable[(v >> 12) & 0x3F];
    out += i + 1 < in.size() ? kTable[(v >> 6) & 0x3F] : '=';
    out += '=';
  }
  return out;
}
} // namespace

std::optional<std::string> CPvrClient::HttpRequest(const std::string& method,
                                                   const std::string& url,
                                                   const std::string& jsonBody)
{
  kodi::vfs::CFile file;
  bool opened = false;
  if (method == "GET")
  {
    opened = file.OpenFile(url, ADDON_READ_NO_CACHE);
  }
  else if (file.CURLCreate(url))
  {
    file.CURLAddOption(ADDON_CURL_OPTION_PROTOCOL, "customrequest", method);
    if (!jsonBody.empty())
    {
      // Kodi's curl file expects the request body base64 encoded.
      file.CURLAddOption(ADDON_CURL_OPTION_HEADER, "Content-Type", "application/json");
      file.CURLAddOption(ADDON_CURL_OPTION_PROTOCOL, "postdata", Base64Encode(jsonBody));
    }
    opened = file.CURLOpen(ADDON_READ_NO_CACHE);
  }

  if (!opened)
  {
    kodi::Log(ADDON_LOG_ERROR, "%s %s failed", method.c_str(), url.c_str());
    return std::nullopt;
  }

  std::string body;
  char buffer[16384];
  ssize_t read = 0;
  while ((read = file.Read(buffer, sizeof(buffer))) > 0)
    body.append(buffer, static_cast<size_t>(read));

  if (read < 0)
  {
    kodi::Log(ADDON_LOG_ERROR, "Failed to read %s", url.c_str());
    return std::nullopt;
  }
  return body;
}

void CPvrClient::Connect()
{
  kodi::Log(ADDON_LOG_INFO, "Connecting to EPGStation at %s", m_api.BaseUrl().c_str());

  const auto version = m_api.GetVersion();
  if (!version)
  {
    kodi::Log(ADDON_LOG_ERROR, "EPGStation is not reachable at %s", m_api.BaseUrl().c_str());
    ConnectionStateChange(m_api.BaseUrl(), PVR_CONNECTION_STATE_SERVER_UNREACHABLE,
                          kodi::addon::GetLocalizedString(30200));
    return;
  }

  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    m_backendVersion = *version;
  }
  kodi::Log(ADDON_LOG_INFO, "Connected to EPGStation %s", version->c_str());

  if (version->rfind("2.", 0) != 0)
  {
    kodi::Log(ADDON_LOG_WARNING, "EPGStation %s is not a supported version (v2.x)",
              version->c_str());
    ConnectionStateChange(m_api.BaseUrl(), PVR_CONNECTION_STATE_VERSION_MISMATCH,
                          kodi::addon::GetLocalizedString(30201));
    return;
  }

  if (!LoadChannels())
  {
    ConnectionStateChange(m_api.BaseUrl(), PVR_CONNECTION_STATE_SERVER_MISMATCH,
                          kodi::addon::GetLocalizedString(30202));
    return;
  }

  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    m_connected = true;
  }
  m_positions.Load();
  ConnectionStateChange(m_api.BaseUrl(), PVR_CONNECTION_STATE_CONNECTED, "");
  StartUpdateThread();
}

void CPvrClient::StartUpdateThread()
{
  if (UseMirakurun() && !UseLiveDemux())
  {
    const std::string mirakurunUrl = m_settings.mirakurunUrl;
    m_liveProxy.Start([mirakurunUrl](int64_t channelId)
                      { return EpgStationClient::MirakurunStreamUrl(mirakurunUrl, channelId); },
                      kLivePrebufferSeconds);
  }
  m_updateThread = std::thread([this] { UpdateLoop(); });
}

void CPvrClient::UpdateLoop()
{
  // EPGStation has no push notifications: poll a cheap fingerprint of the recording
  // list and let Kodi reload the recordings only when it changes.
  using Clock = std::chrono::steady_clock;
  constexpr auto kInterval = std::chrono::seconds(60);
  std::string lastSignature = m_api.GetRecordingsSignature().value_or("");
  int timerTick = 0;
  auto nextPoll = Clock::now() + kInterval;
  while (!m_stopUpdate)
  {
    bool followUpDue = false;
    {
      std::unique_lock<std::mutex> lock(m_updateMutex);
      auto wake = nextPoll;
      if (m_timerFollowUps > 0 && m_timerFollowUpAt < wake)
        wake = m_timerFollowUpAt;
      m_updateCondition.wait_until(lock, wake,
                                   [this] { return m_stopUpdate.load() || m_updateWake; });
      if (m_stopUpdate)
        break;
      if (m_updateWake)
      {
        // A follow-up was scheduled: recompute the wake-up time.
        m_updateWake = false;
        continue;
      }
      if (m_timerFollowUps > 0 && Clock::now() >= m_timerFollowUpAt)
      {
        followUpDue = true;
        --m_timerFollowUps;
        m_timerFollowUpAt = Clock::now() + std::chrono::seconds(10);
      }
    }

    if (followUpDue)
      TriggerTimerUpdate();

    if (Clock::now() < nextPoll)
      continue;
    nextPoll = Clock::now() + kInterval;

    if (const auto inProgress = m_api.GetInProgressRecordings())
    {
      for (const auto& r : *inProgress)
        if (const auto* file = EpgStationClient::SelectVideoFile(r, m_settings.preferEncoded))
          RecordSize(r.id, file->size);
    }

    const auto signature = m_api.GetRecordingsSignature();
    if (signature && *signature != lastSignature)
    {
      kodi::Log(ADDON_LOG_DEBUG, "Recording list changed, requesting update");
      lastSignature = *signature;
      TriggerRecordingUpdate();
      // A recording started or finished: reservation states changed as well.
      TriggerTimerUpdate();
    }
    else if (++timerTick % 5 == 0)
    {
      // Reservations also change on their own (rules, EPG updates).
      TriggerTimerUpdate();
    }
  }
}

void CPvrClient::ScheduleTimerFollowUp()
{
  {
    std::lock_guard<std::mutex> lock(m_updateMutex);
    m_timerFollowUps = 3; // about 3 s, 13 s and 23 s after the change
    m_timerFollowUpAt = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    m_updateWake = true;
  }
  m_updateCondition.notify_all();
}

bool CPvrClient::LoadChannels()
{
  auto channels = m_api.GetChannels();
  if (!channels)
  {
    kodi::Log(ADDON_LOG_ERROR, "Failed to load channels");
    return false;
  }

  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  m_channels = std::move(*channels);
  m_uidToChannelId.clear();
  for (const auto& ch : m_channels)
    m_uidToChannelId[ToUniqueId(ch.id)] = ch.id;

  kodi::Log(ADDON_LOG_INFO, "Loaded %zu channels", m_channels.size());
  return true;
}

unsigned int CPvrClient::ToUniqueId(int64_t channelId)
{
  // Kodi stores channel uids as a signed int and rejects values <= 0, while
  // EPGStation channel ids (networkId * 100000 + serviceId) exceed INT_MAX for
  // terrestrial networks (e.g. 3273601024). Pack them as (networkId << 16 | serviceId),
  // which stays positive for every networkId below 0x8000 (all GR / BS / CS networks).
  const int64_t networkId = channelId / 100000;
  const int64_t serviceId = channelId % 100000;
  if (channelId > 0 && networkId < 0x8000 && serviceId <= 0xFFFF)
  {
    const auto uid = static_cast<unsigned int>((networkId << 16) | serviceId);
    if (uid > 0)
      return uid;
  }

  // Fallback for unexpected ids: a stable, positive 31-bit hash.
  const auto folded = static_cast<uint64_t>(channelId) ^ (static_cast<uint64_t>(channelId) >> 31);
  return static_cast<unsigned int>(folded & 0x7FFFFFFF) | 1u;
}

int CPvrClient::ChannelNumber(const Channel& channel)
{
  // Terrestrial: the familiar 3-digit number, e.g. 011 / 021 / 041.
  if (channel.channelType == "GR" && channel.remoteControlKeyId > 0)
    return channel.remoteControlKeyId * 10 + (channel.serviceId & 0x07) + 1;
  // BS / CS: the service id is the channel number (e.g. 101, 141, 211).
  return channel.serviceId;
}

bool CPvrClient::IsSubChannel(const Channel& channel)
{
  // ARIB service_id layout for terrestrial broadcasting:
  //   bits 7-8: service type (0 = TV, 1 = data, 3 = partial reception / 1seg)
  //   bits 0-2: service number (0 = main channel, 1.. = temporary sub channels)
  if (channel.channelType != "GR")
    return false;
  const int serviceType = (channel.serviceId >> 7) & 0x03;
  const int serviceNumber = channel.serviceId & 0x07;
  return serviceType != 0 || serviceNumber != 0;
}

bool CPvrClient::IsRadio(const Channel& channel)
{
  return channel.serviceType == 0x02; // digital audio service
}

std::string CPvrClient::GroupName(const std::string& channelType) const
{
  if (channelType == "GR")
    return kodi::addon::GetLocalizedString(30100);
  if (channelType == "BS")
    return kodi::addon::GetLocalizedString(30101);
  if (channelType == "CS")
    return kodi::addon::GetLocalizedString(30102);
  if (channelType == "SKY")
    return kodi::addon::GetLocalizedString(30103);
  return channelType;
}

PVR_ERROR CPvrClient::GetCapabilities(kodi::addon::PVRCapabilities& capabilities)
{
  capabilities.SetSupportsEPG(true);
  capabilities.SetSupportsTV(true);
  capabilities.SetSupportsRadio(true);
  capabilities.SetSupportsChannelGroups(true);
  capabilities.SetSupportsRecordings(true);
  capabilities.SetSupportsRecordingsDelete(true);
  capabilities.SetSupportsRecordingSize(true);
  // Recordings in progress are read through the add-on (see OpenRecordedStream).
  capabilities.SetHandlesInputStream(true);
  // Live TV from Mirakurun is demultiplexed by the add-on (see LiveDemux). Other live
  // streams are played from a URL, so Kodi demultiplexes those itself.
  capabilities.SetHandlesDemuxing(true);
  // Resume positions: kept by the add-on so that recordings in progress can offer
  // "resume from the latest point" (see GetRecordingLastPlayedPosition).
  capabilities.SetSupportsLastPlayedPosition(true);
  capabilities.SetSupportsTimers(true);
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetBackendName(std::string& name)
{
  name = "EPGStation";
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetBackendVersion(std::string& version)
{
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  version = m_backendVersion;
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetBackendHostname(std::string& hostname)
{
  hostname = m_api.BaseUrl();
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetConnectionString(std::string& connection)
{
  connection = m_api.BaseUrl();
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetDriveSpace(uint64_t& total, uint64_t& used)
{
  const auto usage = m_api.GetStorageUsage();
  if (!usage)
    return PVR_ERROR_SERVER_ERROR;
  total = usage->total / 1024; // Kodi expects KiB
  used = usage->used / 1024;
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetChannelsAmount(int& amount)
{
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  amount = static_cast<int>(m_channels.size());
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetChannels(bool radio, kodi::addon::PVRChannelsResultSet& results)
{
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  if (!m_connected)
    return PVR_ERROR_SERVER_ERROR;

  for (const auto& ch : m_channels)
  {
    if (IsRadio(ch) != radio)
      continue;

    kodi::addon::PVRChannel channel;
    channel.SetUniqueId(ToUniqueId(ch.id));
    channel.SetIsRadio(radio);
    channel.SetChannelNumber(ChannelNumber(ch));
    channel.SetChannelName(ch.name);
    channel.SetIsHidden(m_settings.hideSubChannels && IsSubChannel(ch));
    if (ch.hasLogoData)
      channel.SetIconPath(m_api.ChannelLogoUrl(ch.id));
    results.Add(channel);
  }
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetChannelGroupsAmount(int& amount)
{
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  std::set<std::string> types;
  for (const auto& ch : m_channels)
    types.insert(ch.channelType);
  amount = static_cast<int>(types.size());
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetChannelGroups(bool radio, kodi::addon::PVRChannelGroupsResultSet& results)
{
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  if (!m_connected)
    return PVR_ERROR_SERVER_ERROR;

  int position = 1;
  for (const char* type : kGroupOrder)
  {
    const bool hasMembers = std::any_of(m_channels.begin(), m_channels.end(),
                                        [&](const Channel& ch)
                                        { return ch.channelType == type && IsRadio(ch) == radio; });
    if (!hasMembers)
      continue;

    kodi::addon::PVRChannelGroup group;
    group.SetIsRadio(radio);
    group.SetGroupName(GroupName(type));
    group.SetPosition(position++);
    results.Add(group);
  }
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetChannelGroupMembers(const kodi::addon::PVRChannelGroup& group,
                                             kodi::addon::PVRChannelGroupMembersResultSet& results)
{
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  if (!m_connected)
    return PVR_ERROR_SERVER_ERROR;

  for (const auto& ch : m_channels)
  {
    if (IsRadio(ch) != group.GetIsRadio() || GroupName(ch.channelType) != group.GetGroupName())
      continue;

    kodi::addon::PVRChannelGroupMember member;
    member.SetGroupName(group.GetGroupName());
    member.SetChannelUniqueId(ToUniqueId(ch.id));
    member.SetChannelNumber(ChannelNumber(ch));
    results.Add(member);
  }
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetChannelStreamProperties(
    const kodi::addon::PVRChannel& channel,
    PVR_SOURCE source,
    std::vector<kodi::addon::PVRStreamProperty>& properties)
{
  int64_t channelId = 0;
  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    const auto it = m_uidToChannelId.find(channel.GetUniqueId());
    if (it == m_uidToChannelId.end())
      return PVR_ERROR_INVALID_PARAMETERS;
    channelId = it->second;
  }

  // With Mirakurun, the add-on demultiplexes the stream (OpenLiveStream and DemuxRead):
  // no URL for Kodi.
  if (UseLiveDemux())
    return PVR_ERROR_NO_ERROR;

  // Otherwise it goes through the local proxy (see LiveProxy). If the proxy could not
  // start, Kodi reads Mirakurun directly.
  std::string url;
  if (UseMirakurun())
  {
    url = m_liveProxy.Url(channelId);
    if (url.empty())
      url = EpgStationClient::MirakurunStreamUrl(m_settings.mirakurunUrl, channelId);
  }
  else
  {
    url = m_api.LiveStreamUrl(channelId, m_settings.liveStreamMode);
  }
  properties.emplace_back(PVR_STREAM_PROPERTY_STREAMURL, url);
  properties.emplace_back(PVR_STREAM_PROPERTY_MIMETYPE, "video/mp2t");
  properties.emplace_back(PVR_STREAM_PROPERTY_ISREALTIMESTREAM, "true");
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetEPGForChannel(int channelUid,
                                       time_t start,
                                       time_t end,
                                       kodi::addon::PVREPGTagsResultSet& results)
{
  try
  {
    int64_t channelId = 0;
    {
      std::lock_guard<std::recursive_mutex> lock(m_mutex);
      const auto it = m_uidToChannelId.find(static_cast<unsigned int>(channelUid));
      if (it == m_uidToChannelId.end())
        return PVR_ERROR_INVALID_PARAMETERS;
      channelId = it->second;
    }

    const auto programs = m_api.GetPrograms(channelId, start, end);
    if (!programs)
      return PVR_ERROR_SERVER_ERROR;

    for (const auto& p : *programs)
    {
      kodi::addon::PVREPGTag tag;
      // Program id = networkId * 10^10 + serviceId * 10^5 + eventId; the event id is
      // unique within a channel, which is all Kodi needs here.
      tag.SetUniqueBroadcastId(static_cast<unsigned int>(p.id % 100000));
      tag.SetUniqueChannelId(static_cast<unsigned int>(channelUid));
      tag.SetTitle(p.name);
      tag.SetStartTime(p.startTime);
      tag.SetEndTime(p.endTime);
      tag.SetPlotOutline(p.description);
      tag.SetPlot(p.extended.empty() ? p.description : p.description + "\n\n" + p.extended);
      if (p.genre1 >= 0)
      {
        const auto genre = GenreFromContentNibble(p.genre1, p.subGenre1);
        tag.SetGenreType(genre.type);
        tag.SetGenreSubType(genre.subType);
      }
      tag.SetFlags(EPG_TAG_FLAG_UNDEFINED);
      results.Add(tag);
    }
    return PVR_ERROR_NO_ERROR;
  }
  catch (const std::exception& e)
  {
    kodi::Log(ADDON_LOG_ERROR, "GetEPGForChannel failed: %s", e.what());
    return PVR_ERROR_FAILED;
  }
}

std::string CPvrClient::ChannelName(int64_t channelId) const
{
  for (const auto& ch : m_channels)
    if (ch.id == channelId)
      return ch.name;
  return "";
}

const Recording* CPvrClient::FindRecording(const std::string& recordingId) const
{
  for (const auto& r : m_recordings)
    if (std::to_string(r.id) == recordingId)
      return &r;
  return nullptr;
}

PVR_ERROR CPvrClient::GetRecordingsAmount(bool deleted, int& amount)
{
  if (deleted)
  {
    amount = 0;
    return PVR_ERROR_NO_ERROR;
  }
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  amount = static_cast<int>(m_recordings.size());
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetRecordings(bool deleted, kodi::addon::PVRRecordingsResultSet& results)
{
  try
  {
    if (deleted)
      return PVR_ERROR_NO_ERROR;

    auto recordings = m_api.GetRecordings();
    if (!recordings)
      return PVR_ERROR_SERVER_ERROR;

    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    m_recordings = std::move(*recordings);

    for (const auto& r : m_recordings)
    {
      kodi::addon::PVRRecording rec;
      rec.SetRecordingId(std::to_string(r.id));
      rec.SetTitle(r.name);
      rec.SetPlotOutline(r.description);
      rec.SetPlot(r.extended.empty() ? r.description : r.description + "\n\n" + r.extended);
      rec.SetRecordingTime(r.startTime);
      rec.SetDuration(static_cast<int>(r.endTime - r.startTime));
      rec.SetChannelName(ChannelName(r.channelId));
      rec.SetChannelType(PVR_RECORDING_CHANNEL_TYPE_TV);
      if (r.channelId != 0)
        rec.SetChannelUid(static_cast<int>(ToUniqueId(r.channelId)));
      if (r.programId != 0)
        rec.SetEPGEventId(static_cast<unsigned int>(r.programId % 100000));
      if (r.genre1 >= 0)
      {
        const auto genre = GenreFromContentNibble(r.genre1, r.subGenre1);
        rec.SetGenreType(genre.type);
        rec.SetGenreSubType(genre.subType);
      }
      if (!r.thumbnails.empty())
      {
        const auto thumbnail = m_api.ThumbnailUrl(r.thumbnails.front());
        rec.SetThumbnailPath(thumbnail);
        rec.SetFanartPath(thumbnail);
      }
      if (const auto* file = EpgStationClient::SelectVideoFile(r, m_settings.preferEncoded))
      {
        rec.SetSizeInBytes(file->size);
        if (r.isRecording)
          RecordSize(r.id, file->size);
      }
      rec.SetLastPlayedPosition(r.isRecording ? LiveEdgePosition(r)
                                              : m_positions.Get(std::to_string(r.id)));
      results.Add(rec);
    }

    kodi::Log(ADDON_LOG_INFO, "Loaded %zu recordings", m_recordings.size());
    return PVR_ERROR_NO_ERROR;
  }
  catch (const std::exception& e)
  {
    kodi::Log(ADDON_LOG_ERROR, "GetRecordings failed: %s", e.what());
    return PVR_ERROR_FAILED;
  }
}

PVR_ERROR CPvrClient::DeleteRecording(const kodi::addon::PVRRecording& recording)
{
  int64_t recordedId = 0;
  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    const auto* r = FindRecording(recording.GetRecordingId());
    if (!r)
      return PVR_ERROR_INVALID_PARAMETERS;
    recordedId = r->id;
  }

  if (!m_api.DeleteRecording(recordedId))
    return PVR_ERROR_SERVER_ERROR;

  kodi::Log(ADDON_LOG_INFO, "Deleted recording %lld", static_cast<long long>(recordedId));
  TriggerRecordingUpdate();
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetRecordingSize(const kodi::addon::PVRRecording& recording, int64_t& size)
{
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  const auto* r = FindRecording(recording.GetRecordingId());
  if (!r)
    return PVR_ERROR_INVALID_PARAMETERS;
  const auto* file = EpgStationClient::SelectVideoFile(*r, m_settings.preferEncoded);
  size = file ? file->size : 0;
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetRecordingStreamProperties(
    const kodi::addon::PVRRecording& recording,
    std::vector<kodi::addon::PVRStreamProperty>& properties)
{
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  const auto* r = FindRecording(recording.GetRecordingId());
  if (!r)
    return PVR_ERROR_INVALID_PARAMETERS;

  const auto* file = EpgStationClient::SelectVideoFile(*r, m_settings.preferEncoded);
  if (!file)
  {
    kodi::Log(ADDON_LOG_ERROR, "Recording %s has no video file", recording.GetRecordingId().c_str());
    return PVR_ERROR_FAILED;
  }

  // A recording that is still being written grows while it is played, which a plain
  // HTTP playback cannot follow. Leave those to OpenRecordedStream().
  if (r->isRecording)
    return PVR_ERROR_NOT_IMPLEMENTED;

  properties.emplace_back(PVR_STREAM_PROPERTY_STREAMURL, m_api.VideoFileUrl(file->id));
  if (file->type == "ts")
    properties.emplace_back(PVR_STREAM_PROPERTY_MIMETYPE, "video/mp2t");
  properties.emplace_back(PVR_STREAM_PROPERTY_ISREALTIMESTREAM, "false");
  return PVR_ERROR_NO_ERROR;
}

void CPvrClient::RecordSize(int64_t recordedId, int64_t size)
{
  if (size <= 0)
    return;
  const time_t now = std::time(nullptr);
  std::lock_guard<std::mutex> lock(m_growthMutex);
  auto& growth = m_growth[recordedId];
  if (growth.firstTime == 0 || size < growth.lastSize)
  {
    growth.firstTime = now;
    growth.firstSize = size;
  }
  growth.lastTime = now;
  growth.lastSize = size;
}

int64_t CPvrClient::EstimateRecordedSeconds(int64_t recordedId, time_t start, time_t end) const
{
  const time_t now = std::time(nullptr);
  const int64_t maxSeconds = static_cast<int64_t>(end - start);
  // Fallback: assume the recording started with the program.
  int64_t seconds = static_cast<int64_t>(std::min(now, end) - start);

  {
    std::lock_guard<std::mutex> lock(m_growthMutex);
    const auto it = m_growth.find(recordedId);
    if (it != m_growth.end())
    {
      const auto& g = it->second;
      const int64_t elapsed = static_cast<int64_t>(g.lastTime - g.firstTime);
      const int64_t grown = g.lastSize - g.firstSize;
      if (elapsed >= 10 && grown > 0)
      {
        // Broadcast TS is close to constant bitrate: size / rate = recorded seconds.
        const double bytesPerSecond = static_cast<double>(grown) / static_cast<double>(elapsed);
        seconds = static_cast<int64_t>(static_cast<double>(g.lastSize) / bytesPerSecond) +
                  static_cast<int64_t>(now - g.lastTime);
      }
    }
  }
  return std::clamp<int64_t>(seconds, 0, std::max<int64_t>(maxSeconds, 0));
}

int CPvrClient::LiveEdgePosition(const Recording& recording) const
{
  // A few seconds behind the end so that playback has data to start with.
  constexpr int64_t kMargin = 10;
  const int64_t seconds = EstimateRecordedSeconds(recording.id, recording.startTime, recording.endTime);
  return static_cast<int>(std::max<int64_t>(seconds - kMargin, 0));
}

PVR_ERROR CPvrClient::SetRecordingLastPlayedPosition(const kodi::addon::PVRRecording& recording,
                                                     int lastplayedposition)
{
  m_positions.Set(recording.GetRecordingId(), lastplayedposition);
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetRecordingLastPlayedPosition(const kodi::addon::PVRRecording& recording,
                                                     int& position)
{
  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    const auto* r = FindRecording(recording.GetRecordingId());
    if (r && r->isRecording)
    {
      // Recordings in progress offer "resume" at the latest point (chasing playback),
      // next to Kodi's "play from beginning".
      position = LiveEdgePosition(*r);
      return PVR_ERROR_NO_ERROR;
    }
  }
  position = m_positions.Get(recording.GetRecordingId());
  return PVR_ERROR_NO_ERROR;
}

bool CPvrClient::UseMirakurun() const
{
  return m_settings.mirakurunUrl.find_first_not_of(" \t") != std::string::npos;
}

bool CPvrClient::UseLiveDemux() const
{
  return UseMirakurun() && m_settings.mirakurunDemux;
}

bool CPvrClient::OpenLiveStream(const kodi::addon::PVRChannel& channel)
{
  if (!UseLiveDemux())
    return false;

  int64_t channelId = 0;
  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    const auto it = m_uidToChannelId.find(channel.GetUniqueId());
    if (it == m_uidToChannelId.end())
      return false;
    channelId = it->second;
  }
  return m_liveDemux.Open(EpgStationClient::MirakurunStreamUrl(m_settings.mirakurunUrl, channelId));
}

void CPvrClient::CloseLiveStream()
{
  m_liveDemux.Close();
}

PVR_ERROR CPvrClient::GetStreamProperties(std::vector<kodi::addon::PVRStreamProperties>& properties)
{
  return m_liveDemux.GetStreamProperties(properties) ? PVR_ERROR_NO_ERROR : PVR_ERROR_FAILED;
}

DEMUX_PACKET* CPvrClient::DemuxRead()
{
  return m_liveDemux.Read();
}

void CPvrClient::DemuxAbort()
{
  m_liveDemux.Abort();
}

void CPvrClient::DemuxFlush()
{
  m_liveDemux.Flush();
}

void CPvrClient::DemuxReset()
{
  m_liveDemux.Flush();
}

bool CPvrClient::OpenRecordedStream(const kodi::addon::PVRRecording& recording, int64_t& streamId)
{
  std::string url;
  {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    const auto* r = FindRecording(recording.GetRecordingId());
    if (!r)
      return false;
    const auto* file = EpgStationClient::SelectVideoFile(*r, m_settings.preferEncoded);
    if (!file)
      return false;
    url = m_api.VideoFileUrl(file->id);
    m_recordedStreamId = r->id;
    m_recordedStreamStart = r->startTime;
    m_recordedStreamEnd = r->endTime;
  }

  streamId = 1; // a single recorded stream at a time
  return m_recordedStream.Open(url);
}

void CPvrClient::CloseRecordedStream(int64_t streamId)
{
  m_recordedStreamStart = 0;
  m_recordedStream.Close();
}

int CPvrClient::ReadRecordedStream(int64_t streamId, unsigned char* buffer, unsigned int size)
{
  return m_recordedStream.Read(buffer, size);
}

int64_t CPvrClient::SeekRecordedStream(int64_t streamId, int64_t position, int whence)
{
  return m_recordedStream.Seek(position, whence);
}

int64_t CPvrClient::LengthRecordedStream(int64_t streamId)
{
  return m_recordedStream.Length();
}

PVR_ERROR CPvrClient::IsRecordedStreamRealTime(int64_t streamId, bool& isRealTime)
{
  isRealTime = false;
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetStreamTimes(kodi::addon::PVRStreamTimes& times)
{
  if (m_liveDemux.IsOpen())
    return PVR_ERROR_NOT_IMPLEMENTED;
  return GetRecordedStreamTimes(1, times);
}

PVR_ERROR CPvrClient::GetRecordedStreamTimes(int64_t streamId, kodi::addon::PVRStreamTimes& times)
{
  // Without this Kodi estimates the duration once from the size at open time, so the
  // total time shown during chasing playback would stay frozen. Report how much has
  // been recorded so far instead (recording runs in real time).
  constexpr int64_t kTimeBase = 1000000; // STREAM_TIME_BASE (microseconds)
  const time_t start = m_recordedStreamStart;
  const time_t end = m_recordedStreamEnd;
  if (start <= 0)
    return PVR_ERROR_NOT_IMPLEMENTED;

  // Exact: PCR difference between the start and the current end of the file.
  // Fallback until it is measured: estimate from the file growth.
  int64_t recorded = 0;
  if (const auto seconds = m_recordedStream.RecordedSeconds())
    recorded = static_cast<int64_t>(*seconds);
  else
    recorded = EstimateRecordedSeconds(m_recordedStreamId, start, end);

  times.SetStartTime(0); // must be 0 for recordings
  times.SetPTSStart(0);
  times.SetPTSBegin(0);
  times.SetPTSEnd(recorded * kTimeBase);
  return PVR_ERROR_NO_ERROR;
}

// ---------------------------------------------------------------------------
// Timers
//
// Kodi timer types used by this add-on:
//   1  One-time reservation of an EPG program         -> POST /api/reserves {programId}
//   2  One-time reservation of a time range (manual)  -> POST /api/reserves {timeSpecifiedOption}
//   3  Rule (keyword search, "record series")         -> /api/rules
//   4  Reservation made by a rule (read-only child)   -> delete = skip, enable = unskip
// ---------------------------------------------------------------------------

namespace
{
constexpr unsigned int kTimerEpgOnce = 1;
constexpr unsigned int kTimerManualOnce = 2;
constexpr unsigned int kTimerRule = 3;
constexpr unsigned int kTimerRuleReserve = 4;

// Client indexes of rules are offset so that they never collide with reservation ids.
constexpr unsigned int kRuleIndexBase = 0x40000000;
} // namespace

int64_t CPvrClient::ChannelIdFromUid(int uid)
{
  if (uid == PVR_TIMER_ANY_CHANNEL || uid <= 0)
    return 0;
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  const auto it = m_uidToChannelId.find(static_cast<unsigned int>(uid));
  return it == m_uidToChannelId.end() ? 0 : it->second;
}

PVR_ERROR CPvrClient::GetTimerTypes(std::vector<kodi::addon::PVRTimerType>& types)
{
  {
    kodi::addon::PVRTimerType type;
    type.SetId(kTimerEpgOnce);
    type.SetDescription(kodi::addon::GetLocalizedString(30300));
    type.SetAttributes(PVR_TIMER_TYPE_REQUIRES_EPG_TAG_ON_CREATE | PVR_TIMER_TYPE_SUPPORTS_CHANNELS |
                       PVR_TIMER_TYPE_SUPPORTS_START_TIME | PVR_TIMER_TYPE_SUPPORTS_END_TIME);
    types.emplace_back(type);
  }
  {
    kodi::addon::PVRTimerType type;
    type.SetId(kTimerManualOnce);
    type.SetDescription(kodi::addon::GetLocalizedString(30301));
    type.SetAttributes(PVR_TIMER_TYPE_IS_MANUAL | PVR_TIMER_TYPE_FORBIDS_EPG_TAG_ON_CREATE |
                       PVR_TIMER_TYPE_SUPPORTS_CHANNELS | PVR_TIMER_TYPE_SUPPORTS_START_TIME |
                       PVR_TIMER_TYPE_SUPPORTS_END_TIME);
    types.emplace_back(type);
  }
  {
    kodi::addon::PVRTimerType type;
    type.SetId(kTimerRule);
    type.SetDescription(kodi::addon::GetLocalizedString(30302));
    type.SetAttributes(PVR_TIMER_TYPE_IS_REPEATING | PVR_TIMER_TYPE_SUPPORTS_ENABLE_DISABLE |
                       PVR_TIMER_TYPE_SUPPORTS_TITLE_EPG_MATCH |
                       PVR_TIMER_TYPE_SUPPORTS_FULLTEXT_EPG_MATCH | PVR_TIMER_TYPE_SUPPORTS_CHANNELS |
                       PVR_TIMER_TYPE_SUPPORTS_ANY_CHANNEL);
    types.emplace_back(type);
  }
  {
    kodi::addon::PVRTimerType type;
    type.SetId(kTimerRuleReserve);
    type.SetDescription(kodi::addon::GetLocalizedString(30303));
    type.SetAttributes(PVR_TIMER_TYPE_IS_READONLY | PVR_TIMER_TYPE_FORBIDS_NEW_INSTANCES |
                       PVR_TIMER_TYPE_SUPPORTS_READONLY_DELETE |
                       PVR_TIMER_TYPE_SUPPORTS_ENABLE_DISABLE | PVR_TIMER_TYPE_SUPPORTS_CHANNELS |
                       PVR_TIMER_TYPE_SUPPORTS_START_TIME | PVR_TIMER_TYPE_SUPPORTS_END_TIME);
    types.emplace_back(type);
  }
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetTimersAmount(int& amount)
{
  std::lock_guard<std::recursive_mutex> lock(m_mutex);
  amount = static_cast<int>(m_reserves.size() + m_rules.size());
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetTimers(kodi::addon::PVRTimersResultSet& results)
{
  try
  {
    auto reserves = m_api.GetReserves();
    auto rules = m_api.GetRules();
    if (!reserves || !rules)
      return PVR_ERROR_SERVER_ERROR;

    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    m_reserves = std::move(*reserves);
    m_rules = std::move(*rules);
    const time_t now = std::time(nullptr);

    for (const auto& rule : m_rules)
    {
      kodi::addon::PVRTimer timer;
      timer.SetClientIndex(kRuleIndexBase + static_cast<unsigned int>(rule.id));
      timer.SetParentClientIndex(PVR_TIMER_NO_PARENT);
      timer.SetTimerType(kTimerRule);
      timer.SetTitle(rule.keyword.empty() ? "EPGStation rule #" + std::to_string(rule.id)
                                          : rule.keyword);
      timer.SetEPGSearchString(rule.keyword);
      timer.SetFullTextEpgSearch(rule.fullText);
      timer.SetClientChannelUid(rule.channelIds.size() == 1
                                    ? static_cast<int>(ToUniqueId(rule.channelIds.front()))
                                    : PVR_TIMER_ANY_CHANNEL);
      timer.SetStartAnyTime(true);
      timer.SetEndAnyTime(true);
      timer.SetState(rule.enable ? PVR_TIMER_STATE_SCHEDULED : PVR_TIMER_STATE_DISABLED);
      results.Add(timer);
    }

    for (const auto& r : m_reserves)
    {
      kodi::addon::PVRTimer timer;
      timer.SetClientIndex(static_cast<unsigned int>(r.id));
      if (r.ruleId != 0)
      {
        timer.SetTimerType(kTimerRuleReserve);
        timer.SetParentClientIndex(kRuleIndexBase + static_cast<unsigned int>(r.ruleId));
      }
      else
      {
        timer.SetTimerType(r.isTimeSpecified ? kTimerManualOnce : kTimerEpgOnce);
        timer.SetParentClientIndex(PVR_TIMER_NO_PARENT);
      }
      timer.SetClientChannelUid(static_cast<int>(ToUniqueId(r.channelId)));
      timer.SetTitle(r.name);
      timer.SetSummary(r.description);
      timer.SetStartTime(r.startTime);
      timer.SetEndTime(r.endTime);
      if (r.programId != 0)
        timer.SetEPGUid(static_cast<unsigned int>(r.programId % 100000));
      if (r.genre1 >= 0)
      {
        const auto genre = GenreFromContentNibble(r.genre1, r.subGenre1);
        timer.SetGenreType(genre.type);
        timer.SetGenreSubType(genre.subType);
      }

      if (r.isSkip)
        timer.SetState(PVR_TIMER_STATE_DISABLED);
      else if (r.isConflict)
        timer.SetState(PVR_TIMER_STATE_CONFLICT_NOK);
      else if (r.startTime <= now && now < r.endTime)
        timer.SetState(PVR_TIMER_STATE_RECORDING);
      else if (r.endTime <= now)
        timer.SetState(PVR_TIMER_STATE_COMPLETED);
      else
        timer.SetState(PVR_TIMER_STATE_SCHEDULED);
      results.Add(timer);
    }

    kodi::Log(ADDON_LOG_INFO, "Loaded %zu reservations and %zu rules", m_reserves.size(),
              m_rules.size());
    return PVR_ERROR_NO_ERROR;
  }
  catch (const std::exception& e)
  {
    kodi::Log(ADDON_LOG_ERROR, "GetTimers failed: %s", e.what());
    return PVR_ERROR_FAILED;
  }
}

PVR_ERROR CPvrClient::AddTimer(const kodi::addon::PVRTimer& timer)
{
  try
  {
    const int64_t channelId = ChannelIdFromUid(timer.GetClientChannelUid());
    bool ok = false;

    switch (timer.GetTimerType())
    {
      case kTimerEpgOnce:
      {
        if (channelId == 0 || timer.GetEPGUid() == PVR_TIMER_NO_EPG_UID)
          return PVR_ERROR_INVALID_PARAMETERS;
        // Program id = channel id * 10^5 + event id (see GetEPGForChannel).
        const int64_t programId = channelId * 100000 + static_cast<int64_t>(timer.GetEPGUid());
        ok = m_api.AddReserve(programId).has_value();
        break;
      }
      case kTimerManualOnce:
      {
        if (channelId == 0 || timer.GetEndTime() <= timer.GetStartTime())
          return PVR_ERROR_INVALID_PARAMETERS;
        ok = m_api.AddTimeReserve(timer.GetTitle(), channelId, timer.GetStartTime(),
                                  timer.GetEndTime())
                 .has_value();
        break;
      }
      case kTimerRule:
      {
        std::string keyword = timer.GetEPGSearchString();
        // "Record series" from the guide passes the program title: drop the
        // per-episode parts so that the rule also matches the next episodes.
        if (keyword.empty() || keyword == timer.GetTitle())
          keyword = CleanSeriesTitle(timer.GetTitle());
        if (keyword.empty())
          return PVR_ERROR_INVALID_PARAMETERS;
        ok = m_api
                 .AddRule(keyword, channelId, timer.GetFullTextEpgSearch(),
                          timer.GetState() != PVR_TIMER_STATE_DISABLED)
                 .has_value();
        break;
      }
      default:
        return PVR_ERROR_NOT_IMPLEMENTED;
    }

    if (!ok)
      return PVR_ERROR_SERVER_ERROR;
    TriggerTimerUpdate();
    ScheduleTimerFollowUp();
    return PVR_ERROR_NO_ERROR;
  }
  catch (const std::exception& e)
  {
    kodi::Log(ADDON_LOG_ERROR, "AddTimer failed: %s", e.what());
    return PVR_ERROR_FAILED;
  }
}

PVR_ERROR CPvrClient::DeleteTimer(const kodi::addon::PVRTimer& timer, bool forceDelete)
{
  try
  {
    bool ok = false;
    if (timer.GetTimerType() == kTimerRule)
      ok = m_api.DeleteRule(static_cast<int64_t>(timer.GetClientIndex() - kRuleIndexBase));
    else
      ok = m_api.DeleteReserve(static_cast<int64_t>(timer.GetClientIndex())); // rule child: skip

    if (!ok)
      return PVR_ERROR_SERVER_ERROR;
    TriggerTimerUpdate();
    ScheduleTimerFollowUp();
    return PVR_ERROR_NO_ERROR;
  }
  catch (const std::exception& e)
  {
    kodi::Log(ADDON_LOG_ERROR, "DeleteTimer failed: %s", e.what());
    return PVR_ERROR_FAILED;
  }
}

PVR_ERROR CPvrClient::UpdateTimer(const kodi::addon::PVRTimer& timer)
{
  try
  {
    bool ok = true;
    switch (timer.GetTimerType())
    {
      case kTimerRule:
      {
        const int64_t ruleId = static_cast<int64_t>(timer.GetClientIndex() - kRuleIndexBase);
        std::optional<Rule> current;
        {
          std::lock_guard<std::recursive_mutex> lock(m_mutex);
          for (const auto& rule : m_rules)
            if (rule.id == ruleId)
              current = rule;
        }
        if (!current)
          return PVR_ERROR_INVALID_PARAMETERS;

        const int64_t channelId = ChannelIdFromUid(timer.GetClientChannelUid());
        const int64_t currentChannel = current->channelIds.size() == 1 ? current->channelIds.front() : 0;
        if (timer.GetEPGSearchString() != current->keyword ||
            timer.GetFullTextEpgSearch() != current->fullText || channelId != currentChannel)
        {
          ok = m_api.UpdateRuleSearch(ruleId, timer.GetEPGSearchString(), channelId,
                                      timer.GetFullTextEpgSearch());
        }
        const bool enable = timer.GetState() != PVR_TIMER_STATE_DISABLED;
        if (ok && enable != current->enable)
          ok = m_api.SetRuleEnabled(ruleId, enable);
        break;
      }
      case kTimerRuleReserve:
      {
        const int64_t reserveId = static_cast<int64_t>(timer.GetClientIndex());
        bool isSkip = false;
        {
          std::lock_guard<std::recursive_mutex> lock(m_mutex);
          for (const auto& r : m_reserves)
            if (r.id == reserveId)
              isSkip = r.isSkip;
        }
        const bool disable = timer.GetState() == PVR_TIMER_STATE_DISABLED;
        if (disable && !isSkip)
          ok = m_api.DeleteReserve(reserveId); // skip
        else if (!disable && isSkip)
          ok = m_api.UnskipReserve(reserveId);
        break;
      }
      default:
        // One-time reservations cannot be edited; delete and create a new one.
        return PVR_ERROR_NOT_IMPLEMENTED;
    }

    if (!ok)
      return PVR_ERROR_SERVER_ERROR;
    TriggerTimerUpdate();
    ScheduleTimerFollowUp();
    return PVR_ERROR_NO_ERROR;
  }
  catch (const std::exception& e)
  {
    kodi::Log(ADDON_LOG_ERROR, "UpdateTimer failed: %s", e.what());
    return PVR_ERROR_FAILED;
  }
}

PVR_ERROR CPvrClient::IsEPGTagRecordable(const kodi::addon::PVREPGTag& tag, bool& isRecordable)
{
  isRecordable = tag.GetEndTime() > std::time(nullptr);
  return PVR_ERROR_NO_ERROR;
}
