#!/usr/bin/env bash
# Copy the SDK into a game: into a core module (DEST/gk: the C++ library, so its Nix build is
# self-contained) or into a view (DEST/qml/GameShell.qml: the shared view shell).
# With --wasm (a core that runs other games' WASM verifiers: the gifter, the Arcade), also
# DEST/wasmhost: the verifier runner and the wasm3 interpreter.
# With --rt (a real-time game): only gk::rt into a core (DEST/rt), or RtShell.qml and its controls into a view
# (docs/realtime.md), and nothing else.
# usage: sdk/vendor.sh path/to/game/core|ui [--check] [--wasm | --rt]   (--check: fail if the copy differs)
set -euo pipefail
SDK="$(cd "$(dirname "$0")" && pwd)"
if grep -q '"type": *"ui_qml"' "$1/metadata.json" 2>/dev/null; then
  case " $* " in *" --rt "*)      # a real-time game: RtShell and its controls
    for f in "$SDK"/qml/Rt*.qml; do
      case " $* " in *" --check "*) diff "$f" "$1/qml/$(basename "$f")" || exit 1;; *) cp "$f" "$1/qml/";; esac
    done; echo "RtShell $(case " $* " in *" --check "*) echo "up to date in";; *) echo "vendored into";; esac) $1/qml"; exit;;
  esac
  SRC="$SDK/qml/GameShell.qml"; DEST="$1/qml/GameShell.qml"
  if [ "${2:-}" = "--check" ]; then diff "$SRC" "$DEST" && echo "GameShell.qml up to date in $1"; exit; fi
  cp "$SRC" "$DEST"; echo "vendored GameShell.qml into $1/qml"; exit
fi
for a in "${@:2}"; do if [ "$a" = "--rt" ]; then
  case " $* " in *" --check "*) diff -r "$SDK/rt" "$1/rt" && echo "rt up to date in $1"; exit;; esac
  rm -rf "$1/rt"; mkdir -p "$1/rt"; cp "$SDK/rt"/*.h "$SDK/rt"/*.cpp "$1/rt/"; echo "vendored gk::rt into $1/rt"; exit
fi; done
DEST="$1/gk"
CHECK=0; WASM=0
for a in "${@:2}"; do [ "$a" = "--check" ] && CHECK=1; [ "$a" = "--wasm" ] && WASM=1; done
if [ $CHECK = 1 ]; then
  diff -r "$SDK/gk" "$DEST" && echo "gk up to date in $1" || exit 1
  if [ $WASM = 1 ]; then diff -r "$SDK/wasmhost" "$1/wasmhost" && echo "wasmhost up to date in $1" || exit 1; fi
  exit 0
fi
mkdir -p "$DEST"
rm -f "$DEST"/*.h "$DEST"/*.cpp "$DEST"/*.hpp
cp "$SDK/gk"/*.h "$SDK/gk"/*.cpp "$SDK/gk"/*.hpp "$DEST"/
echo "vendored $(ls "$DEST" | wc -l) files into $DEST"
if [ $WASM = 1 ]; then rm -rf "$1/wasmhost"; cp -r "$SDK/wasmhost" "$1/wasmhost"; echo "vendored wasmhost into $1/wasmhost"; fi
