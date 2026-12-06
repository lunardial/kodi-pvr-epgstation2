# EPGStation v2 PVR Client for Kodi

[English README](README.md)

個人が趣味で開発・メンテナンスしている、[EPGStation](https://github.com/l3tnun/EPGStation) v2 向けの Kodi PVR アドオンです。
EPGStation 本体とは別のプロジェクトのため、このアドオンについてのご質問や不具合報告は、このリポジトリの Issue にお寄せください。

> **ステータス:** 開発初期段階です。まだ日常的な利用には向いていません。

## 機能

- [x] チャンネル一覧（地上波・BS・CS ごとのグループ分け、局ロゴ）
- [x] 番組表（ジャンルつき）
- [x] ライブ視聴（EPGStation の M2TS ストリーム。Mirakurun 直接受信による高速切り替えも可）
- [x] 録画（一覧・再生・削除）、ディスク使用量の表示
- [x] 録画中の番組の追いかけ再生
- [x] 録画予約（番組表からの単発予約・時刻指定予約・キーワードによるルール予約）

## 設定

| 設定項目 | 内容 |
|---|---|
| EPGStation の URL | 例: `http://192.168.1.10:8888`（ブラウザに表示される `/#/` は付けたままでも大丈夫です） |
| エンコード済みファイルを優先する | TS とエンコード済みファイルの両方がある場合に、エンコード済みのほうを再生します |
| サブチャンネルを隠す | 地上波のサブチャンネルとワンセグを非表示にします（初期値: オン） |
| ライブ配信モード | EPGStation の `config.yml` にある M2TS ライブ配信設定の番号（0 = 1 番目） |
| Mirakurun の URL | 任意。EPGStation の裏で Mirakurun を使っている場合に URL（例: `http://192.168.1.10:40772`）を入れると、ライブ視聴を Mirakurun から直接受け取り、チャンネル切り替えが大幅に速くなります。空欄なら EPGStation だけを使います |

## 動作環境

| コンポーネント | バージョン |
|---|---|
| EPGStation | v2.x |
| Kodi | 22 "Piers" |

対応プラットフォーム: Windows（x64）、Android（arm64。Google TV 端末など）

## インストール

正式リリース後に手順を追記します。開発版は、GitHub Actions の「Build」ワークフローから Windows 用の zip をダウンロードし、Kodi の「アドオン → zip ファイルからインストール」で入れられます。

## ビルド

開発者向けのビルド手順は [README.md](README.md)（英語）を参照してください。

## 謝辞

本アドオンは、Harekaze 氏の [pvr.epgstation](https://github.com/Harekaze/pvr.epgstation) から多くの知見をいただいています。素晴らしい先行実装に感謝します。

## ライセンス

[GPL-3.0](LICENSE)
