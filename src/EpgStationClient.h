/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 */

#pragma once

#include <cstdint>
#include <ctime>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace epgstation2
{

// A channel (service) as returned by GET /api/channels.
struct Channel
{
  int64_t id = 0; // EPGStation channel id (networkId * 100000 + serviceId)
  int serviceId = 0;
  int networkId = 0;
  int remoteControlKeyId = 0;
  int serviceType = 0; // ARIB service_type (0x01: TV, 0x02: radio, ...)
  std::string name;
  std::string channelType; // GR / BS / CS / SKY
  std::string physicalChannel;
  bool hasLogoData = false;
};

// A program as returned by GET /api/schedules/{channelId}.
struct Program
{
  int64_t id = 0; // networkId * 10^10 + serviceId * 10^5 + eventId
  int64_t channelId = 0;
  time_t startTime = 0;
  time_t endTime = 0;
  std::string name;
  std::string description;
  std::string extended;
  int genre1 = -1;
  int subGenre1 = -1;
};

// A video file attached to a recording (original TS or an encoded file).
struct VideoFile
{
  int64_t id = 0;
  std::string name;
  std::string type; // "ts" or "encoded"
  int64_t size = 0;
};

// A recording as returned by GET /api/recorded.
struct Recording
{
  int64_t id = 0;
  int64_t channelId = 0;
  int64_t programId = 0;
  time_t startTime = 0;
  time_t endTime = 0;
  std::string name;
  std::string description;
  std::string extended;
  int genre1 = -1;
  int subGenre1 = -1;
  bool isRecording = false;
  bool isProtected = false;
  std::vector<int64_t> thumbnails;
  std::vector<VideoFile> videoFiles;
};

// Disk usage summed over all storages from GET /api/storages (bytes).
struct StorageUsage
{
  uint64_t total = 0;
  uint64_t used = 0;
};

// A reservation as returned by GET /api/reserves.
struct Reserve
{
  int64_t id = 0;
  int64_t ruleId = 0; // 0 for manual reservations
  int64_t programId = 0;
  int64_t channelId = 0;
  time_t startTime = 0;
  time_t endTime = 0;
  std::string name;
  std::string description;
  int genre1 = -1;
  int subGenre1 = -1;
  bool isSkip = false;
  bool isConflict = false;
  bool isOverlap = false;
  bool isTimeSpecified = false;
};

// A rule (keyword based automatic reservation) as returned by GET /api/rules.
struct Rule
{
  int64_t id = 0;
  std::string keyword;
  bool enable = true;
  bool fullText = false; // also searches description / extended
  std::vector<int64_t> channelIds;
  int reservesCount = 0;
};

// Thin client for the EPGStation v2 REST API.
// HTTP access is injected so that the parsing logic can be tested without Kodi.
class EpgStationClient
{
public:
  // Performs an HTTP request ("GET" / "POST" / "PUT" / "DELETE") with an optional JSON
  // body and returns the response body, or std::nullopt on failure.
  using HttpRequest = std::function<std::optional<std::string>(
      const std::string& method, const std::string& url, const std::string& jsonBody)>;

  EpgStationClient(const std::string& serverUrl, HttpRequest httpRequest);

  const std::string& BaseUrl() const { return m_baseUrl; }

  std::optional<std::string> GetVersion() const;
  std::optional<std::vector<Channel>> GetChannels() const;
  std::optional<std::vector<Program>> GetPrograms(int64_t channelId,
                                                  time_t start,
                                                  time_t end) const;

  // Finished and in-progress recordings.
  std::optional<std::vector<Recording>> GetRecordings() const;
  // Recordings that are being written right now.
  std::optional<std::vector<Recording>> GetInProgressRecordings() const;
  // A short string that changes whenever the recording list changes.
  std::optional<std::string> GetRecordingsSignature() const;
  bool DeleteRecording(int64_t recordedId) const;
  std::optional<StorageUsage> GetStorageUsage() const;

  // Reservations and rules
  std::optional<std::vector<Reserve>> GetReserves() const;
  std::optional<std::vector<Rule>> GetRules() const;
  std::optional<int64_t> AddReserve(int64_t programId) const;
  std::optional<int64_t> AddTimeReserve(const std::string& name,
                                        int64_t channelId,
                                        time_t start,
                                        time_t end) const;
  // Removes a manual reservation, or skips a reservation made by a rule.
  bool DeleteReserve(int64_t reserveId) const;
  // Cancels the skip of a reservation made by a rule.
  bool UnskipReserve(int64_t reserveId) const;
  std::optional<int64_t> AddRule(const std::string& keyword,
                                 int64_t channelId, // 0: any channel
                                 bool fullText,
                                 bool enable) const;
  // Changes keyword / channel / full text search of a rule and keeps every other
  // option that was set in EPGStation.
  bool UpdateRuleSearch(int64_t ruleId,
                        const std::string& keyword,
                        int64_t channelId,
                        bool fullText) const;
  bool SetRuleEnabled(int64_t ruleId, bool enable) const;
  bool DeleteRule(int64_t ruleId) const;

  std::string ChannelLogoUrl(int64_t channelId) const;
  std::string LiveStreamUrl(int64_t channelId, int mode) const;
  // Direct Mirakurun service stream. EPGStation channel ids are Mirakurun service ids.
  static std::string MirakurunStreamUrl(const std::string& mirakurunUrl, int64_t channelId);
  std::string VideoFileUrl(int64_t videoFileId) const;
  std::string ThumbnailUrl(int64_t thumbnailId) const;

  // Picks the video file to play: the original TS unless an encoded file is preferred
  // (or the TS is gone). Returns nullptr when the recording has no playable file.
  static const VideoFile* SelectVideoFile(const Recording& recording, bool preferEncoded);

  // Normalizes a user supplied URL such as "http://host:8888/#/" to "http://host:8888".
  static std::string NormalizeBaseUrl(const std::string& url);

  // Parsing helpers (public for testing).
  static std::optional<std::string> ParseVersion(const std::string& body);
  static std::optional<std::vector<Channel>> ParseChannels(const std::string& body);
  static std::optional<std::vector<Program>> ParsePrograms(const std::string& body);
  // Returns the recordings of one page and the total count.
  static std::optional<std::pair<std::vector<Recording>, int>> ParseRecordings(
      const std::string& body);
  static std::optional<StorageUsage> ParseStorages(const std::string& body);
  static std::optional<std::pair<std::vector<Reserve>, int>> ParseReserves(const std::string& body);
  static std::optional<std::pair<std::vector<Rule>, int>> ParseRules(const std::string& body);
  // JSON bodies (public for testing).
  static std::string BuildRuleBody(const std::string& keyword,
                                   int64_t channelId,
                                   bool fullText,
                                   bool enable);
  static std::optional<std::string> PatchRuleSearch(const std::string& ruleJson,
                                                    const std::string& keyword,
                                                    int64_t channelId,
                                                    bool fullText);

private:
  std::string m_baseUrl;
  std::optional<std::string> Get(const std::string& url) const;
  std::optional<std::string> Send(const std::string& method,
                                  const std::string& url,
                                  const std::string& body = "") const;
  std::optional<std::vector<Recording>> FetchRecordings(const std::string& path) const;

  HttpRequest m_httpRequest;
};

} // namespace epgstation2
