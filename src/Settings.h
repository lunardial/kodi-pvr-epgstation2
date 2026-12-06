/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include <string>

#include <kodi/AddonBase.h>

namespace epgstation2
{

struct Settings
{
  std::string serverUrl;
  int liveStreamMode = 0;
  std::string mirakurunUrl; // empty: live TV through EPGStation
  int mirakurunPrebufferMs = 1000; // 0: hand the URL to Kodi
  bool mirakurunRealtime = true;
  bool hideSubChannels = true;
  bool preferEncoded = false;

  static Settings Load()
  {
    Settings s;
    s.serverUrl = kodi::addon::GetSettingString("server_url", "http://127.0.0.1:8888");
    s.liveStreamMode = kodi::addon::GetSettingInt("live_stream_mode", 0);
    s.mirakurunUrl = kodi::addon::GetSettingString("mirakurun_url", "");
    s.mirakurunPrebufferMs = kodi::addon::GetSettingInt("mirakurun_prebuffer_ms", 1000);
    s.mirakurunRealtime = kodi::addon::GetSettingBoolean("mirakurun_realtime", true);
    s.hideSubChannels = kodi::addon::GetSettingBoolean("hide_sub_channels", true);
    s.preferEncoded = kodi::addon::GetSettingBoolean("prefer_encoded", false);
    return s;
  }
};

} // namespace epgstation2
