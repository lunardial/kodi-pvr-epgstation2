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

#include <cstdlib>
#include <iostream>
#include <map>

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
                          [&](const std::string& url) -> std::optional<std::string>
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
  TestGenre();

  if (g_failures == 0)
    std::cout << "All tests passed\n";
  return g_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
