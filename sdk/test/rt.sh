#!/usr/bin/env bash
# gk::rt's tests: a pretend internet, no real network; then the attacks. SAN=address,undefined or SAN=thread for sanitizers.
set -euo pipefail
source "$(dirname "$0")/deps.sh"
OUT=${TMPDIR:-/tmp}/gk_rt_test; F="-O2"; [ -n "${SAN:-}" ] && F="-O1 -g -fsanitize=$SAN"
for t in rt_test rt_attack; do
  g++ $F -std=c++17 -Wall -Wextra -I"$SI" -I"$GK_SDK/rt" "$GK_SDK/test/$t.cpp" "$GK_SDK"/rt/{wire,relay,node}.cpp -L"$SL" -lsodium -pthread -o "$OUT-$t"
  LD_LIBRARY_PATH="$SL" "$OUT-$t" "$@"
done
g++ $F -std=c++17 -Wall -Wextra -I"$NJ" -I"$GK_SDK/rt" "$GK_SDK/test/rt_discovery.cpp" "$GK_SDK"/rt/{wire,discovery}.cpp -pthread -o "$OUT-disc"
"$OUT-disc"
