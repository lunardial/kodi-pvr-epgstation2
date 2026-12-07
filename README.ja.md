# EPGStation v2 PVR Client for Kodi

[English README](README.md)

個人が趣味で開発・メンテナンスしている、[EPGStation](https://github.com/l3tnun/EPGStation) v2 向けの Kodi PVR アドオンです。
EPGStation 本体とは別のプロジェクトのため、このアドオンについてのご質問や不具合報告は、このリポジトリの Issue にお寄せください。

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

## ライブ視聴の仕組み

ライブ視聴には 2 つの受け取り方があります。

- **EPGStation 経由（初期設定）**: EPGStation の M2TS ライブ配信を Kodi で再生します。EPGStation だけで動きますが、チャンネル切り替えに時間がかかります。
- **Mirakurun から直接（「Mirakurun の URL」を設定した場合）**: アドオンが Mirakurun から放送データを受け取り、映像と音声だけを取り出して Kodi に渡します（字幕やデータ放送は渡しません）。最初のキーフレームから、映像と音声の開始時刻をそろえて渡すので、地上波・BS・CS とも 2 秒前後でチャンネルが切り替わります。

設定の「映像と音声をアドオンで分ける」をオフにすると、以前の方式（アドオン内の中継サーバーが放送データをそのまま Kodi に渡す方式）に戻ります。うまく再生できないときの切り分けに使ってください。中継サーバーは `127.0.0.1` だけで待ち受け、外部には公開されません。

## 動作環境

| コンポーネント | バージョン |
|---|---|
| EPGStation | v2.x |
| Kodi | 22 "Piers" |

Mirakurun（任意。ライブ視聴を Mirakurun から直接受ける場合）:

| バックエンド | 動作確認 |
|---|---|
| Mirakurun 4.3.0 | 確認済み |
| Mirakurun 3.x〜4.2.x | 未確認（動く見込み） |
| mirakc | 未確認（動く見込み） |

アドオンが Mirakurun に問い合わせるのは `/api/services/{id}/stream` だけなので、この API を持つバージョンなら動くはずです。

対応プラットフォーム:

| プラットフォーム | ファイル名 | 動作確認 |
|---|---|---|
| Windows（x64） | `pvr.epgstation2-<バージョン>-windows-x64.zip` | 確認済み |
| Android（64bit ARM） | `pvr.epgstation2-<バージョン>-android-aarch64.zip` | 未確認 |
| Android（32bit ARM） | `pvr.epgstation2-<バージョン>-android-armv7.zip` | 未確認 |

Android 版はビルドのみで、実機での動作はまだ確認していません。Google TV 端末などでは、端末が 64bit でも 32bit 版の Kodi が入っていることがあります。Kodi の「システム情報」で表示される CPU の種類（aarch64 / armv7）に合わせて選んでください。動いた・動かなかったという報告は Issue で歓迎します。

## インストール

### リポジトリから入れる（おすすめ・自動更新あり）

最初に一度だけ「lunardial Add-on Repository」を入れておくと、以後の更新は Kodi が自動で行います。Windows・Android とも、お使いの環境に合ったものが自動で選ばれます。

1. Kodi で「設定 → システム → アドオン」を開き、「提供元不明のアドオン」をオンにします。
2. 「設定 → ファイルマネージャー → ソースを追加」で、URL に `https://lunardial.github.io/kodi-pvr-epgstation2/` を入れ、名前（例: `lunardial`）を付けて保存します。
3. 「アドオン → zip ファイルからインストール」で、いま追加したソースを開き、`repository.lunardial.zip` を選びます。
4. 「アドオン → リポジトリからインストール → lunardial Add-on Repository → PVR クライアント → EPGStation v2 PVR Client」を選んでインストールします。
5. 「マイアドオン → PVR クライアント → EPGStation v2 PVR Client」の「設定」で、EPGStation の URL を入れて有効にします。

パソコンで [配布ページ](https://lunardial.github.io/kodi-pvr-epgstation2/) から `repository.lunardial.zip` をダウンロードし、手順 3 でそのファイルを選んでもかまいません。

### zip を直接入れる

1. [Releases](https://github.com/lunardial/kodi-pvr-epgstation2/releases) から、お使いの環境に合った zip をダウンロードします。
2. 「提供元不明のアドオン」をオンにしたうえで、「アドオン → zip ファイルからインストール」でダウンロードした zip を選びます。

この方法では自動更新されません。更新するときは、新しい zip を同じ手順で入れてください。あとからリポジトリを入れれば、そこから先は自動更新になります。

## ビルド

開発者向けのビルド手順は [README.md](README.md)（英語）を参照してください。

## 謝辞

本アドオンは、Harekaze 氏の [pvr.epgstation](https://github.com/Harekaze/pvr.epgstation) から多くの知見をいただいています。素晴らしい先行実装に感謝します。

ライブ視聴の放送データの解析には、Jean-Luc Barrière 氏による TSDemux ライブラリ（[inputstream.adaptive](https://github.com/xbmc/inputstream.adaptive) 同梱のもの、GPL-2.0-or-later）を使っています。

## ライセンス

[GPL-3.0](LICENSE)
