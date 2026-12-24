#!/usr/bin/env bash
# Proof of Present's verifier: native + wasm32 from the rules source (sdk/wasm/build.sh).
set -euo pipefail
cd "$(dirname "$0")"
GAME_SRC="$PWD/../core/src/chimney.cpp $PWD/spec_entry.cpp" GAME_INC="$PWD/../core/src" NAME=chimney OUT=${OUT:-$PWD/out} \
    ../../../sdk/wasm/build.sh
