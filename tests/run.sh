#!/bin/sh
# Builds and runs the standalone tests.
# Usage: tests/run.sh <path to kodi-dev-kit include dir>
#   e.g. tests/run.sh ../xbmc/xbmc/addons/kodi-dev-kit/include
set -eu

ROOT=$(cd "$(dirname "$0")/.." && pwd)
KODI_INCLUDE=${1:?"path to kodi-dev-kit/include is required"}
OUT=${TMPDIR:-/tmp}/epgstation2-tests

${CXX:-c++} -std=c++17 -Wall -Wextra -O0 -g \
  -I"$ROOT/lib" -I"$KODI_INCLUDE" \
  "$ROOT/tests/EpgStationClientTest.cpp" "$ROOT/src/EpgStationClient.cpp" \
  -o "$OUT"
"$OUT"
