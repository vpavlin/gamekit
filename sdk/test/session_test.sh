#!/usr/bin/env bash
# Session tests: input timing (no network: practice seeds).
set -euo pipefail
source "$(dirname "$0")/deps.sh"
OUT=${TMPDIR:-/tmp}/gk_session_test
G="$GK_SDK/gk"
g++ -O2 -std=c++17 -Wall -Wextra -I"$G" -I"$SI" -I"$NJ" -I"$CI" "$GK_SDK/test/session_test.cpp" \
    "$G/session.cpp" "$G/record.cpp" "$G/check.cpp" "$G/pow.cpp" "$G/claim.cpp" "$G/beacon.cpp" "$G/score.cpp" \
    -L"$SL" -L"$CL" -lsodium -lcurl -pthread -o "$OUT"
LD_LIBRARY_PATH="$SL:$CL" "$OUT" "$@"
