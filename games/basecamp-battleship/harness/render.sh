#!/usr/bin/env bash
# Screenshots of Basecamp Battleship's view against the real Host + gk::mp layer, offscreen and in-process.
# usage: harness/render.sh "step;;step;;..."   (QML expressions on the view's root)
# env: STEP_MS (default 1400), WIN_W/WIN_H, OUT (default /tmp/basecamp-battleship-shots)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
GAME="$(cd "$HERE/.." && pwd)"
source "$GAME/../../sdk/test/deps.sh"
QB=${QB:-/nix/store/m60kdii15y6rzz1ivlhaw8979z1qbgap-qtbase-6.9.2}
QDECL=${QDECL:-/nix/store/mwqrqdvh2163ga9p0yi24s9303324ss3-qtdeclarative-6.9.2}
C="$GAME/core"
BIN="${TMPDIR:-/tmp}/basecamp-battleship-harness"
SRC="$HERE/harness.cpp $C/src/bb.cpp $C/src/bb_game.cpp $C/src/bb_host.cpp $C/mp/mp.cpp"
if [ ! -x "$BIN" ] || [ -n "$(find $HERE/harness.cpp $C/src $C/mp -newer "$BIN" 2>/dev/null)" ]; then
  "$QB/libexec/moc" "$HERE/harness.cpp" -o "$HERE/harness.moc"
  g++ -O2 -std=c++17 -fPIC $SRC -o "$BIN" -I"$HERE" -I"$C/src" -I"$C/mp" -I"$NJ" -I"$SI" -I"$CI" \
    -I"$QB/include" -I"$QB/include/QtCore" -I"$QB/include/QtGui" -I"$QDECL/include" -I"$QDECL/include/QtQml" -I"$QDECL/include/QtQuick" \
    -L"$QB/lib" -L"$QDECL/lib" -L"$SL" -L"$CL" -lQt6Core -lQt6Gui -lQt6Qml -lQt6Quick -lsodium -lcurl -pthread
  rm -f "$HERE/harness.moc"
fi
OUTDIR="${OUT:-${TMPDIR:-/tmp}/basecamp-battleship-shots}"
mkdir -p "$OUTDIR"; rm -f "$OUTDIR"/*.png
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QT_QUICK_CONTROLS_STYLE=Basic
export QML2_IMPORT_PATH="$QDECL/lib/qt-6/qml"
export LD_LIBRARY_PATH="$QB/lib:$QDECL/lib:$SL:$CL"
"$BIN" "$GAME/ui/qml/Main.qml" "$OUTDIR" "$1"
