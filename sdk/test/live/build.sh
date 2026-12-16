#!/usr/bin/env bash
# Builds the gk_mp_probe core module (.lgx, portable) from a copy of this directory with the SDK
# vendored in (sdk/gk, sdk/mp, sdk/test/mp_games.h). usage: sdk/test/live/build.sh [out-link]
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SDK="$(cd "$HERE/../.." && pwd)"
OUT=${1:-$HERE/result}
WORK=$(mktemp -d /tmp/gk-mp-probe.XXXXXX)
cp -r "$HERE"/flake.nix "$HERE"/flake.lock "$HERE"/metadata.json "$HERE"/CMakeLists.txt "$HERE"/src "$WORK"/
cp -r "$SDK/gk" "$SDK/mp" "$WORK"/
cp "$SDK/test/mp_games.h" "$WORK/src/"
nix build "path:$WORK#lgx-portable" -o "$OUT" --print-build-logs
echo "built $(ls "$OUT"/*.lgx)"
