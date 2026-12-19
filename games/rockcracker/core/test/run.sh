#!/usr/bin/env bash
# Rockcracker's rules + module surface tests (no Qt, no Logos SDK): gamekit's test kit with a bot.
set -euo pipefail
cd "$(dirname "$0")/.."
source ../../../sdk/test/deps.sh
OUT=${TMPDIR:-/tmp}/rockcracker_test
g++ -O2 -std=c++17 -Wall -Wextra -Isrc -Igk -I"$GK_SDK/test" -I"$SI" -I"$NJ" -I"$CI" \
    test/game_test.cpp test/bot.cpp src/rockcracker.cpp src/rockcracker_host.cpp "$GK_SDK/test/testkit.cpp" \
    gk/record.cpp gk/check.cpp gk/pow.cpp gk/claim.cpp gk/beacon.cpp gk/session.cpp gk/host.cpp gk/score.cpp gk/board.cpp \
    -L"$SL" -L"$CL" -lsodium -lcurl -pthread -o "$OUT"
LD_LIBRARY_PATH="$SL:$CL" "$OUT" "$@"