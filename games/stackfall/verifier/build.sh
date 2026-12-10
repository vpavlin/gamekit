#!/usr/bin/env bash
# Stackfall's verifier: native + wasm32 from the rules source (sdk/wasm/build.sh).
set -euo pipefail
cd "$(dirname "$0")"
GAME_SRC="$PWD/../core/src/stackfall.cpp $PWD/spec_entry.cpp" GAME_INC="$PWD/../core/src" NAME=stackfall OUT=${OUT:-$PWD/out} \
    ../../../sdk/wasm/build.sh
