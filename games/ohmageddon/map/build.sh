#!/usr/bin/env bash
# The arena's map (map.py) and its picture (arena.frag.in -> ui/qml/arena.frag.qsb). Run after changing either.
set -euo pipefail
cd "$(dirname "$0")"
python3 map.py
Q=${QSB:-$(nix build --no-link --print-out-paths github:NixOS/nixpkgs/e9f00bd893984bc8ce46c895c3bf7cac95331127#qt6.qtshadertools)/bin/qsb}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
sed -e '/^\/\/MAP$/{r arena_map.glsl
d}' arena.frag.in > "$T/arena.frag"
"$Q" --glsl "300 es,150" --hlsl 50 --msl 12 -o ../ui/qml/arena.frag.qsb "$T/arena.frag"
ls -la ../ui/qml/arena.frag.qsb
