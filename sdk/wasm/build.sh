#!/usr/bin/env bash
# Build a game's verifier natively and to wasm32 (no imports), from the same rules source.
# usage: GAME_SRC="rules.cpp spec_entry.cpp" GAME_INC=dir NAME=mygame ./build.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SDK="$HERE/.."
# The toolchain and the JSON headers come from pinned nixpkgs revisions, so a verifier's sha256 (which the
# Arcade directory and the gifter allowlist pin) is the same on every machine. Changing this rev
# changes every verifier's hash: re-pin them all with it. (The Arcade's verifiers of 2026-12-01 were
# built with this rev.)
WASM_NIXPKGS=${WASM_NIXPKGS:-github:NixOS/nixpkgs/1e69be93f90631933f1b6cb823bc985c152d2575}
_out() { nix build --no-link --print-out-paths "$WASM_NIXPKGS#$1"; }
# The JSON headers: the modules' own (logos-module-builder 0.3.1's nixpkgs, as sdk/test/deps.sh), 3.11.3.
JSON_NIXPKGS=${JSON_NIXPKGS:-github:NixOS/nixpkgs/e9f00bd893984bc8ce46c895c3bf7cac95331127}
NJ=${JSON_INCLUDE_WASM:-$(nix build --no-link --print-out-paths "$JSON_NIXPKGS#nlohmann_json")/include}
WCC=${WASM_CXX:-$(_out pkgsCross.wasi32.stdenv.cc)/bin/wasm32-unknown-wasip1-clang++}
LLD=${LLD_BIN:-$(_out lld_21)/bin}
export PATH="$LLD:$PATH"
CXXLIB=${WASM_CXXLIB:-$(_out pkgsCross.wasi32.llvmPackages_21.libcxx)/lib}
OUT=${OUT:-out}
mkdir -p "$OUT"
SRC="$HERE/verify_json.cpp $SDK/gk/record.cpp $GAME_SRC"
INC="-I$SDK/gk -I$HERE -I$GAME_INC -I$NJ"
g++ -O2 -std=c++17 -Wall $INC $SRC "$HERE/native_main.cpp" -o "$OUT/$NAME-verify-native"
"$WCC" -O2 -std=c++17 -fno-exceptions -DJSON_NOEXCEPTION -DNDEBUG $INC \
    -mexec-model=reactor -L"$CXXLIB" -Wl,--no-entry -Wl,--strip-all -Wl,--initial-memory=1048576 -Wl,--max-memory=67108864 \
    $SRC "$HERE/abi.cpp" -o "$OUT/$NAME-verifier.wasm"
sha256sum "$OUT/$NAME-verifier.wasm"
