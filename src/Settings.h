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
  bool hideSubChannels = true;

  static Settings Load()
  {
    Settings s;
    s.serverUrl = kodi::addon::GetSettingString("server_url", "http://127.0.0.1:8888");
    s.liveStreamMode = kodi::addon::GetSettingInt("live_stream_mode", 0);
    s.hideSubChannels = kodi::addon::GetSettingBoolean("hide_sub_channels", true);
    return s;
  }
};

} // namespace epgstation2
