/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#include "RecordedStream.h"

#include <algorithm>
#include <cstdio>
#include <thread>

#include <kodi/General.h>

namespace epgstation2
{

namespace
{
// Kodi asks whether a stream is seekable with this "whence" value.
constexpr int kSeekPossible = 0x10;
// FFmpeg asks for the stream size with this "whence" value.
constexpr int kAvSeekSize = 0x10000;

// How long to wait for new data at the end of a growing recording.
constexpr auto kGrowthWait = std::chrono::seconds(10);
constexpr auto kGrowthPoll = std::chrono::milliseconds(500);
// How often Length() asks the server for the current size.
constexpr auto kLengthRefresh = std::chrono::seconds(5);
} // namespace

bool RecordedStream::Open(const std::string& url)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  m_url = url;
  m_position = 0;
  m_length = 0;
  if (!Reopen(0))
    return false;
  kodi::Log(ADDON_LOG_INFO, "Opened recording stream %s (%lld bytes so far)", url.c_str(),
            static_cast<long long>(m_length));
  return true;
}

void RecordedStream::Close()
{
  std::lock_guard<std::mutex> lock(m_mutex);
  if (m_file)
    m_file->Close();
  m_file.reset();
  m_url.clear();
}

bool RecordedStream::Reopen(int64_t position)
{
  auto file = std::make_unique<kodi::vfs::CFile>();
  if (!file->OpenFile(m_url, ADDON_READ_NO_CACHE))
  {
    kodi::Log(ADDON_LOG_ERROR, "Failed to open %s", m_url.c_str());
    return false;
  }

  const int64_t length = file->GetLength();
  if (position > 0 && position < length && file->Seek(position, SEEK_SET) != position)
  {
    kodi::Log(ADDON_LOG_ERROR, "Failed to seek %s to %lld", m_url.c_str(),
              static_cast<long long>(position));
    return false;
  }

  if (m_file)
    m_file->Close();
  m_file = std::move(file);
  m_position = position;
  m_length = std::max(m_length, length);
  m_lengthCheckedAt = std::chrono::steady_clock::now();
  return true;
}

int64_t RecordedStream::QueryLength()
{
  kodi::vfs::FileStatus status;
  if (kodi::vfs::StatFile(m_url, status))
    m_length = std::max<int64_t>(m_length, static_cast<int64_t>(status.GetSize()));
  m_lengthCheckedAt = std::chrono::steady_clock::now();
  return m_length;
}

int RecordedStream::Read(unsigned char* buffer, unsigned int size)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  if (!m_file)
    return -1;

  ssize_t read = m_file->Read(buffer, size);
  if (read > 0)
  {
    m_position += read;
    return static_cast<int>(read);
  }

  // Reached the end of what was available when the file was opened. Wait for the
  // recording to grow, then continue from the same position on a new request.
  const auto deadline = std::chrono::steady_clock::now() + kGrowthWait;
  while (std::chrono::steady_clock::now() < deadline)
  {
    if (QueryLength() > m_position)
    {
      if (!Reopen(m_position))
        return -1;
      read = m_file->Read(buffer, size);
      if (read > 0)
      {
        m_position += read;
        return static_cast<int>(read);
      }
    }
    std::this_thread::sleep_for(kGrowthPoll);
  }

  // No new data for a while: the recording has finished (or stalled). End of stream.
  return 0;
}

int64_t RecordedStream::Seek(int64_t position, int whence)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  if (whence == kSeekPossible)
    return 1;
  if (whence == kAvSeekSize)
    return QueryLength();
  if (!m_file)
    return -1;

  int64_t target = position;
  if (whence == SEEK_CUR)
    target = m_position + position;
  else if (whence == SEEK_END)
    target = QueryLength() + position;

  if (target < 0)
    return -1;

  // Seeking beyond the data the current request can serve needs a new request.
  if (target >= m_file->GetLength())
  {
    QueryLength();
    if (target > m_length)
      target = m_length;
    if (!Reopen(target))
      return -1;
    return m_position;
  }

  const int64_t result = m_file->Seek(target, SEEK_SET);
  if (result >= 0)
    m_position = result;
  return result;
}

int64_t RecordedStream::Length()
{
  std::lock_guard<std::mutex> lock(m_mutex);
  if (std::chrono::steady_clock::now() - m_lengthCheckedAt >= kLengthRefresh)
    QueryLength();
  return m_length;
}

} // namespace epgstation2
