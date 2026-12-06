/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include <kodi/Filesystem.h>

namespace epgstation2
{

// Seekable HTTP stream for a recording that is still being written ("chasing playback").
//
// EPGStation serves a video file with the size it had when the request was made, so a
// plain HTTP playback stops at that point. This stream reopens the file whenever it
// reaches the known end and the file has grown, and keeps the length up to date so
// that Kodi can seek within everything recorded so far.
class ATTR_DLL_LOCAL RecordedStream
{
public:
  bool Open(const std::string& url);
  void Close();

  int Read(unsigned char* buffer, unsigned int size);
  int64_t Seek(int64_t position, int whence);
  int64_t Length();
  // Seconds recorded so far, measured from the PCR at the start and at the end of
  // the file. std::nullopt until it could be measured.
  std::optional<double> RecordedSeconds();

private:
  bool Reopen(int64_t position);
  int64_t QueryLength();
  void ReadFirstPcr();

  std::mutex m_mutex;
  std::string m_url;
  std::unique_ptr<kodi::vfs::CFile> m_file;
  int64_t m_position = 0;
  int64_t m_length = 0;
  std::chrono::steady_clock::time_point m_lengthCheckedAt;
  int m_pcrPid = -1;
  std::optional<uint64_t> m_firstPcr;
  std::optional<double> m_recordedSeconds;
};

} // namespace epgstation2
