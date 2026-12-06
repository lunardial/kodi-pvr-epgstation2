/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

namespace epgstation2
{

// Minimal MPEG-TS helpers to read the program clock reference (PCR).
// Used to measure how much of a recording in progress has been written:
// (PCR at the end - PCR at the start) is the exact recorded duration.
namespace ts
{

constexpr size_t kPacketSize = 188;
constexpr uint8_t kSyncByte = 0x47;
constexpr uint64_t kPcrHz = 27000000; // 27 MHz
constexpr uint64_t kPcrWrap = (uint64_t{1} << 33) * 300;

struct Pcr
{
  int pid = -1;
  uint64_t value = 0; // in 27 MHz units
};

// Finds the first offset where three consecutive packets start with the sync byte.
inline std::optional<size_t> FindSync(const uint8_t* data, size_t size)
{
  for (size_t i = 0; i + 2 * kPacketSize < size; ++i)
  {
    if (data[i] == kSyncByte && data[i + kPacketSize] == kSyncByte &&
        data[i + 2 * kPacketSize] == kSyncByte)
      return i;
  }
  return std::nullopt;
}

// Returns the PCR carried by one packet, if any.
inline std::optional<Pcr> PacketPcr(const uint8_t* p)
{
  if (p[0] != kSyncByte)
    return std::nullopt;
  const int adaptationFieldControl = (p[3] >> 4) & 0x03;
  if (adaptationFieldControl != 2 && adaptationFieldControl != 3)
    return std::nullopt;
  const int adaptationLength = p[4];
  if (adaptationLength < 7 || (p[5] & 0x10) == 0) // PCR flag
    return std::nullopt;

  const uint64_t base = (uint64_t{p[6]} << 25) | (uint64_t{p[7]} << 17) |
                        (uint64_t{p[8]} << 9) | (uint64_t{p[9]} << 1) | (p[10] >> 7);
  const uint64_t extension = ((uint64_t{p[10]} & 0x01) << 8) | p[11];

  Pcr pcr;
  pcr.pid = ((p[1] & 0x1F) << 8) | p[2];
  pcr.value = base * 300 + extension;
  return pcr;
}

// Finds the first (or last) PCR in a buffer. With pid >= 0 only that PID is used.
inline std::optional<Pcr> FindPcr(const uint8_t* data, size_t size, int pid, bool last)
{
  const auto sync = FindSync(data, size);
  if (!sync)
    return std::nullopt;

  std::optional<Pcr> found;
  for (size_t offset = *sync; offset + kPacketSize <= size; offset += kPacketSize)
  {
    const auto pcr = PacketPcr(data + offset);
    if (!pcr || (pid >= 0 && pcr->pid != pid))
      continue;
    found = pcr;
    if (!last)
      break;
  }
  return found;
}

// Seconds from `first` to `last`, taking the 33-bit PCR wrap-around into account.
inline double Seconds(uint64_t first, uint64_t last)
{
  const uint64_t diff = last >= first ? last - first : last + kPcrWrap - first;
  return static_cast<double>(diff) / static_cast<double>(kPcrHz);
}


// Where a channel stream can start so that a player sees a decodable video picture with
// its sequence header first: the TS packet that begins a video PES whose payload starts
// with an MPEG-2 sequence header (0x000001B3) or an H.264 access unit delimiter/SPS.
// `pat` and `pmt` receive the latest PAT and PMT packets before that point so that they
// can be sent ahead of it. Returns std::nullopt if no such point is in the buffer.
struct StartPoint
{
  size_t offset = 0;
  std::optional<size_t> pat;
  std::optional<size_t> pmt;
};

inline std::optional<StartPoint> FindVideoStart(const uint8_t* data, size_t size)
{
  const auto sync = FindSync(data, size);
  if (!sync)
    return std::nullopt;

  StartPoint point;
  int pmtPid = -1;
  for (size_t offset = *sync; offset + kPacketSize <= size; offset += kPacketSize)
  {
    const uint8_t* p = data + offset;
    if (p[0] != kSyncByte)
      continue;
    const bool unitStart = (p[1] & 0x40) != 0;
    const int pid = ((p[1] & 0x1F) << 8) | p[2];
    const int afc = (p[3] >> 4) & 0x03;
    size_t payload = 4;
    if (afc == 2)
      continue;
    if (afc == 3)
      payload += 1 + p[4];
    if (payload >= kPacketSize || !unitStart)
      continue;
    const uint8_t* pl = p + payload;
    const size_t len = kPacketSize - payload;

    if (pid == 0)
    {
      // PAT: remember the first program's PMT PID.
      const size_t t = 1 + pl[0]; // pointer field
      if (t + 12 <= len && pl[t] == 0x00)
      {
        for (size_t i = t + 8; i + 4 <= len - 4; i += 4)
        {
          const int program = (pl[i] << 8) | pl[i + 1];
          if (program != 0)
          {
            pmtPid = ((pl[i + 2] & 0x1F) << 8) | pl[i + 3];
            break;
          }
        }
      }
      point.pat = offset;
      continue;
    }
    if (pid == pmtPid)
    {
      point.pmt = offset;
      continue;
    }

    // PES start of a video stream (stream_id 0xE0-0xEF).
    if (len >= 9 && pl[0] == 0 && pl[1] == 0 && pl[2] == 1 && (pl[3] & 0xF0) == 0xE0)
    {
      const size_t es = 9 + pl[8];
      if (es + 5 <= len && pl[es] == 0 && pl[es + 1] == 0 &&
          ((pl[es + 2] == 1 && pl[es + 3] == 0xB3) ||                       // MPEG-2
           (pl[es + 2] == 0 && pl[es + 3] == 1 && (pl[es + 4] & 0x1F) == 9))) // H.264 AUD
      {
        if (point.pat && point.pmt)
        {
          point.offset = offset;
          return point;
        }
      }
    }
  }
  return std::nullopt;
}

} // namespace ts
} // namespace epgstation2
