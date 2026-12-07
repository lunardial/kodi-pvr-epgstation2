# TSDemux (MPEG-TS demultiplexer)

MPEG transport stream demultiplexer and elementary stream parsers (MPEG-2 video,
H.264, HEVC, AAC, AC-3, MPEG audio, ...) by Jean-Luc Barrière.

- Source: [xbmc/inputstream.adaptive](https://github.com/xbmc/inputstream.adaptive),
  `lib/mpegts/mpegts`, commit `456aedc119b80064dff96bf535bb5f99ba6f2abb`
- The same library is used by other Kodi add-ons (e.g. pvr.mythtv).
- License: GPL-2.0-or-later (see the header of each file)

The files are copied unchanged. The add-on uses the library for live TV from
Mirakurun (see `src/LiveDemux.cpp`).
