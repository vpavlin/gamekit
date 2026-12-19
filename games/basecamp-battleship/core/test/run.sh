#!/usr/bin/env bash
# Basecamp Battleship's tests: pure fleet rules, the gk::mp TurnGame, and two hosts in-process on
# a loopback hub. No Qt, no Logos SDK, no network.
set -euo pipefail
cd "$(dirname "$0")/.."
source ../../../sdk/test/deps.sh
OUT=${TMPDIR:-/tmp}/basecamp_battleship_test
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -Isrc -I"$NJ" test/rules_test.cpp src/bb.cpp -o "$OUT/rules_test"
"$OUT/rules_test"
g++ -O2 -std=c++17 -Wall -Wextra -Isrc -Imp -I"$NJ" -I"$SI" test/game_test.cpp src/bb.cpp src/bb_game.cpp \
    mp/mp.cpp -L"$SL" -lsodium -pthread -o "$OUT/game_test"
LD_LIBRARY_PATH="$SL" "$OUT/game_test"
g++ -O2 -std=c++17 -Wall -Wextra -Isrc -Imp -I"$NJ" -I"$SI" test/host_test.cpp \
    src/bb.cpp src/bb_game.cpp src/bb_host.cpp mp/mp.cpp \
    -L"$SL" -lsodium -pthread -o "$OUT/host_test"
LD_LIBRARY_PATH="$SL" timeout 90 "$OUT/host_test"
