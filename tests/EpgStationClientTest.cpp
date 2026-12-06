/*
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 *
 *  Standalone tests for the EPGStation API client (no Kodi required).
 *  Build: see tests/run.sh
 */

#include "../src/EpgStationClient.h"
#include "../src/Genre.h"
#include "../src/TitleUtil.h"
#include "../src/TsPcr.h"

#include <cstdlib>
#include <iostream>
#include <map>
#include <optional>
#include <vector>

using namespace epgstation2;

namespace
{
int g_failures = 0;

#define EXPECT(cond) \
  do \
  { \
    if (!(cond)) \
    { \
      std::cerr << __FILE__ << ":" << __LINE__ << ": EXPECT failed: " #cond "\n"; \
      ++g_failures; \
    } \
  } while (0)

void TestNormalizeBaseUrl()
{
  EXPECT(EpgStationClient::NormalizeBaseUrl("http://192.168.50.50:8888/#/") ==
         "http://192.168.50.50:8888");
  EXPECT(EpgStationClient::NormalizeBaseUrl(" http://host:8888/ ") == "http://host:8888");
  EXPECT(EpgStationClient::NormalizeBaseUrl("host:8888") == "http://host:8888");
  EXPECT(EpgStationClient::MirakurunStreamUrl("http://192.168.50.50:40772/", 3219335848) ==
         "http://192.168.50.50:40772/api/services/3219335848/stream?decode=1");
  EXPECT(EpgStationClient::NormalizeBaseUrl("https://host/epg/") == "https://host/epg");
}

void TestParseVersion()
{
  EXPECT(EpgStationClient::ParseVersion(R"({"version":"2.10.0"})") == std::string("2.10.0"));
  EXPECT(!EpgStationClient::ParseVersion("not json"));
  EXPECT(!EpgStationClient::ParseVersion("{}"));
}

void TestParseChannels()
{
  const auto channels = EpgStationClient::ParseChannels(R"([
    {"id":3273601024,"serviceId":1024,"networkId":32736,"name":"ＮＨＫ総合１・東京",
     "halfWidthName":"NHK総合1・東京","remoteControlKeyId":1,"hasLogoData":true,
     "channelType":"GR","channel":"27","type":1},
    {"id":400101,"serviceId":101,"networkId":4,"name":"ＮＨＫ　ＢＳ",
     "halfWidthName":"NHK BS","remoteControlKeyId":1,"hasLogoData":false,
     "channelType":"BS","channel":"BS15_0","type":1},
    {"name":"broken"}
  ])");
  EXPECT(channels.has_value());
  EXPECT(channels->size() == 2);
  EXPECT((*channels)[0].id == 3273601024LL);
  EXPECT((*channels)[0].channelType == "GR");
  EXPECT((*channels)[0].hasLogoData);
  EXPECT((*channels)[1].serviceId == 101);
  EXPECT(!EpgStationClient::ParseChannels(R"({"not":"array"})"));
}

void TestParsePrograms()
{
  const auto programs = EpgStationClient::ParsePrograms(R"([
    {"channel":{"id":3273601024,"serviceId":1024,"networkId":32736,"name":"NHK",
                "hasLogoData":true,"channelType":"GR"},
     "programs":[
       {"id":327360102412345,"channelId":3273601024,"startAt":1765000000000,
        "endAt":1765003600000,"isFree":true,"name":"ニュース",
        "description":"desc","extended":"ext","genre1":0,"subGenre1":1},
       {"id":327360102412346,"channelId":3273601024,"startAt":1765003600000,
        "endAt":1765003600000,"isFree":true,"name":"zero length"}
     ]}
  ])");
  EXPECT(programs.has_value());
  EXPECT(programs->size() == 1);
  const auto& p = (*programs)[0];
  EXPECT(p.id % 100000 == 12345);
  EXPECT(p.startTime == 1765000000);
  EXPECT(p.endTime == 1765003600);
  EXPECT(p.genre1 == 0 && p.subGenre1 == 1);
}

void TestGetProgramsRequest()
{
  std::string requested;
  EpgStationClient client("http://host:8888/#/",
                          [&](const std::string&, const std::string& url, const std::string&) -> std::optional<std::string>
                          {
                            requested = url;
                            return std::string("[]");
                          });
  const time_t now = std::time(nullptr);
  const auto programs = client.GetPrograms(3273601024LL, now, now + 2 * 86400);
  EXPECT(programs.has_value());
  EXPECT(requested.rfind("http://host:8888/api/schedules/3273601024?startAt=", 0) == 0);
  EXPECT(requested.find("&days=2&isHalfWidth=true") != std::string::npos);
  EXPECT(client.LiveStreamUrl(3273601024LL, 1) ==
         "http://host:8888/api/streams/live/3273601024/m2ts?mode=1");
}

