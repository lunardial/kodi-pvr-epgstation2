/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#include "EpgStationClient.h"

#include <algorithm>
#include <cctype>

#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace epgstation2
{

namespace
{

template<typename T>
T Value(const json& obj, const char* key, T fallback)
{
  const auto it = obj.find(key);
  if (it == obj.end() || it->is_null())
    return fallback;
  try
  {
    return it->get<T>();
  }
  catch (const json::exception&)
  {
    return fallback;
  }
}

std::optional<json> ParseJson(const std::string& body)
{
  json doc = json::parse(body, nullptr, false);
  if (doc.is_discarded())
    return std::nullopt;
  return doc;
}

} // namespace

EpgStationClient::EpgStationClient(const std::string& serverUrl, HttpGet httpGet)
  : m_baseUrl(NormalizeBaseUrl(serverUrl)), m_httpGet(std::move(httpGet))
{
}

std::string EpgStationClient::NormalizeBaseUrl(const std::string& url)
{
  std::string result = url;

  // Drop the SPA fragment ("/#/") that is shown in the browser's address bar.
  const auto hash = result.find('#');
  if (hash != std::string::npos)
    result.erase(hash);

  // Trim whitespace and trailing slashes.
  const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
  result.erase(result.begin(), std::find_if(result.begin(), result.end(), notSpace));
  result.erase(std::find_if(result.rbegin(), result.rend(), notSpace).base(), result.end());
  while (!result.empty() && result.back() == '/')
    result.pop_back();

  if (!result.empty() && result.find("://") == std::string::npos)
    result = "http://" + result;

  return result;
}

std::optional<std::string> EpgStationClient::GetVersion() const
{
  const auto body = m_httpGet(m_baseUrl + "/api/version");
  if (!body)
    return std::nullopt;
  return ParseVersion(*body);
}

std::optional<std::vector<Channel>> EpgStationClient::GetChannels() const
{
  const auto body = m_httpGet(m_baseUrl + "/api/channels");
  if (!body)
    return std::nullopt;
  return ParseChannels(*body);
}

std::optional<std::vector<Program>> EpgStationClient::GetPrograms(int64_t channelId,
                                                                  time_t start,
                                                                  time_t end) const
{
  // EPGStation only keeps programs from now on, so never ask for the past.
  const time_t now = std::time(nullptr);
  const time_t from = std::max(start, now - 3600);
  if (end <= from)
    return std::vector<Program>{};

  const int days = static_cast<int>(std::clamp<time_t>((end - from + 86399) / 86400, 1, 8));
  const std::string url = m_baseUrl + "/api/schedules/" + std::to_string(channelId) +
                          "?startAt=" + std::to_string(static_cast<int64_t>(from) * 1000) +
                          "&days=" + std::to_string(days) + "&isHalfWidth=true";

  const auto body = m_httpGet(url);
  if (!body)
    return std::nullopt;

  auto programs = ParsePrograms(*body);
  if (!programs)
    return std::nullopt;

  programs->erase(std::remove_if(programs->begin(), programs->end(),
                                 [&](const Program& p)
                                 { return p.endTime <= start || p.startTime >= end; }),
                  programs->end());
  return programs;
}

std::string EpgStationClient::ChannelLogoUrl(int64_t channelId) const
{
  return m_baseUrl + "/api/channels/" + std::to_string(channelId) + "/logo";
}

std::string EpgStationClient::LiveStreamUrl(int64_t channelId, int mode) const
{
  return m_baseUrl + "/api/streams/live/" + std::to_string(channelId) +
         "/m2ts?mode=" + std::to_string(mode);
}

std::optional<std::string> EpgStationClient::ParseVersion(const std::string& body)
{
  const auto doc = ParseJson(body);
  if (!doc || !doc->is_object())
    return std::nullopt;
  const auto version = Value<std::string>(*doc, "version", "");
  if (version.empty())
    return std::nullopt;
  return version;
}

std::optional<std::vector<Channel>> EpgStationClient::ParseChannels(const std::string& body)
{
  const auto doc = ParseJson(body);
  if (!doc || !doc->is_array())
    return std::nullopt;

  std::vector<Channel> channels;
  channels.reserve(doc->size());
  for (const auto& item : *doc)
  {
    if (!item.is_object())
      continue;
    Channel ch;
    ch.id = Value<int64_t>(item, "id", 0);
    ch.serviceId = Value<int>(item, "serviceId", 0);
    ch.networkId = Value<int>(item, "networkId", 0);
    ch.remoteControlKeyId = Value<int>(item, "remoteControlKeyId", 0);
    ch.serviceType = Value<int>(item, "type", 0x01);
    ch.name = Value<std::string>(item, "name", "");
    ch.channelType = Value<std::string>(item, "channelType", "");
    ch.physicalChannel = Value<std::string>(item, "channel", "");
    ch.hasLogoData = Value<bool>(item, "hasLogoData", false);
    if (ch.id == 0)
      continue;
    channels.push_back(std::move(ch));
  }
  return channels;
}

std::optional<std::vector<Program>> EpgStationClient::ParsePrograms(const std::string& body)
{
  const auto doc = ParseJson(body);
  if (!doc || !doc->is_array())
    return std::nullopt;

  std::vector<Program> programs;
  for (const auto& schedule : *doc)
  {
    const auto it = schedule.find("programs");
    if (it == schedule.end() || !it->is_array())
      continue;
    for (const auto& item : *it)
    {
      Program p;
      p.id = Value<int64_t>(item, "id", 0);
      p.channelId = Value<int64_t>(item, "channelId", 0);
      p.startTime = static_cast<time_t>(Value<int64_t>(item, "startAt", 0) / 1000);
      p.endTime = static_cast<time_t>(Value<int64_t>(item, "endAt", 0) / 1000);
      p.name = Value<std::string>(item, "name", "");
      p.description = Value<std::string>(item, "description", "");
      p.extended = Value<std::string>(item, "extended", "");
      p.genre1 = Value<int>(item, "genre1", -1);
      p.subGenre1 = Value<int>(item, "subGenre1", -1);
      if (p.id == 0 || p.endTime <= p.startTime)
        continue;
      programs.push_back(std::move(p));
    }
  }
  return programs;
}

} // namespace epgstation2
