# EPGStation v2 PVR Client for Kodi

[日本語版 README はこちら](README.ja.md)

A community-made Kodi PVR client for [EPGStation](https://github.com/l3tnun/EPGStation) v2, developed and maintained as a personal project.
It is not part of the EPGStation project itself, so please report any issues in this repository.

> **Status:** Early development. Not ready for everyday use yet.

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

## Requirements

| Component | Version |
|---|---|
| EPGStation | v2.x |
| Kodi | 22 "Piers" |

Target platforms: Windows (x64) and Android (arm64, e.g. Google TV devices).

## Installation

Installation instructions will be added once the first release is available.

## Building

The add-on is built with Kodi's binary add-on build system (same as the official PVR add-ons).
Every push builds Linux and Windows x64 packages on GitHub Actions; the Windows zip is available as a workflow artifact.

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
| `src/Genre.h` | ARIB genre to Kodi genre mapping |
| `pvr.epgstation2/` | Add-on metadata, settings and translations |
| `lib/nlohmann/json.hpp` | [nlohmann/json](https://github.com/nlohmann/json) 3.11.3 (MIT) |
| `tests/` | Standalone tests |

## Acknowledgements

This add-on is heavily inspired by [pvr.epgstation](https://github.com/Harekaze/pvr.epgstation) by Harekaze.
Many thanks for the excellent groundwork.

## License

[GPL-3.0](LICENSE)