void TestParseRecordings()
{
  const auto page = EpgStationClient::ParseRecordings(R"({
    "records":[
      {"id":42,"channelId":3273601024,"programId":327360102412345,
       "startAt":1765000000000,"endAt":1765003600000,"name":"番組A",
       "description":"d","extended":"e","genre1":7,"subGenre1":0,
       "isRecording":false,"isEncoding":false,"isProtected":true,
       "thumbnails":[7,8],
       "videoFiles":[{"id":100,"name":"TS","type":"ts","size":123456},
                     {"id":101,"name":"H.264","type":"encoded","size":4567}]},
      {"id":43,"startAt":1765003600000,"endAt":1765007200000,"name":"録画中",
       "isRecording":true,"isEncoding":false,"isProtected":false,"videoFiles":[]}
    ],
    "total":250})");
  EXPECT(page.has_value());
  EXPECT(page->second == 250);
  EXPECT(page->first.size() == 2);
  const auto& a = page->first[0];
  EXPECT(a.id == 42 && a.isProtected && a.thumbnails.size() == 2);
  EXPECT(a.videoFiles.size() == 2);
  EXPECT(EpgStationClient::SelectVideoFile(a, false)->id == 100);
  EXPECT(EpgStationClient::SelectVideoFile(a, true)->id == 101);
  EXPECT(page->first[1].isRecording);
  EXPECT(EpgStationClient::SelectVideoFile(page->first[1], false) == nullptr);
}

void TestRecordingsPaging()
{
  std::vector<std::string> urls;
  EpgStationClient client("http://host:8888",
                          [&](const std::string& method, const std::string& url, const std::string&)
                              -> std::optional<std::string>
                          {
                            urls.push_back(method + " " + url);
                            if (method == "DELETE")
                              return std::string(R"({"code":200})");
                            if (url.find("/api/recording?") != std::string::npos)
                              return std::string(
                                  R"({"records":[{"id":999,"startAt":0,"endAt":1000,"name":"rec",)"
                                  R"("isRecording":true,"isEncoding":false,"isProtected":false}],"total":1})");
                            // Two pages: 100 items, then 1 item (total 101).
                            const bool first = url.find("offset=0&") != std::string::npos;
                            std::string records;
                            const int count = first ? 100 : 1;
                            for (int i = 0; i < count; ++i)
                              records += std::string(i ? "," : "") + R"({"id":)" +
                                         std::to_string((first ? 1 : 101) + i) +
                                         R"(,"startAt":0,"endAt":1000,"name":"n",)"
                                         R"("isRecording":false,"isEncoding":false,"isProtected":false})";
                            return R"({"records":[)" + records + R"(],"total":101})";
                          });
  const auto recordings = client.GetRecordings();
  EXPECT(recordings.has_value());
  EXPECT(recordings->size() == 102);
  EXPECT(recordings->back().id == 999 && recordings->back().isRecording);
  EXPECT(urls.size() == 3);
  EXPECT(urls[1].find("/api/recorded?isHalfWidth=true&offset=100&limit=100") != std::string::npos);
  EXPECT(urls[2].find("/api/recording?isHalfWidth=true&offset=0&limit=100") != std::string::npos);

  const auto signature = client.GetRecordingsSignature();
  EXPECT(signature.has_value());
  EXPECT(*signature == "101:1:999,");

  EXPECT(client.DeleteRecording(42));
  EXPECT(urls.back() == "DELETE http://host:8888/api/recorded/42");
  EXPECT(client.VideoFileUrl(100) == "http://host:8888/api/videos/100");
  EXPECT(client.ThumbnailUrl(7) == "http://host:8888/api/thumbnails/7");
}

void TestParseStorages()
{
  const auto usage = EpgStationClient::ParseStorages(
      R"({"items":[{"name":"a","available":10,"used":30,"total":40},
                    {"name":"b","available":5,"used":15,"total":20}]})");
  EXPECT(usage.has_value());
  EXPECT(usage->total == 60 && usage->used == 45);
}

