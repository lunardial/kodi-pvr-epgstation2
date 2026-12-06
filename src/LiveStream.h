/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <kodi/Filesystem.h>

namespace epgstation2
{

// Live TV stream read by the add-on (see LiveProxy), with a short pre-buffer.
//
// Mirakurun starts sending a channel almost immediately but only at broadcast speed.
// Handing it to Kodi as a plain URL makes Kodi start playback with a fraction of a
// second buffered, run dry a few seconds later and stall to re-buffer. The stream is
// therefore started at a video sequence header and the first second (measured with
// the PCR) is read before any of it is passed on.
class ATTR_DLL_LOCAL LiveStream
{
public:
  bool Open(const std::string& url, double prebufferSeconds);
  void Close();
  bool IsOpen() const { return m_open; }
  int Read(unsigned char* buffer, unsigned int size);

private:
  std::mutex m_mutex;
  std::unique_ptr<kodi::vfs::CFile> m_file;
  std::vector<uint8_t> m_prebuffer;
  size_t m_prebufferPos = 0;
  std::atomic<bool> m_open{false};
};

} // namespace epgstation2
