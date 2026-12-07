/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include <cstddef>
#include <cstdint>

namespace epgstation2::mpeg2
{

enum class PictureStructure
{
  Unknown,
  TopField,
  BottomField,
  Frame,
};

// Picture structure of an MPEG-2 video picture (from its picture coding extension).
//
// Broadcasts may code interlaced video as field pictures: one picture per field, two
// per frame. TSDemux returns each field as a packet of its own, while Kodi (like
// FFmpeg's demuxer) expects both fields of a frame in one packet.
inline PictureStructure GetPictureStructure(const uint8_t* data, size_t size)
{
  for (size_t i = 0; i + 6 < size; ++i)
  {
    if (data[i] != 0 || data[i + 1] != 0 || data[i + 2] != 1)
      continue;
    // extension_start_code with extension id 8: picture coding extension
    if (data[i + 3] == 0xb5 && (data[i + 4] >> 4) == 0x8)
    {
      switch (data[i + 6] & 0x03)
      {
        case 1:
          return PictureStructure::TopField;
        case 2:
          return PictureStructure::BottomField;
        case 3:
          return PictureStructure::Frame;
        default:
          return PictureStructure::Unknown;
      }
    }
  }
  return PictureStructure::Unknown;
}

inline bool IsField(PictureStructure structure)
{
  return structure == PictureStructure::TopField || structure == PictureStructure::BottomField;
}

} // namespace epgstation2::mpeg2