std::vector<uint8_t> MakePacket(int pid, std::optional<uint64_t> pcr)
{
  std::vector<uint8_t> p(ts::kPacketSize, 0xFF);
  p[0] = ts::kSyncByte;
  p[1] = static_cast<uint8_t>((pid >> 8) & 0x1F);
  p[2] = static_cast<uint8_t>(pid & 0xFF);
  if (!pcr)
  {
    p[3] = 0x10; // payload only
    return p;
  }
  p[3] = 0x30; // adaptation field + payload
  p[4] = 7;
  p[5] = 0x10; // PCR flag
  const uint64_t base = *pcr / 300;
  const uint64_t ext = *pcr % 300;
  p[6] = static_cast<uint8_t>(base >> 25);
  p[7] = static_cast<uint8_t>(base >> 17);
  p[8] = static_cast<uint8_t>(base >> 9);
  p[9] = static_cast<uint8_t>(base >> 1);
  p[10] = static_cast<uint8_t>(((base & 1) << 7) | 0x7E | ((ext >> 8) & 1));
  p[11] = static_cast<uint8_t>(ext & 0xFF);
  return p;
}

void TestPcr()
{
  std::vector<uint8_t> data = {0x00, 0x12}; // garbage before the first sync byte
  const auto append = [&](const std::vector<uint8_t>& p) { data.insert(data.end(), p.begin(), p.end()); };
  append(MakePacket(0x100, std::nullopt));
  append(MakePacket(0x1FF, uint64_t{27000000} * 10)); // PCR 10 s
  append(MakePacket(0x100, std::nullopt));
  append(MakePacket(0x1FF, uint64_t{27000000} * 70 + 123)); // PCR 70 s
  append(MakePacket(0x200, uint64_t{27000000} * 999)); // other PID
  append(MakePacket(0x100, std::nullopt));

  const auto first = ts::FindPcr(data.data(), data.size(), -1, false);
  EXPECT(first.has_value() && first->pid == 0x1FF && first->value == uint64_t{27000000} * 10);
  const auto last = ts::FindPcr(data.data(), data.size(), 0x1FF, true);
  EXPECT(last.has_value() && last->value == uint64_t{27000000} * 70 + 123);
  const double seconds = ts::Seconds(first->value, last->value);
  EXPECT(seconds > 59.99 && seconds < 60.01);
  // Wrap-around: 5 s before the wrap to 5 s after it.
  EXPECT(ts::Seconds(ts::kPcrWrap - uint64_t{27000000} * 5, uint64_t{27000000} * 5) > 9.99);
}

void TestReservesAndRules()
{
  const auto reserves = EpgStationClient::ParseReserves(R"({"reserves":[
    {"id":10,"isSkip":false,"isConflict":true,"isOverlap":false,"allowEndLack":false,
     "isTimeSpecified":false,"isDeleteOriginalAfterEncode":false,"programId":327360102412345,
     "channelId":3273601024,"startAt":1765000000000,"endAt":1765003600000,"name":"A"},
    {"id":11,"ruleId":3,"isSkip":true,"isConflict":false,"isOverlap":false,"allowEndLack":false,
     "isTimeSpecified":false,"isDeleteOriginalAfterEncode":false,
     "channelId":400101,"startAt":1765000000000,"endAt":1765003600000,"name":"B"}
  ],"total":2})");
  EXPECT(reserves.has_value() && reserves->first.size() == 2);
  EXPECT(reserves->first[0].isConflict && reserves->first[0].ruleId == 0);
  EXPECT(reserves->first[1].ruleId == 3 && reserves->first[1].isSkip);

  const auto rules = EpgStationClient::ParseRules(R"({"rules":[
    {"id":3,"reservesCnt":4,"isTimeSpecification":false,
     "searchOption":{"keyword":"ニュース","name":true,"description":true,"channelIds":[400101]},
     "reserveOption":{"enable":false,"allowEndLack":false,"avoidDuplicate":false}}
  ],"total":1})");
  EXPECT(rules.has_value() && rules->first.size() == 1);
  const auto& rule = rules->first[0];
  EXPECT(rule.keyword == "ニュース" && !rule.enable && rule.fullText && rule.reservesCount == 4);
  EXPECT(rule.channelIds.size() == 1 && rule.channelIds[0] == 400101);

  const std::string body = EpgStationClient::BuildRuleBody("アニメ", 0, false, true);
  EXPECT(body.find(R"("keyword":"アニメ")") != std::string::npos);
  EXPECT(body.find(R"("GR":true)") != std::string::npos);
  EXPECT(body.find("channelIds") == std::string::npos);

  // Patching keeps unrelated options (genres, save options) and drops id / reservesCnt.
  const auto patched = EpgStationClient::PatchRuleSearch(
      R"({"id":3,"reservesCnt":4,"isTimeSpecification":false,
          "searchOption":{"keyword":"old","GR":true,"BS":true,"genres":[{"genre":7}]},
          "reserveOption":{"enable":true,"allowEndLack":false,"avoidDuplicate":false},
          "saveOption":{"directory":"anime"}})",
      "new", 400101, true);
  EXPECT(patched.has_value());
  EXPECT(patched->find(R"("id")") == std::string::npos);
  EXPECT(patched->find("reservesCnt") == std::string::npos);
  EXPECT(patched->find(R"("keyword":"new")") != std::string::npos);
  EXPECT(patched->find(R"("channelIds":[400101])") != std::string::npos);
  EXPECT(patched->find(R"("GR")") == std::string::npos);
  EXPECT(patched->find(R"("genres")") != std::string::npos);
  EXPECT(patched->find(R"("directory":"anime")") != std::string::npos);
}

