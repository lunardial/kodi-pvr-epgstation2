# EPGStation v2 PVR Client for Kodi

[日本語版 README はこちら](README.ja.md)

A community-made Kodi PVR client for [EPGStation](https://github.com/l3tnun/EPGStation) v2, developed and maintained as a personal project.
It is not part of the EPGStation project itself, so please report any issues in this repository.

## Features

- [x] Channels (grouped by Terrestrial / BS / CS) and channel logos
- [x] EPG with genres
- [x] Live TV (M2TS stream from EPGStation, or directly from Mirakurun for fast channel switching)
- [x] Recordings (list, playback, delete) and disk usage
- [x] Chasing playback of recordings in progress
- [x] Timers: one-time reservations (from the guide or by time) and rules (keyword based)

## Settings

| Setting | Description |
|---|---|
| EPGStation URL | e.g. `http://192.168.1.10:8888` (the `/#/` part shown in the browser is ignored) |
| Prefer encoded files | Play the encoded file instead of the original TS when both exist |
| Hide sub channels | Hide terrestrial sub channels and 1seg services (on by default) |
| Live stream mode | Index of the M2TS live stream entry in EPGStation's `config.yml` (0 = first entry) |
| Mirakurun URL | Optional. If your EPGStation uses Mirakurun, set its URL (e.g. `http://192.168.1.10:40772`) to receive live TV directly from it. Channel switching becomes much faster. Leave empty to use EPGStation only |

## How live TV works

The add-on can receive live TV in two ways.

- **Through EPGStation (default)**: Kodi plays EPGStation's M2TS live stream. This needs nothing but EPGStation, but switching channels is slow.
- **Directly from Mirakurun (when "Mirakurun URL" is set)**: the add-on reads the broadcast from Mirakurun, picks out the video and audio streams (captions and data broadcasting are left out) and hands them to Kodi from the first key frame on, with video and audio starting at the same time. Channels switch in about 2 seconds on terrestrial, BS and CS alike.

Turning off "Split video and audio in the add-on" goes back to the previous method, where a small relay inside the add-on (listening on `127.0.0.1` only) passes the whole stream to Kodi. Use it to narrow down playback problems.

## Requirements

| Component | Version |
|---|---|
| EPGStation | v2.x |
| Kodi | 22 "Piers" |

Mirakurun (optional, for live TV straight from Mirakurun):

| Backend | Tested |
|---|---|
| Mirakurun 4.3.0 | Yes |
| Mirakurun 3.x–4.2.x | Not yet (expected to work) |
| mirakc | Not yet (expected to work) |

The add-on only calls `/api/services/{id}/stream` on Mirakurun, so any version with that API should work.

Platforms:

| Platform | File | Tested |
|---|---|---|
| Windows (x64) | `pvr.epgstation2-<version>-windows-x64.zip` | Yes |
| Android (64-bit ARM) | `pvr.epgstation2-<version>-android-aarch64.zip` | Not yet |
| Android (32-bit ARM) | `pvr.epgstation2-<version>-android-armv7.zip` | Not yet |

The Android packages are built but have not been tested on a real device yet. Many Google TV devices run a 32-bit Kodi even on a 64-bit CPU, so pick the package that matches the CPU shown in Kodi's System information (aarch64 or armv7). Reports of whether it works are welcome in the issues.

## Installation

### From the repository (recommended, with automatic updates)

Install "lunardial Add-on Repository" once and Kodi keeps the add-on up to date. The right package for Windows or Android is picked automatically.

1. In Kodi, open Settings → System → Add-ons and turn on "Unknown sources".
2. Open Settings → File manager → Add source, enter `https://lunardial.github.io/kodi-pvr-epgstation2/` and give it a name (e.g. `lunardial`).
3. Choose Add-ons → Install from zip file, open the source you just added and select `repository.lunardial.zip`.
4. Choose Add-ons → Install from repository → lunardial Add-on Repository → PVR clients → EPGStation v2 PVR Client.
5. Open My add-ons → PVR clients → EPGStation v2 PVR Client → Configure, enter your EPGStation URL and enable the add-on.

You can also download `repository.lunardial.zip` from the [download page](https://lunardial.github.io/kodi-pvr-epgstation2/) and select that file in step 3.

### From a zip file

1. Download the zip for your platform from [Releases](https://github.com/lunardial/kodi-pvr-epgstation2/releases).
2. With "Unknown sources" turned on, choose Add-ons → Install from zip file and select the downloaded zip.

This does not update automatically. Install a newer zip the same way, or add the repository later to get automatic updates.

## Building

The add-on is built with Kodi's binary add-on build system (same as the official PVR add-ons).
Every push builds the add-on for Linux, Windows x64 and Android (arm64-v8a, armeabi-v7a) on GitHub Actions; the Windows and Android zips are available as workflow artifacts.
Pushing a version tag (`v1.2.3`, matching the version in `addon.xml.in`) also publishes those zips as a GitHub release.
For Android, the workflow uses the NDK with `.github/android/toolchain.cmake`.
After every build, the "Kodi repository" workflow publishes the Kodi add-on repository on GitHub Pages from the latest release (`scripts/build_repo.py`, add-on in `repository.lunardial/`).

Local build (Linux):

```sh
git clone --depth 1 --branch Piers https://github.com/xbmc/xbmc.git
git clone https://github.com/lunardial/kodi-pvr-epgstation2.git pvr.epgstation2

mkdir -p definition/pvr.epgstation2
echo "pvr.epgstation2 $PWD/pvr.epgstation2" > definition/pvr.epgstation2/pvr.epgstation2.txt

cmake -B build \
  -DADDONS_TO_BUILD=pvr.epgstation2 \
  -DADDON_SRC_PREFIX=$PWD \
  -DADDONS_DEFINITION_DIR=$PWD/definition \
  -DCMAKE_INSTALL_PREFIX=$PWD/install \
  -DPACKAGE_ZIP=1 \
  xbmc/cmake/addons
cmake --build build --target package-pvr.epgstation2
```

Note: the source directory must be named `pvr.epgstation2` (the add-on id).

Tests for the API client (no Kodi needed):

```sh
pvr.epgstation2/tests/run.sh xbmc/xbmc/addons/kodi-dev-kit/include
```

## Project layout

| Path | Description |
|---|---|
| `src/EpgStationClient.*` | EPGStation v2 REST API client (Kodi independent) |
| `src/PvrClient.*` | Kodi PVR client implementation |
| `src/LiveDemux.*` | Live TV from Mirakurun demultiplexed by the add-on (TSDemux): first video and audio stream, from a key frame on |
| `src/Mpeg2Field.h` | Detects MPEG-2 field pictures so that both fields of a frame go to Kodi in one packet |
| `src/LiveProxy.*` | Local HTTP relay for live TV from Mirakurun (127.0.0.1 only), used when the add-on does not demultiplex |
| `src/LiveStream.*`, `src/TsPcr.h` | Reads the Mirakurun stream, aligns it to a sequence header and pre-buffers by PCR time |
| `src/RecordedStream.*` | Seekable stream for chasing playback of recordings in progress |
| `src/Genre.h` | ARIB genre to Kodi genre mapping |
| `pvr.epgstation2/` | Add-on metadata, settings and translations |
| `lib/nlohmann/json.hpp` | [nlohmann/json](https://github.com/nlohmann/json) 3.11.3 (MIT) |
| `lib/mpegts/` | TSDemux MPEG-TS demultiplexer by Jean-Luc Barrière, from [inputstream.adaptive](https://github.com/xbmc/inputstream.adaptive) (GPL-2.0-or-later, see `lib/mpegts/README.md`) |
| `tests/` | Standalone tests |
| `.github/icon/icon.svg` | Source of the add-on icon |
| `repository.lunardial/` | Kodi repository add-on (update source served from GitHub Pages) |
| `scripts/build_repo.py` | Builds the repository site from the release zips |

## Acknowledgements

This add-on is heavily inspired by [pvr.epgstation](https://github.com/Harekaze/pvr.epgstation) by Harekaze.
Many thanks for the excellent groundwork.

## License

[GPL-3.0](LICENSE)
