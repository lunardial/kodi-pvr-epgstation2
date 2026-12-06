/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include <regex>
#include <string>
#include <utility>

namespace epgstation2
{

// Quoted parts 「...」 are kept: for movies and specials they are the actual title.
//
// Turns a program title into a keyword for a rule ("record series").
// Japanese EPG titles carry per-episode parts that would never match the next
// episode, e.g. "[字]", "【新】", "<レターボックスサイズ>", "#12", "第3話".
//   "アニメ　ぼくらの日常 #12「再会」[字]" -> "アニメ　ぼくらの日常"
#define DIGITS "(?:[0-9]|０|１|２|３|４|５|６|７|８|９)"

// True if the string is well-formed UTF-8.
inline bool IsValidUtf8(const std::string& s)
{
  size_t i = 0;
  while (i < s.size())
  {
    const auto c = static_cast<unsigned char>(s[i]);
    size_t len = 0;
    if (c < 0x80)
      len = 1;
    else if ((c & 0xE0) == 0xC0)
      len = 2;
    else if ((c & 0xF0) == 0xE0)
      len = 3;
    else if ((c & 0xF8) == 0xF0)
      len = 4;
    else
      return false;
    if (i + len > s.size())
      return false;
    for (size_t k = 1; k < len; ++k)
      if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80)
        return false;
    i += len;
  }
  return true;
}

inline std::string CleanSeriesTitle(const std::string& title)
{
  std::string s = title;

  // Remove bracketed notes.
  const std::pair<const char*, const char*> brackets[] = {
      {"[", "]"}, {"【", "】"}, {"<", ">"}, {"＜", "＞"}, {"［", "］"}};
  for (const auto& [open, close] : brackets)
  {
    for (;;)
    {
      const auto begin = s.find(open);
      if (begin == std::string::npos)
        break;
      const auto end = s.find(close, begin);
      if (end == std::string::npos)
        break;
      s.erase(begin, end - begin + std::char_traits<char>::length(close));
    }
  }

  // Cut at the episode number / subtitle: "#12", "＃12", "第3話", "第3回", "(3)".
  // std::regex works on bytes: multi-byte characters must never appear inside a
  // bracket expression (that would match single bytes of a UTF-8 sequence and cut
  // a character in half), so they are written as alternations instead.
  static const std::regex episode(
      "(?:#|＃) *" DIGITS "+"
      "|第 *(?:" DIGITS "|一|二|三|四|五|六|七|八|九|十|百)+ *(?:話|回|夜|章)"
      "|(?:\\(|（) *" DIGITS "+ *(?:\\)|）)");
  std::smatch match;
  if (std::regex_search(s, match, episode) && match.position(0) > 0)
    s.erase(static_cast<size_t>(match.position(0)));

  // Trim ASCII and full-width spaces.
  const auto isSpace = [&](size_t pos) -> size_t
  {
    if (pos < s.size() && (s[pos] == ' ' || s[pos] == '\t'))
      return 1;
    if (s.compare(pos, 3, "　") == 0)
      return 3;
    return 0;
  };
  while (!s.empty() && isSpace(0))
    s.erase(0, isSpace(0));
  for (;;)
  {
    if (!s.empty() && (s.back() == ' ' || s.back() == '\t'))
      s.pop_back();
    else if (s.size() >= 3 && s.compare(s.size() - 3, 3, "　") == 0)
      s.erase(s.size() - 3);
    else
      break;
  }

  // Never hand out a broken string (it would make the JSON request fail).
  return s.empty() || !IsValidUtf8(s) ? title : s;
}

#undef DIGITS

} // namespace epgstation2
