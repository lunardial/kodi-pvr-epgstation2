/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#include "PositionStore.h"

#include <kodi/Filesystem.h>
#include <nlohmann/json.hpp>

namespace epgstation2
{

namespace
{
std::string StorePath()
{
  return kodi::addon::GetUserPath("positions.json");
}
} // namespace

void PositionStore::Load()
{
  std::lock_guard<std::mutex> lock(m_mutex);
  m_positions.clear();

  kodi::vfs::CFile file;
  if (!file.OpenFile(StorePath()))
    return; // nothing saved yet

  std::string body;
  char buffer[4096];
  ssize_t read = 0;
  while ((read = file.Read(buffer, sizeof(buffer))) > 0)
    body.append(buffer, static_cast<size_t>(read));

  const auto doc = nlohmann::json::parse(body, nullptr, false);
  if (!doc.is_object())
    return;
  for (const auto& [id, position] : doc.items())
    if (position.is_number_integer())
      m_positions[id] = position.get<int>();
}

int PositionStore::Get(const std::string& recordingId) const
{
  std::lock_guard<std::mutex> lock(m_mutex);
  const auto it = m_positions.find(recordingId);
  return it == m_positions.end() ? 0 : it->second;
}

void PositionStore::Set(const std::string& recordingId, int position)
{
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (position > 0)
      m_positions[recordingId] = position;
    else
      m_positions.erase(recordingId);
  }
  Save();
}

void PositionStore::Save() const
{
  nlohmann::json doc = nlohmann::json::object();
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& [id, position] : m_positions)
      doc[id] = position;
  }

  const std::string folder = kodi::addon::GetUserPath();
  if (!kodi::vfs::DirectoryExists(folder))
    kodi::vfs::CreateDirectory(folder);

  kodi::vfs::CFile file;
  if (!file.OpenFileForWrite(StorePath(), true))
  {
    kodi::Log(ADDON_LOG_ERROR, "Failed to save resume positions to %s", StorePath().c_str());
    return;
  }
  const std::string body = doc.dump();
  file.Write(body.data(), body.size());
}

} // namespace epgstation2
