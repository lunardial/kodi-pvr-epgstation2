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
  static const std::regex episode(
      R"((#|＃)\s*[0-9０-９]+|第\s*([0-9０-９]|[一二三四五六七八九十百])+\s*(話|回|夜|章)|[(（]\s*[0-9０-９]+\s*[)）])");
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

  return s.empty() ? title : s;
}

} // namespace epgstation2
