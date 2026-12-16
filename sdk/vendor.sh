#!/usr/bin/env bash
# Copy the SDK into a game: into a core module (DEST/gk: the C++ library, so its Nix build is
# self-contained) or into a view (DEST/qml/GameShell.qml: the shared view shell).
# With --wasm (a core that runs other games' WASM verifiers: the gifter, the Arcade), also
# DEST/wasmhost: the verifier runner and the wasm3 interpreter.
# With --mp (a turn-based multiplayer game), also DEST/mp: gk::mp (docs/multiplayer.md). --check
# checks DEST/mp whenever it exists.
# usage: sdk/vendor.sh path/to/game/core|ui [--check] [--wasm] [--mp]   (--check: fail if the copy differs)
set -euo pipefail
SDK="$(cd "$(dirname "$0")" && pwd)"
if grep -q '"type": *"ui_qml"' "$1/metadata.json" 2>/dev/null; then
  SRC="$SDK/qml/GameShell.qml"; DEST="$1/qml/GameShell.qml"
  if [ "${2:-}" = "--check" ]; then diff "$SRC" "$DEST" && echo "GameShell.qml up to date in $1"; exit; fi
  cp "$SRC" "$DEST"; echo "vendored GameShell.qml into $1/qml"; exit
fi
DEST="$1/gk"
CHECK=0; WASM=0; MP=0
for a in "${@:2}"; do [ "$a" = "--check" ] && CHECK=1; [ "$a" = "--wasm" ] && WASM=1; [ "$a" = "--mp" ] && MP=1; done
if [ $CHECK = 1 ]; then
  diff -r "$SDK/gk" "$DEST" && echo "gk up to date in $1" || exit 1
  if [ $WASM = 1 ]; then diff -r "$SDK/wasmhost" "$1/wasmhost" && echo "wasmhost up to date in $1" || exit 1; fi
  if [ $MP = 1 ] || [ -d "$1/mp" ]; then diff -r "$SDK/mp" "$1/mp" && echo "mp up to date in $1" || exit 1; fi
  exit 0
fi
mkdir -p "$DEST"
rm -f "$DEST"/*.h "$DEST"/*.cpp "$DEST"/*.hpp
cp "$SDK/gk"/*.h "$SDK/gk"/*.cpp "$SDK/gk"/*.hpp "$DEST"/
echo "vendored $(ls "$DEST" | wc -l) files into $DEST"
if [ $WASM = 1 ]; then rm -rf "$1/wasmhost"; cp -r "$SDK/wasmhost" "$1/wasmhost"; echo "vendored wasmhost into $1/wasmhost"; fi
if [ $MP = 1 ]; then rm -rf "$1/mp"; cp -r "$SDK/mp" "$1/mp"; echo "vendored mp into $1/mp"; fi
