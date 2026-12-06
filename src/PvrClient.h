/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include "EpgStationClient.h"
#include "Settings.h"

#include <map>
#include <mutex>
#include <string>
#include <vector>

#include <kodi/addon-instance/PVR.h>

class ATTR_DLL_LOCAL CPvrClient : public kodi::addon::CInstancePVRClient
{
public:
  explicit CPvrClient(const kodi::addon::IInstanceInfo& instance);
  ~CPvrClient() override = default;

  // Connects to EPGStation and loads the channel list. Never throws.
  void Connect();

  // General
  PVR_ERROR GetCapabilities(kodi::addon::PVRCapabilities& capabilities) override;
  PVR_ERROR GetBackendName(std::string& name) override;
  PVR_ERROR GetBackendVersion(std::string& version) override;
  PVR_ERROR GetBackendHostname(std::string& hostname) override;
  PVR_ERROR GetConnectionString(std::string& connection) override;

  // Channels
  PVR_ERROR GetChannelsAmount(int& amount) override;
  PVR_ERROR GetChannels(bool radio, kodi::addon::PVRChannelsResultSet& results) override;
  PVR_ERROR GetChannelGroupsAmount(int& amount) override;
  PVR_ERROR GetChannelGroups(bool radio, kodi::addon::PVRChannelGroupsResultSet& results) override;
  PVR_ERROR GetChannelGroupMembers(const kodi::addon::PVRChannelGroup& group,
                                   kodi::addon::PVRChannelGroupMembersResultSet& results) override;
  PVR_ERROR GetChannelStreamProperties(
      const kodi::addon::PVRChannel& channel,
      PVR_SOURCE source,
      std::vector<kodi::addon::PVRStreamProperty>& properties) override;

  // EPG
  PVR_ERROR GetEPGForChannel(int channelUid,
                             time_t start,
                             time_t end,
                             kodi::addon::PVREPGTagsResultSet& results) override;

private:
  static std::optional<std::string> HttpGet(const std::string& url);
  static unsigned int ToUniqueId(int64_t channelId);
  static int ChannelNumber(const epgstation2::Channel& channel);
  static bool IsRadio(const epgstation2::Channel& channel);
  static bool IsSubChannel(const epgstation2::Channel& channel);
  std::string GroupName(const std::string& channelType) const;
  bool LoadChannels();

  epgstation2::Settings m_settings;
  epgstation2::EpgStationClient m_api;

  std::mutex m_mutex;
  bool m_connected = false;
  std::string m_backendVersion;
  std::vector<epgstation2::Channel> m_channels;
  std::map<unsigned int, int64_t> m_uidToChannelId;
};
