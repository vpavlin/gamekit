#!/usr/bin/env bash
# gk::rt's tests: a pretend internet, no real network. SAN=address,undefined or SAN=thread for sanitizers.
set -euo pipefail
source "$(dirname "$0")/deps.sh"
OUT=${TMPDIR:-/tmp}/gk_rt_test; F="-O2"; [ -n "${SAN:-}" ] && F="-O1 -g -fsanitize=$SAN"
g++ $F -std=c++17 -Wall -Wextra -I"$SI" -I"$GK_SDK/rt" "$GK_SDK/test/rt_test.cpp" "$GK_SDK"/rt/{wire,relay,node}.cpp -L"$SL" -lsodium -pthread -o "$OUT"
LD_LIBRARY_PATH="$SL" "$OUT" "$@"
