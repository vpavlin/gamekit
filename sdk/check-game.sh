#!/usr/bin/env bash
# Everything a game must pass before it's released or allowlisted, in one go:
#   1. its packaging: its own 256x256 icon (not a copy of another game's), a new version for changed
#      modules (not one already published from other code), the view's pin of its core;
#   2. the vendored SDK is current (sdk/vendor.sh --check);
#   3. its tests (core/test/run.sh: the bot, replay, tamper, claim, module surface);
#   4. every mode costs proof of work: a claim game's win holds proofs, and the bot earns chunks in
#      the scored mode (sdk/test/modes.cpp, against the game's own module surface);
#   5. its verifier builds to wasm32 with no imports (verifier/build.sh);
#   6. the wasm and native verifiers agree on recorded games, tampered ones and junk
#      (sdk/wasm/compare.js; on a difference it names the first tick where they part ways).
# What a script can't see (the view in a real window) is in docs/build-a-game.md, "Definition of done".
# usage: sdk/check-game.sh games/NAME [games to play, default 6]
#   env: GK_BASE (git ref to compare versions with, default origin/main), SKIP_PACKAGE=1
set -euo pipefail
GAME="$(cd "$1" && pwd)"; NAME="$(basename "$GAME")"; N="${2:-6}"
SDK="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$SDK/.." && pwd)"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
FAILS=0
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
warn() { echo "WARN $*"; }
meta() { python3 -c 'import json,sys; print(json.load(open(sys.argv[1])).get(sys.argv[2], ""))' "$1" "$2"; }
G() { git -C "$GAME" "$@"; }

if [ "${SKIP_PACKAGE:-}" != 1 ]; then
echo "== $NAME: package"
# The icon: its own, 256x256 PNG. A copied icon passes every other check and ships.
for m in core ui; do
  f="$GAME/$m/icon.png"
  if [ ! -f "$f" ]; then fail "$m/icon.png missing"; continue; fi
  size=$(python3 -c 'import struct,sys; d=open(sys.argv[1],"rb").read(24); print("%dx%d" % struct.unpack(">II", d[16:24]) if d[:8]==b"\x89PNG\r\n\x1a\n" else "not a PNG")' "$f")
  [ "$size" = "256x256" ] || fail "$m/icon.png is $size (want a 256x256 PNG)"
  sum=$(sha256sum "$f" | cut -c1-64)
  while IFS= read -r other; do
    case "$other" in "$GAME"/*) continue ;; esac
    if [ "$(sha256sum "$other" | cut -c1-64)" = "$sum" ]; then fail "$m/icon.png is byte-identical to ${other#"$ROOT"/}: draw the game its own"; break; fi
  done < <(find "$ROOT/games" "$ROOT/arcade" -name icon.png -not -path '*/node_modules/*' 2>/dev/null)
done
echo "icons: checked"

if G rev-parse --git-dir >/dev/null 2>&1; then
  REL="$(G rev-parse --show-prefix)"; REL="${REL%/}"   # the game's path in its repository
  BASE="${GK_BASE:-origin/main}"
  for m in core ui; do
    name=$(meta "$GAME/$m/metadata.json" name); ver=$(meta "$GAME/$m/metadata.json" version)
    # A signed package can't be republished at the same version: changed code needs a new one.
    if [ -f "$ROOT/arcade/repo/approved.json" ]; then
      src=$(python3 -c 'import json,sys
for e in json.load(open(sys.argv[1])):
    if e.get("name")==sys.argv[2] and e.get("version")==sys.argv[3]: print(e.get("source","").split("@")[-1])' "$ROOT/arcade/repo/approved.json" "$name" "$ver")
      if [ -n "$src" ] && G cat-file -e "$src^{commit}" 2>/dev/null; then
        if G diff --quiet "$src" -- "$GAME/$m"; then echo "$name $ver: as published (from ${src:0:9})"
        else fail "$name $ver is published from ${src:0:9}, and $m/ has changed since: bump the version in $m/metadata.json"; fi
      fi
    fi
    # Against the base branch: changed but the same version (a rebuild that can't be told apart).
    if G rev-parse -q --verify "$BASE^{commit}" >/dev/null && G cat-file -e "$BASE:$REL/$m/metadata.json" 2>/dev/null; then
      basever=$(G show "$BASE:$REL/$m/metadata.json" | python3 -c 'import json,sys; print(json.load(sys.stdin).get("version",""))')
      if ! G diff --quiet "$BASE" -- "$GAME/$m" && [ "$basever" = "$ver" ]; then
        warn "$m/ differs from $BASE but its version is still $ver: bump it before you build a package to publish"
      fi
    fi
  done
  # The view's pin of its core (ui/flake.nix): a flake can't pin the commit it is in, so the pin
  # names an earlier one. It must hold the core, and should be the core this view is released with.
  pin=$(grep -oE '_core\.url *= *"github:[^"]+"' "$GAME/ui/flake.nix" | head -1 | sed -E 's/.*"github:([^"]+)"/\1/' || true)
  if [ -z "$pin" ]; then warn "ui/flake.nix: no github: pin of the core found"
  else
    owner=${pin%%/*}; rest=${pin#*/}; rev=$(echo "$rest" | cut -d/ -f2 | cut -d'?' -f1); dir=$(echo "$pin" | sed -nE 's/.*[?&]dir=([^&]+).*/\1/p')
    upstream=$(G remote get-url origin 2>/dev/null | sed -E 's#.*github.com[:/]([^/]+)/.*#\1#')
    [ -n "$upstream" ] && [ "$owner" != "$upstream" ] && warn "ui/flake.nix pins the core from $owner's repository, not $upstream's: re-pin on the upstream commit before a release"
    if ! G cat-file -e "$rev^{commit}" 2>/dev/null; then warn "ui/flake.nix pins $rev, which isn't in this clone: can't check it"
    elif ! G cat-file -e "$rev:$dir/metadata.json" 2>/dev/null; then fail "ui/flake.nix pins $rev, which has no $dir: the view won't build without --override-input"
    else
      pinver=$(G show "$rev:$dir/metadata.json" | python3 -c 'import json,sys; print(json.load(sys.stdin).get("version",""))')
      corever=$(meta "$GAME/core/metadata.json" version)
      if [ "$dir" = "$REL/core" ] && ! G diff --quiet "$rev" -- "$GAME/core"; then
        changed=$(G diff --name-only "$rev" -- "$GAME/core" | sed "s#^$REL/core/##" | head -5 | paste -sd' ')
        warn "ui/flake.nix pins the core at ${rev:0:9} ($pinver); core/ has changed since (now $corever: $changed): re-pin before releasing a view that needs the change"
      else echo "ui pin: core ${rev:0:9} ($pinver) = this tree's core"; fi
    fi
  fi
