/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#include "PvrClient.h"

#include "Genre.h"

#include <algorithm>
#include <limits>
#include <set>

#include <kodi/Filesystem.h>
#include <kodi/General.h>

using namespace epgstation2;

namespace
{
constexpr const char* kGroupOrder[] = {"GR", "BS", "CS", "SKY"};
} // namespace

CPvrClient::CPvrClient(const kodi::addon::IInstanceInfo& instance)
  : CInstancePVRClient(instance), m_settings(Settings::Load()), m_api(m_settings.serverUrl, &HttpGet)
{
}

std::optional<std::string> CPvrClient::HttpGet(const std::string& url)
{
  kodi::vfs::CFile file;
  if (!file.OpenFile(url, ADDON_READ_NO_CACHE))
  {
    kodi::Log(ADDON_LOG_ERROR, "Failed to open %s", url.c_str());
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
    std::lock_guard<std::mutex> lock(m_mutex);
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
    std::lock_guard<std::mutex> lock(m_mutex);
    m_connected = true;
  }
  ConnectionStateChange(m_api.BaseUrl(), PVR_CONNECTION_STATE_CONNECTED, "");
}

bool CPvrClient::LoadChannels()
{
  auto channels = m_api.GetChannels();
  if (!channels)
  {
    kodi::Log(ADDON_LOG_ERROR, "Failed to load channels");
    return false;
  }

  std::lock_guard<std::mutex> lock(m_mutex);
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
  capabilities.SetSupportsRecordings(false);
  capabilities.SetSupportsTimers(false);
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetBackendName(std::string& name)
{
  name = "EPGStation";
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetBackendVersion(std::string& version)
{
  std::lock_guard<std::mutex> lock(m_mutex);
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

PVR_ERROR CPvrClient::GetChannelsAmount(int& amount)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  amount = static_cast<int>(m_channels.size());
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetChannels(bool radio, kodi::addon::PVRChannelsResultSet& results)
{
  std::lock_guard<std::mutex> lock(m_mutex);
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
  std::lock_guard<std::mutex> lock(m_mutex);
  std::set<std::string> types;
  for (const auto& ch : m_channels)
    types.insert(ch.channelType);
  amount = static_cast<int>(types.size());
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetChannelGroups(bool radio, kodi::addon::PVRChannelGroupsResultSet& results)
{
  std::lock_guard<std::mutex> lock(m_mutex);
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
  std::lock_guard<std::mutex> lock(m_mutex);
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
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_uidToChannelId.find(channel.GetUniqueId());
    if (it == m_uidToChannelId.end())
      return PVR_ERROR_INVALID_PARAMETERS;
    channelId = it->second;
  }

  properties.emplace_back(PVR_STREAM_PROPERTY_STREAMURL,
                          m_api.LiveStreamUrl(channelId, m_settings.liveStreamMode));
  properties.emplace_back(PVR_STREAM_PROPERTY_MIMETYPE, "video/mp2t");
  properties.emplace_back(PVR_STREAM_PROPERTY_ISREALTIMESTREAM, "true");
  return PVR_ERROR_NO_ERROR;
}

PVR_ERROR CPvrClient::GetEPGForChannel(int channelUid,
                                       time_t start,
                                       time_t end,
                                       kodi::addon::PVREPGTagsResultSet& results)
{
  int64_t channelId = 0;
  {
    std::lock_guard<std::mutex> lock(m_mutex);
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
