#!/usr/bin/env bash
# Tarmacaroni's rules, then whole races over a pretend internet. SAN=address,undefined for sanitizers.
set -euo pipefail
cd "$(dirname "$0")/.."; source ../../../sdk/test/deps.sh
F="-O2"; [ -n "${SAN:-}" ] && F="-O1 -g -fsanitize=$SAN"; OUT=${TMPDIR:-/tmp}/tarmacaroni; W="-Wall -Wextra -Wno-misleading-indentation"
g++ $F -std=c++17 $W -Isrc -Irt test/race_test.cpp src/race.cpp -o "$OUT-rules" && "$OUT-rules"
g++ $F -std=c++17 $W -Isrc -Irt -I"$GK_SDK/test" -I"$NJ" -I"$SI" test/play_test.cpp src/{race,play}.cpp rt/{wire,relay,node,online,discovery,room,pointer}.cpp -L"$SL" -lsodium -ldl -pthread -o "$OUT-play" && LD_LIBRARY_PATH="$SL" "$OUT-play"
