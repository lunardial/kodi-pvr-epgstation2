/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include <map>
#include <mutex>
#include <string>

#include <kodi/AddonBase.h>

namespace epgstation2
{

// Resume positions of recordings, kept in the add-on's profile folder.
// EPGStation has no place for them, and once an add-on reports that it handles
// last played positions Kodi stops keeping them itself.
class ATTR_DLL_LOCAL PositionStore
{
public:
  void Load();
  int Get(const std::string& recordingId) const;
  void Set(const std::string& recordingId, int position);

private:
  void Save() const;

  mutable std::mutex m_mutex;
  std::map<std::string, int> m_positions;
};

} // namespace epgstation2
