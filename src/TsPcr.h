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

} // namespace ts
} // namespace epgstation2