else
  echo "not in a git repository: version and pin checks skipped"
fi
[ $FAILS = 0 ] || { echo "== $NAME: $FAILS packaging failure(s)"; exit 1; }
fi

echo "== $NAME: SDK copy"
"$SDK/vendor.sh" "$GAME/core" --check
if [ -f "$GAME/ui/qml/GameShell.qml" ]; then "$SDK/vendor.sh" "$GAME/ui" --check; fi   # a view may have its own screens
echo "== $NAME: tests"
WRITE_VECTORS="$TMP/vectors.json" "$GAME/core/test/run.sh" "$N"
echo "== $NAME: modes (every mode costs proof of work)"
(
  source "$SDK/test/deps.sh"
  C="$GAME/core"
  g++ -O2 -std=c++17 -I"$C/src" -I"$C/gk" -I"$C/test" -I"$NJ" -I"$SI" -I"$CI" \
    -DGK_GAME_INCLUDE="\"$NAME.h\"" -DGK_HOST_INCLUDE="\"${NAME}_host.h\"" -DGK_NS="$NAME" \
    "$SDK/test/modes.cpp" "$C/src/$NAME.cpp" "$C/src/${NAME}_host.cpp" "$C/test/bot.cpp" \
    "$C"/gk/{record,check,pow,claim,beacon,session,host,score,board}.cpp \
    -L"$SL" -L"$CL" -lsodium -lcurl -pthread -o "$TMP/modes"
  LD_LIBRARY_PATH="$SL:$CL" "$TMP/modes"
)
echo "== $NAME: verifier"
OUT="$TMP/out" "$GAME/verifier/build.sh" | tail -1
echo "== $NAME: native vs wasm"
node "$SDK/wasm/compare.js" "$TMP/out/$NAME-verifier.wasm" "$TMP/out/$NAME-verify-native" "$TMP/vectors.json"
if [ -f "$GAME/verifier/vectors.json" ]; then
  echo "== $NAME: native vs wasm (committed vectors)"
  node "$SDK/wasm/compare.js" "$TMP/out/$NAME-verifier.wasm" "$TMP/out/$NAME-verify-native" "$GAME/verifier/vectors.json" | tail -1
fi
echo "== $NAME: all checks passed"
