/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#include "EpgStationClient.h"

#include <algorithm>
#include <cctype>
#include <iterator>

#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace
{
// Serializes without throwing on invalid UTF-8 (replaced with U+FFFD).
std::string Dump(const json& j)
{
  return j.dump(-1, ' ', false, json::error_handler_t::replace);
}
} // namespace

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

EpgStationClient::EpgStationClient(const std::string& serverUrl, HttpRequest httpRequest)
  : m_baseUrl(NormalizeBaseUrl(serverUrl)), m_httpRequest(std::move(httpRequest))
{
}

std::optional<std::string> EpgStationClient::Get(const std::string& url) const
{
  return m_httpRequest("GET", url, "");
}

std::optional<std::string> EpgStationClient::Send(const std::string& method,
                                                  const std::string& url,
                                                  const std::string& body) const
{
  return m_httpRequest(method, url, body);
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
  const auto body = Get(m_baseUrl + "/api/version");
  if (!body)
    return std::nullopt;
  return ParseVersion(*body);
}

std::optional<std::vector<Channel>> EpgStationClient::GetChannels() const
{
  const auto body = Get(m_baseUrl + "/api/channels");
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

  const auto body = Get(url);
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

std::optional<std::vector<Recording>> EpgStationClient::FetchRecordings(const std::string& path) const
{
  constexpr int kPageSize = 100;
  std::vector<Recording> all;
  for (int offset = 0;; offset += kPageSize)
  {
    const auto body = Get(m_baseUrl + path + "?isHalfWidth=true&offset=" + std::to_string(offset) +
                          "&limit=" + std::to_string(kPageSize));
    if (!body)
      return std::nullopt;
    auto page = ParseRecordings(*body);
    if (!page)
      return std::nullopt;

    const bool lastPage = page->first.size() < static_cast<size_t>(kPageSize) ||
                          offset + kPageSize >= page->second;
    std::move(page->first.begin(), page->first.end(), std::back_inserter(all));
    if (lastPage)
      break;
  }
  return all;
}

std::optional<std::vector<Recording>> EpgStationClient::GetRecordings() const
{
  // /api/recorded only returns finished recordings; in-progress ones live in /api/recording.
  auto recordings = FetchRecordings("/api/recorded");
  if (!recordings)
    return std::nullopt;

  auto inProgress = FetchRecordings("/api/recording");
  if (!inProgress)
    return std::nullopt;
  for (auto& r : *inProgress)
  {
    r.isRecording = true;
    recordings->push_back(std::move(r));
  }
  return recordings;
}

std::optional<std::vector<Recording>> EpgStationClient::GetInProgressRecordings() const
{
  auto recordings = FetchRecordings("/api/recording");
  if (recordings)
    for (auto& r : *recordings)
      r.isRecording = true;
  return recordings;
}

std::optional<std::string> EpgStationClient::GetRecordingsSignature() const
{
  // Cheap fingerprint of the recording list: newest finished recording, total count
  // and the ids of in-progress recordings. Changes whenever a recording starts,
  // finishes or is deleted.
  const auto recorded = Get(m_baseUrl + "/api/recorded?isHalfWidth=true&offset=0&limit=1");
  const auto recording = Get(m_baseUrl + "/api/recording?isHalfWidth=true&offset=0&limit=100");
  if (!recorded || !recording)
    return std::nullopt;

  const auto finished = ParseRecordings(*recorded);
  const auto active = ParseRecordings(*recording);
  if (!finished || !active)
    return std::nullopt;

  std::string signature = std::to_string(finished->second) + ":";
  if (!finished->first.empty())
    signature += std::to_string(finished->first.front().id);
  signature += ":";
  for (const auto& r : active->first)
    signature += std::to_string(r.id) + ",";
  return signature;
}

bool EpgStationClient::DeleteRecording(int64_t recordedId) const
{
  return Send("DELETE", m_baseUrl + "/api/recorded/" + std::to_string(recordedId)).has_value();
}

std::optional<StorageUsage> EpgStationClient::GetStorageUsage() const
{
  const auto body = Get(m_baseUrl + "/api/storages");
  if (!body)
    return std::nullopt;
  return ParseStorages(*body);
}

std::optional<std::vector<Reserve>> EpgStationClient::GetReserves() const
{
  constexpr int kPageSize = 100;
  std::vector<Reserve> all;
  for (int offset = 0;; offset += kPageSize)
  {
    const auto body = Get(m_baseUrl + "/api/reserves?type=all&isHalfWidth=true&offset=" +
                          std::to_string(offset) + "&limit=" + std::to_string(kPageSize));
    if (!body)
      return std::nullopt;
    auto page = ParseReserves(*body);
    if (!page)
      return std::nullopt;
    const bool lastPage = page->first.size() < static_cast<size_t>(kPageSize) ||
                          offset + kPageSize >= page->second;
    std::move(page->first.begin(), page->first.end(), std::back_inserter(all));
    if (lastPage)
      break;
  }
  return all;
}

std::optional<std::vector<Rule>> EpgStationClient::GetRules() const
{
  constexpr int kPageSize = 100;
  std::vector<Rule> all;
  for (int offset = 0;; offset += kPageSize)
  {
    const auto body = Get(m_baseUrl + "/api/rules?offset=" + std::to_string(offset) +
                          "&limit=" + std::to_string(kPageSize));
    if (!body)
      return std::nullopt;
    auto page = ParseRules(*body);
    if (!page)
      return std::nullopt;
    const bool lastPage = page->first.size() < static_cast<size_t>(kPageSize) ||
                          offset + kPageSize >= page->second;
    std::move(page->first.begin(), page->first.end(), std::back_inserter(all));
    if (lastPage)
      break;
  }
  return all;
}

namespace
{
std::optional<int64_t> IdFromResponse(const std::optional<std::string>& body, const char* key)
{
  if (!body)
    return std::nullopt;
  const auto doc = ParseJson(*body);
  if (!doc || !doc->is_object())
    return std::nullopt;
  const auto id = Value<int64_t>(*doc, key, 0);
  if (id == 0)
    return std::nullopt;
  return id;
}
} // namespace

std::optional<int64_t> EpgStationClient::AddReserve(int64_t programId) const
{
  const json body = {{"programId", programId}, {"allowEndLack", false}};
  return IdFromResponse(Send("POST", m_baseUrl + "/api/reserves", Dump(body)), "reserveId");
}

std::optional<int64_t> EpgStationClient::AddTimeReserve(const std::string& name,
                                                        int64_t channelId,
                                                        time_t start,
                                                        time_t end) const
{
  const json body = {{"allowEndLack", false},
                     {"timeSpecifiedOption",
                      {{"name", name},
                       {"channelId", channelId},
                       {"startAt", static_cast<int64_t>(start) * 1000},
                       {"endAt", static_cast<int64_t>(end) * 1000}}}};
  return IdFromResponse(Send("POST", m_baseUrl + "/api/reserves", Dump(body)), "reserveId");
}

bool EpgStationClient::DeleteReserve(int64_t reserveId) const
{
  return Send("DELETE", m_baseUrl + "/api/reserves/" + std::to_string(reserveId)).has_value();
}

bool EpgStationClient::UnskipReserve(int64_t reserveId) const
{
  return Send("DELETE", m_baseUrl + "/api/reserves/" + std::to_string(reserveId) + "/skip")
      .has_value();
}

std::string EpgStationClient::BuildRuleBody(const std::string& keyword,
                                            int64_t channelId,
                                            bool fullText,
                                            bool enable)
{
  json search = {{"keyword", keyword},
                 {"keyCS", false},
                 {"keyRegExp", false},
                 {"name", true},
                 {"description", fullText},
                 {"extended", fullText},
                 {"isFree", false}};
  if (channelId != 0)
    search["channelIds"] = json::array({channelId});
  else
    search.update({{"GR", true}, {"BS", true}, {"CS", true}, {"SKY", true}});

  const json body = {{"isTimeSpecification", false},
                     {"searchOption", search},
                     {"reserveOption",
                      {{"enable", enable}, {"allowEndLack", false}, {"avoidDuplicate", false}}}};
  return Dump(body);
}

std::optional<int64_t> EpgStationClient::AddRule(const std::string& keyword,
                                                 int64_t channelId,
                                                 bool fullText,
                                                 bool enable) const
{
  return IdFromResponse(
      Send("POST", m_baseUrl + "/api/rules", BuildRuleBody(keyword, channelId, fullText, enable)),
      "ruleId");
}

std::optional<std::string> EpgStationClient::PatchRuleSearch(const std::string& ruleJson,
                                                             const std::string& keyword,
                                                             int64_t channelId,
                                                             bool fullText)
{
  auto rule = ParseJson(ruleJson);
  if (!rule || !rule->is_object())
    return std::nullopt;

  // GET returns the rule with its id; PUT expects only the options.
  rule->erase("id");
  rule->erase("reservesCnt");

  auto& search = (*rule)["searchOption"];
  if (!search.is_object())
    search = json::object();
  search["keyword"] = keyword;
  search["name"] = true;
  search["description"] = fullText;
  search["extended"] = fullText;

  const auto current = search.find("channelIds");
  const bool hadSingleChannel = current != search.end() && current->is_array() && current->size() == 1;
  if (channelId != 0)
  {
    search["channelIds"] = json::array({channelId});
    for (const char* type : {"GR", "BS", "CS", "SKY"})
      search.erase(type);
  }
  else if (hadSingleChannel)
  {
    // Switched to "any channel": search every broadcast type.
    search.erase("channelIds");
    search.update({{"GR", true}, {"BS", true}, {"CS", true}, {"SKY", true}});
  }
  return Dump(*rule);
}

bool EpgStationClient::UpdateRuleSearch(int64_t ruleId,
                                        const std::string& keyword,
                                        int64_t channelId,
                                        bool fullText) const
{
  const std::string url = m_baseUrl + "/api/rules/" + std::to_string(ruleId);
  const auto current = Get(url);
  if (!current)
    return false;
  const auto patched = PatchRuleSearch(*current, keyword, channelId, fullText);
  if (!patched)
    return false;
  return Send("PUT", url, *patched).has_value();
}

bool EpgStationClient::SetRuleEnabled(int64_t ruleId, bool enable) const
{
  return Send("PUT", m_baseUrl + "/api/rules/" + std::to_string(ruleId) +
                         (enable ? "/enable" : "/disable"))
      .has_value();
}

bool EpgStationClient::DeleteRule(int64_t ruleId) const
{
  return Send("DELETE", m_baseUrl + "/api/rules/" + std::to_string(ruleId)).has_value();
}

std::string EpgStationClient::VideoFileUrl(int64_t videoFileId) const
{
  return m_baseUrl + "/api/videos/" + std::to_string(videoFileId);
}

std::string EpgStationClient::ThumbnailUrl(int64_t thumbnailId) const
{
  return m_baseUrl + "/api/thumbnails/" + std::to_string(thumbnailId);
}

const VideoFile* EpgStationClient::SelectVideoFile(const Recording& recording, bool preferEncoded)
{
  const auto find = [&](const char* type) -> const VideoFile*
  {
    for (const auto& file : recording.videoFiles)
      if (file.type == type)
        return &file;
    return nullptr;
  };

  const VideoFile* first = find(preferEncoded ? "encoded" : "ts");
  if (!first)
    first = find(preferEncoded ? "ts" : "encoded");
  if (!first && !recording.videoFiles.empty())
    first = &recording.videoFiles.front();
  return first;
}

std::string EpgStationClient::ChannelLogoUrl(int64_t channelId) const
{
  return m_baseUrl + "/api/channels/" + std::to_string(channelId) + "/logo";
}

std::string EpgStationClient::MirakurunStreamUrl(const std::string& mirakurunUrl, int64_t channelId)
{
  return NormalizeBaseUrl(mirakurunUrl) + "/api/services/" + std::to_string(channelId) +
         "/stream?decode=1";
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

std::optional<std::pair<std::vector<Recording>, int>> EpgStationClient::ParseRecordings(
    const std::string& body)
{
  const auto doc = ParseJson(body);
  if (!doc || !doc->is_object())
    return std::nullopt;
  const auto records = doc->find("records");
  if (records == doc->end() || !records->is_array())
    return std::nullopt;

  std::vector<Recording> recordings;
  recordings.reserve(records->size());
  for (const auto& item : *records)
  {
    if (!item.is_object())
      continue;
    Recording r;
    r.id = Value<int64_t>(item, "id", 0);
    r.channelId = Value<int64_t>(item, "channelId", 0);
    r.programId = Value<int64_t>(item, "programId", 0);
    r.startTime = static_cast<time_t>(Value<int64_t>(item, "startAt", 0) / 1000);
    r.endTime = static_cast<time_t>(Value<int64_t>(item, "endAt", 0) / 1000);
    r.name = Value<std::string>(item, "name", "");
    r.description = Value<std::string>(item, "description", "");
    r.extended = Value<std::string>(item, "extended", "");
    r.genre1 = Value<int>(item, "genre1", -1);
    r.subGenre1 = Value<int>(item, "subGenre1", -1);
    r.isRecording = Value<bool>(item, "isRecording", false);
    r.isProtected = Value<bool>(item, "isProtected", false);

    const auto thumbs = item.find("thumbnails");
    if (thumbs != item.end() && thumbs->is_array())
      for (const auto& t : *thumbs)
        if (t.is_number_integer())
          r.thumbnails.push_back(t.get<int64_t>());

    const auto files = item.find("videoFiles");
    if (files != item.end() && files->is_array())
    {
      for (const auto& f : *files)
      {
        if (!f.is_object())
          continue;
        VideoFile file;
        file.id = Value<int64_t>(f, "id", 0);
        file.name = Value<std::string>(f, "name", "");
        file.type = Value<std::string>(f, "type", "");
        file.size = Value<int64_t>(f, "size", 0);
        if (file.id != 0)
          r.videoFiles.push_back(std::move(file));
      }
    }

    if (r.id == 0)
      continue;
    recordings.push_back(std::move(r));
  }
  return std::make_pair(std::move(recordings), Value<int>(*doc, "total", 0));
}

std::optional<StorageUsage> EpgStationClient::ParseStorages(const std::string& body)
{
  const auto doc = ParseJson(body);
  if (!doc || !doc->is_object())
    return std::nullopt;
  const auto items = doc->find("items");
  if (items == doc->end() || !items->is_array())
    return std::nullopt;

  StorageUsage usage;
  for (const auto& item : *items)
  {
    usage.total += Value<uint64_t>(item, "total", 0);
    usage.used += Value<uint64_t>(item, "used", 0);
  }
  return usage;
}

std::optional<std::pair<std::vector<Reserve>, int>> EpgStationClient::ParseReserves(
    const std::string& body)
{
  const auto doc = ParseJson(body);
  if (!doc || !doc->is_object())
    return std::nullopt;
  const auto items = doc->find("reserves");
  if (items == doc->end() || !items->is_array())
    return std::nullopt;

  std::vector<Reserve> reserves;
  for (const auto& item : *items)
  {
    if (!item.is_object())
      continue;
    Reserve r;
    r.id = Value<int64_t>(item, "id", 0);
    r.ruleId = Value<int64_t>(item, "ruleId", 0);
    r.programId = Value<int64_t>(item, "programId", 0);
    r.channelId = Value<int64_t>(item, "channelId", 0);
    r.startTime = static_cast<time_t>(Value<int64_t>(item, "startAt", 0) / 1000);
    r.endTime = static_cast<time_t>(Value<int64_t>(item, "endAt", 0) / 1000);
    r.name = Value<std::string>(item, "name", "");
    r.description = Value<std::string>(item, "description", "");
    r.genre1 = Value<int>(item, "genre1", -1);
    r.subGenre1 = Value<int>(item, "subGenre1", -1);
    r.isSkip = Value<bool>(item, "isSkip", false);
    r.isConflict = Value<bool>(item, "isConflict", false);
    r.isOverlap = Value<bool>(item, "isOverlap", false);
    r.isTimeSpecified = Value<bool>(item, "isTimeSpecified", false);
    if (r.id != 0)
      reserves.push_back(std::move(r));
  }
  return std::make_pair(std::move(reserves), Value<int>(*doc, "total", 0));
}

std::optional<std::pair<std::vector<Rule>, int>> EpgStationClient::ParseRules(
    const std::string& body)
{
  const auto doc = ParseJson(body);
  if (!doc || !doc->is_object())
    return std::nullopt;
  const auto items = doc->find("rules");
  if (items == doc->end() || !items->is_array())
    return std::nullopt;

  std::vector<Rule> rules;
  for (const auto& item : *items)
  {
    if (!item.is_object())
      continue;
    Rule r;
    r.id = Value<int64_t>(item, "id", 0);
    r.reservesCount = Value<int>(item, "reservesCnt", 0);
    if (const auto search = item.find("searchOption"); search != item.end() && search->is_object())
    {
      r.keyword = Value<std::string>(*search, "keyword", "");
      r.fullText = Value<bool>(*search, "description", false) ||
                   Value<bool>(*search, "extended", false);
      if (const auto ids = search->find("channelIds"); ids != search->end() && ids->is_array())
        for (const auto& id : *ids)
          if (id.is_number_integer())
            r.channelIds.push_back(id.get<int64_t>());
    }
    if (const auto reserve = item.find("reserveOption"); reserve != item.end() && reserve->is_object())
      r.enable = Value<bool>(*reserve, "enable", true);
    if (r.id != 0)
      rules.push_back(std::move(r));
  }
  return std::make_pair(std::move(rules), Value<int>(*doc, "total", 0));
}

} // namespace epgstation2