void TestCleanSeriesTitle()
{
  EXPECT(CleanSeriesTitle("アニメ　ぼくらの日常 #12「再会」[字]") == "アニメ　ぼくらの日常");
  EXPECT(CleanSeriesTitle("[初]連続ドラマW 恩田陸 ユージニア #3[字]") == "連続ドラマW 恩田陸 ユージニア");
  EXPECT(CleanSeriesTitle("名探偵プリキュア! #44 ショー・マスト・ゴー・オン![デ][字]") == "名探偵プリキュア!");
  EXPECT(CleanSeriesTitle("大河ドラマ　豊臣兄弟!　第48回「天下統一」") == "大河ドラマ　豊臣兄弟!");
  EXPECT(CleanSeriesTitle("シネマ「碁盤斬り」<レターボックスサイズ>[字]") == "シネマ「碁盤斬り」");
  EXPECT(CleanSeriesTitle("ニュース") == "ニュース");
  EXPECT(CleanSeriesTitle("[字]") == "[字]"); // never returns an empty keyword
  EXPECT(CleanSeriesTitle("ドラマ（３）") == "ドラマ");
  EXPECT(CleanSeriesTitle("番組 ＃１２") == "番組");
  // Regression: titles that crashed Kodi (a byte-level character class cut a
  // UTF-8 character in half and the JSON body could not be built).
  const char* titles[] = {
      "みんなのKEIBA チャンピオンズカップダート頂上決戦▼新王者誕生か?レッド吉田",
      "関東大学ラグビー対抗戦「早稲田」対「明治」[多][字]",
      "ダーウィンが来た!「墓地に巨大迷宮!?ウィーンのハムスター」[解][字][再]",
      "日曜もペコリーノ▼（秘）グルメ"};
  for (const char* t : titles)
  {
    const auto cleaned = CleanSeriesTitle(t);
    EXPECT(IsValidUtf8(cleaned));
    EXPECT(EpgStationClient::BuildRuleBody(cleaned, 0, false, true).size() > 0);
  }
  EXPECT(CleanSeriesTitle("みんなのKEIBA チャンピオンズカップダート頂上決戦▼新王者誕生か?レッド吉田") ==
         "みんなのKEIBA チャンピオンズカップダート頂上決戦▼新王者誕生か?レッド吉田");
}

void TestGenre()
{
  const auto news = GenreFromContentNibble(0x00, 0x01);
  EXPECT(news.type == EPG_EVENT_CONTENTMASK_NEWSCURRENTAFFAIRS && news.subType == 0x01);
  const auto anime = GenreFromContentNibble(0x07, 0x00);
  EXPECT(anime.type == EPG_EVENT_CONTENTMASK_CHILDRENYOUTH);
  EXPECT(GenreFromContentNibble(0x0f, 0x0f).type == EPG_EVENT_CONTENTMASK_UNDEFINED);
}
} // namespace

int main()
{
  TestNormalizeBaseUrl();
  TestParseVersion();
  TestParseChannels();
  TestParsePrograms();
  TestGetProgramsRequest();
  TestParseRecordings();
  TestRecordingsPaging();
  TestParseStorages();
  TestPcr();
  TestReservesAndRules();
  TestCleanSeriesTitle();
  TestGenre();

  if (g_failures == 0)
    std::cout << "All tests passed\n";
  return g_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
