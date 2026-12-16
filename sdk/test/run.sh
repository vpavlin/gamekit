#!/usr/bin/env bash
# The SDK's own tests (no game, no Qt, no Logos SDK): gk::mp over the loopback, and the Delivery light.
set -euo pipefail
cd "$(dirname "$0")"
source ./deps.sh
OUT=${TMPDIR:-/tmp}/gk_sdk_test
mkdir -p "$OUT"
g++ -O2 -std=c++17 -Wall -Wextra -I../mp -I. -I"$SI" -I"$NJ" mp_test.cpp ../mp/mp.cpp -L"$SL" -lsodium -pthread -o "$OUT/mp_test"
g++ -O2 -std=c++17 -Wall -Wextra -I../gk -I"$NJ" health_test.cpp -o "$OUT/health_test"
echo "== gk::mp"
LD_LIBRARY_PATH="$SL" "$OUT/mp_test"
echo "== Delivery light"
"$OUT/health_test" > "$OUT/health.txt" || { cat "$OUT/health.txt"; exit 1; }
echo "ok"
