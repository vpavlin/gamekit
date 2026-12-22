#!/usr/bin/env bash
# Rivethall's rules. SAN=address,undefined for sanitizers.
set -euo pipefail
cd "$(dirname "$0")/.."
F="-O2"; [ -n "${SAN:-}" ] && F="-O1 -g -fsanitize=$SAN"; OUT=${TMPDIR:-/tmp}/rivethall_test
g++ $F -std=c++17 -Wall -Wextra test/arena_test.cpp src/arena.cpp -o "$OUT" && "$OUT"
