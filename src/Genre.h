/*
 *  Copyright (C) 2015-2020 Yuki MIZUNO (https://github.com/Harekaze/pvr.epgstation)
 *  Copyright (C) 2026 lunardial
 *
 *  SPDX-License-Identifier: GPL-3.0-only
 *  See LICENSE for more information.
 *
 *  The genre mapping table below is ported from Harekaze/pvr.epgstation
 *  (include/epgstation/genre.h) with small adjustments.
 */

#pragma once

#include <kodi/c-api/addon-instance/pvr/pvr_epg.h>

namespace epgstation2
{

struct GenreCode
{
  int type;
  int subType;
};

// Maps an ARIB STD-B10 content nibble (level1 / level2) to a Kodi (DVB) genre.
inline GenreCode GenreFromContentNibble(int level1, int level2)
{
  switch (level1)
  {
    case 0x00: // ニュース／報道
      switch (level2)
      {
        case 0x01: // 天気
          return {EPG_EVENT_CONTENTMASK_NEWSCURRENTAFFAIRS, 0x01};
        case 0x02: // 特集・ドキュメント
        case 0x03: // 政治・国会
          return {EPG_EVENT_CONTENTMASK_NEWSCURRENTAFFAIRS, 0x03};
        case 0x04: // 経済・市況
        case 0x05: // 海外・国際
        case 0x06: // 解説
          return {EPG_EVENT_CONTENTMASK_NEWSCURRENTAFFAIRS, 0x02};
        case 0x07: // 討論・会談
          return {EPG_EVENT_CONTENTMASK_NEWSCURRENTAFFAIRS, 0x04};
        default: // 定時・総合、報道特番、ローカル・地域、交通
          return {EPG_EVENT_CONTENTMASK_NEWSCURRENTAFFAIRS, 0x00};
      }

    case 0x01: // スポーツ
      switch (level2)
      {
        case 0x00: // スポーツニュース
          return {EPG_EVENT_CONTENTMASK_SPORTS, 0x02};
        case 0x01: // 野球
          return {EPG_EVENT_CONTENTMASK_SPORTS, 0x05};
        case 0x02: // サッカー
          return {EPG_EVENT_CONTENTMASK_SPORTS, 0x03};
        case 0x05: // 相撲・格闘技
          return {EPG_EVENT_CONTENTMASK_SPORTS, 0x0b};
        case 0x06: // オリンピック・国際大会
          return {EPG_EVENT_CONTENTMASK_SPORTS, 0x01};
        case 0x07: // マラソン・陸上・水泳
          return {EPG_EVENT_CONTENTMASK_SPORTS, 0x06};
        case 0x08: // モータースポーツ
          return {EPG_EVENT_CONTENTMASK_SPORTS, 0x07};
        case 0x09: // マリン・ウィンタースポーツ
          return {EPG_EVENT_CONTENTMASK_SPORTS, 0x08};
        case 0x0a: // 競馬・公営競技
          return {EPG_EVENT_CONTENTMASK_SPORTS, 0x0a};
        default: // ゴルフ、その他の球技 など
          return {EPG_EVENT_CONTENTMASK_SPORTS, 0x00};
      }

    case 0x02: // 情報／ワイドショー
      switch (level2)
      {
        case 0x00: // 芸能・ワイドショー
          return {EPG_EVENT_CONTENTMASK_ARTSCULTURE, 0x04};
        case 0x01: // ファッション
          return {EPG_EVENT_CONTENTMASK_ARTSCULTURE, 0x0b};
        case 0x03: // 健康・医療
          return {EPG_EVENT_CONTENTMASK_LEISUREHOBBIES, 0x04};
        case 0x04: // ショッピング・通販
          return {EPG_EVENT_CONTENTMASK_LEISUREHOBBIES, 0x06};
        case 0x05: // グルメ・料理
          return {EPG_EVENT_CONTENTMASK_LEISUREHOBBIES, 0x05};
        case 0x06: // イベント
        case 0x07: // 番組紹介・お知らせ
          return {EPG_EVENT_CONTENTMASK_ARTSCULTURE, 0x08};
        default: // 暮らし・住まい など
          return {EPG_EVENT_CONTENTMASK_ARTSCULTURE, 0x00};
      }

    case 0x03: // ドラマ
      if (level2 == 0x02) // 時代劇
        return {EPG_EVENT_CONTENTMASK_MOVIEDRAMA, 0x07};
      return {EPG_EVENT_CONTENTMASK_MOVIEDRAMA, 0x00};

    case 0x04: // 音楽
      switch (level2)
      {
        case 0x00: // 国内ロック・ポップス
        case 0x01: // 海外ロック・ポップス
          return {EPG_EVENT_CONTENTMASK_MUSICBALLETDANCE, 0x01};
        case 0x02: // クラシック・オペラ
          return {EPG_EVENT_CONTENTMASK_MUSICBALLETDANCE, 0x02};
        case 0x03: // ジャズ・フュージョン
          return {EPG_EVENT_CONTENTMASK_MUSICBALLETDANCE, 0x04};
        case 0x04: // 歌謡曲・演歌
        case 0x08: // 民謡・邦楽
        case 0x09: // 童謡・キッズ
        case 0x0a: // 民族音楽・ワールドミュージック
          return {EPG_EVENT_CONTENTMASK_MUSICBALLETDANCE, 0x03};
        case 0x05: // ライブ・コンサート
          return {EPG_EVENT_CONTENTMASK_MUSICBALLETDANCE, 0x05};
        default: // ランキング・リクエスト、カラオケ・のど自慢 など
          return {EPG_EVENT_CONTENTMASK_MUSICBALLETDANCE, 0x00};
      }

    case 0x05: // バラエティ
      switch (level2)
      {
        case 0x00: // クイズ
        case 0x01: // ゲーム
          return {EPG_EVENT_CONTENTMASK_SHOW, 0x01};
        case 0x02: // トークバラエティ
          return {EPG_EVENT_CONTENTMASK_SHOW, 0x03};
        case 0x03: // お笑い・コメディ
          return {EPG_EVENT_CONTENTMASK_SHOW, 0x02};
        default: // 音楽・旅・料理バラエティ など
          return {EPG_EVENT_CONTENTMASK_SHOW, 0x00};
      }

    case 0x06: // 映画
      return {EPG_EVENT_CONTENTMASK_MOVIEDRAMA, 0x00};

    case 0x07: // アニメ／特撮
      return {EPG_EVENT_CONTENTMASK_CHILDRENYOUTH, 0x05};

    case 0x08: // ドキュメンタリー／教養
      switch (level2)
      {
        case 0x00: // 社会・時事
          return {EPG_EVENT_CONTENTMASK_EDUCATIONALSCIENCE, 0x05};
        case 0x01: // 歴史・紀行
          return {EPG_EVENT_CONTENTMASK_EDUCATIONALSCIENCE, 0x04};
        case 0x02: // 自然・動物・環境
          return {EPG_EVENT_CONTENTMASK_EDUCATIONALSCIENCE, 0x01};
        case 0x03: // 宇宙・科学・医学
          return {EPG_EVENT_CONTENTMASK_EDUCATIONALSCIENCE, 0x03};
        default:
          return {EPG_EVENT_CONTENTMASK_EDUCATIONALSCIENCE, 0x00};
      }

    case 0x09: // 劇場／公演
      switch (level2)
      {
        case 0x01: // ミュージカル
          return {EPG_EVENT_CONTENTMASK_MUSICBALLETDANCE, 0x05};
        case 0x02: // ダンス・バレエ
          return {EPG_EVENT_CONTENTMASK_MUSICBALLETDANCE, 0x06};
        default: // 現代劇・新劇、落語・演芸、歌舞伎・古典
          // Adjusted from the original table: mapped to "performing arts".
          return {EPG_EVENT_CONTENTMASK_ARTSCULTURE, 0x01};
      }

    case 0x0a: // 趣味／教育
      switch (level2)
      {
        case 0x00: // 旅・釣り・アウトドア
          return {EPG_EVENT_CONTENTMASK_LEISUREHOBBIES, 0x01};
        case 0x01: // 園芸・ペット・手芸
          return {EPG_EVENT_CONTENTMASK_LEISUREHOBBIES, 0x07};
        case 0x05: // 車・オートバイ
          return {EPG_EVENT_CONTENTMASK_LEISUREHOBBIES, 0x03};
        case 0x06: // コンピュータ・TVゲーム
          return {EPG_EVENT_CONTENTMASK_EDUCATIONALSCIENCE, 0x02};
        case 0x07: // 会話・語学
          return {EPG_EVENT_CONTENTMASK_EDUCATIONALSCIENCE, 0x07};
        case 0x08: // 幼児・小学生
        case 0x09: // 中学生・高校生
        case 0x0a: // 大学生・受験
        case 0x0c: // 教育問題
          return {EPG_EVENT_CONTENTMASK_EDUCATIONALSCIENCE, 0x00};
        case 0x0b: // 生涯教育・資格
          return {EPG_EVENT_CONTENTMASK_EDUCATIONALSCIENCE, 0x06};
        default: // 音楽・美術・工芸、囲碁・将棋、麻雀・パチンコ など
          return {EPG_EVENT_CONTENTMASK_LEISUREHOBBIES, 0x00};
      }

    case 0x0b: // 福祉
      return {EPG_EVENT_CONTENTMASK_EDUCATIONALSCIENCE, 0x00};

    default: // 拡張、その他、未設定
      return {EPG_EVENT_CONTENTMASK_UNDEFINED, 0x00};
  }
}

} // namespace epgstation2
