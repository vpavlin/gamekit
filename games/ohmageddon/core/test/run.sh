#!/usr/bin/env bash
# Ohmageddon's rules, then whole matches over a pretend internet. SAN=address,undefined for sanitizers.
set -euo pipefail
cd "$(dirname "$0")/.."; source ../../../sdk/test/deps.sh
F="-O2"; [ -n "${SAN:-}" ] && F="-O1 -g -fsanitize=$SAN"; OUT=${TMPDIR:-/tmp}/ohmageddon
g++ $F -std=c++17 -Wall -Wextra -Irt test/arena_test.cpp src/arena.cpp -o "$OUT-rules" && "$OUT-rules"
g++ $F -std=c++17 -Wall -Wextra -Irt -I"$GK_SDK/test" -I"$NJ" -I"$SI" test/play_test.cpp src/arena.cpp src/play.cpp rt/{wire,relay,node}.cpp -L"$SL" -lsodium -pthread -o "$OUT-play" && LD_LIBRARY_PATH="$SL" "$OUT-play"
