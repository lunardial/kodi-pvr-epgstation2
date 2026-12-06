/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#include "Addon.h"

#include "PvrClient.h"

ADDON_STATUS CEpgStation2Addon::SetSetting(const std::string& settingName,
                                           const kodi::addon::CSettingValue& settingValue)
{
  // Settings are read once when the PVR client starts; Kodi restarts the client on change.
  kodi::Log(ADDON_LOG_INFO, "Setting '%s' changed, restart required", settingName.c_str());
  return ADDON_STATUS_NEED_RESTART;
}

ADDON_STATUS CEpgStation2Addon::CreateInstance(const kodi::addon::IInstanceInfo& instance,
                                               KODI_ADDON_INSTANCE_HDL& hdl)
{
  if (!instance.IsType(ADDON_INSTANCE_PVR))
    return ADDON_STATUS_UNKNOWN;

  auto* client = new CPvrClient(instance);
  client->Connect();
  hdl = client;
  return ADDON_STATUS_OK;
}

ADDONCREATOR(CEpgStation2Addon)
