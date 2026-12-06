/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#include "LiveStream.h"

#include "TsPcr.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <optional>

#include <kodi/General.h>

namespace epgstation2
{

namespace
{
constexpr size_t kChunk = 64 * 1024;
constexpr size_t kMaxPrebuffer = 16 * 1024 * 1024; // safety cap (~4 s of BS at full rate)
constexpr auto kMaxPrebufferTime = std::chrono::seconds(8);
} // namespace

bool LiveStream::Open(const std::string& url, double prebufferSeconds)
{
  Close();

  auto file = std::make_unique<kodi::vfs::CFile>();
  if (!file->OpenFile(url, ADDON_READ_NO_CACHE))
  {
    kodi::Log(ADDON_LOG_ERROR, "Failed to open live stream %s", url.c_str());
    return false;
  }

  // Read until the stream can start at a video sequence header (so that Kodi gets the
  // codec parameters from the first video packet instead of waiting for a later one) and
  // the PCR shows `prebufferSeconds` of broadcast time after that point.
  const auto started = std::chrono::steady_clock::now();
  std::vector<uint8_t> buffer;
  buffer.reserve(4 * 1024 * 1024);
  std::optional<ts::StartPoint> start;
  std::optional<ts::Pcr> first;
  double buffered = 0.0;
  while ((!start || buffered < prebufferSeconds) && buffer.size() < kMaxPrebuffer &&
         std::chrono::steady_clock::now() - started < kMaxPrebufferTime)
  {
    const size_t old = buffer.size();
    buffer.resize(old + kChunk);
    const ssize_t read = file->Read(buffer.data() + old, kChunk);
    if (read <= 0)
    {
      buffer.resize(old);
      break;
    }
    buffer.resize(old + static_cast<size_t>(read));

    if (!start)
      start = ts::FindVideoStart(buffer.data(), buffer.size());
    if (!start)
      continue;
    if (!first)
      first = ts::FindPcr(buffer.data() + start->offset, buffer.size() - start->offset, -1, false);
    if (first)
    {
      // Only the newest data can hold a later PCR; look a little before it so
      // that a packet split across two reads is still found.
      size_t from = old > 2 * ts::kPacketSize ? old - 2 * ts::kPacketSize : 0;
      from = std::max(from, start->offset);
      if (const auto last = ts::FindPcr(buffer.data() + from, buffer.size() - from, first->pid, true))
        buffered = ts::Seconds(first->value, last->value);
    }
  }

  if (start)
  {
    // PAT and PMT first, then everything from the sequence header on.
    std::vector<uint8_t> aligned;
    aligned.reserve(buffer.size() - start->offset + 2 * ts::kPacketSize);
    for (const auto table : {start->pat, start->pmt})
      aligned.insert(aligned.end(), buffer.begin() + *table,
                     buffer.begin() + *table + ts::kPacketSize);
    aligned.insert(aligned.end(), buffer.begin() + start->offset, buffer.end());
    buffer = std::move(aligned);
  }

  const double waited =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
  kodi::Log(ADDON_LOG_DEBUG, "Live stream pre-buffered %.2f s (%zu KB, %s) in %.2f s", buffered,
            buffer.size() / 1024, start ? "aligned to a sequence header" : "not aligned", waited);

  if (buffer.empty())
  {
    kodi::Log(ADDON_LOG_ERROR, "No data from live stream %s", url.c_str());
    file->Close();
    return false;
  }

  std::lock_guard<std::mutex> lock(m_mutex);
  m_file = std::move(file);
  m_prebuffer = std::move(buffer);
  m_prebufferPos = 0;
  m_openedAt = std::chrono::steady_clock::now();
  m_bytesRead = 0;
  m_nextReport = 0;
  m_open = true;
  return true;
}

void LiveStream::Close()
{
  m_open = false;
  std::lock_guard<std::mutex> lock(m_mutex);
  if (m_file)
    m_file->Close();
  m_file.reset();
  m_prebuffer.clear();
  m_prebuffer.shrink_to_fit();
  m_prebufferPos = 0;
}

int LiveStream::Read(unsigned char* buffer, unsigned int size)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  if (!m_file)
    return -1;

  int result;
  const auto started = std::chrono::steady_clock::now();
  if (m_prebufferPos < m_prebuffer.size())
  {
    const size_t n = std::min<size_t>(size, m_prebuffer.size() - m_prebufferPos);
    std::memcpy(buffer, m_prebuffer.data() + m_prebufferPos, n);
    m_prebufferPos += n;
    if (m_prebufferPos == m_prebuffer.size())
    {
      m_prebuffer.clear();
      m_prebuffer.shrink_to_fit();
      m_prebufferPos = 0;
    }
    result = static_cast<int>(n);
  }
  else
  {
    const ssize_t read = m_file->Read(buffer, size);
    result = read < 0 ? -1 : static_cast<int>(read);
  }

  // Diagnostics for slow channel starts: blocking reads and the overall read pace.
  const auto now = std::chrono::steady_clock::now();
  const double blocked = std::chrono::duration<double>(now - started).count();
  if (blocked > 0.2)
    kodi::Log(ADDON_LOG_DEBUG, "Live stream read of %u bytes blocked %.2f s", size, blocked);
  if (result > 0)
  {
    m_bytesRead += result;
    if (m_bytesRead >= m_nextReport && m_nextReport <= 16 * 1024 * 1024)
    {
      kodi::Log(ADDON_LOG_DEBUG, "Live stream: %lld KB read %.2f s after open (read size %u)",
                static_cast<long long>(m_bytesRead / 1024),
                std::chrono::duration<double>(now - m_openedAt).count(), size);
      m_nextReport += 1024 * 1024;
    }
  }
  return result;
}

} // namespace epgstation2
