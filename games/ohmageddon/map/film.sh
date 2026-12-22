#!/usr/bin/env bash
# film.sh TAPE OUT.mp4 [from-frame] [frames] : a smooth video of a real match, from its tape (see film.cpp).
# Needs an X display (Xvfb is fine). SIZE=1280x720.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; S=${SIZE:-1280x720}; W=${S%x*}; H=${S#*x}
QB=${QB:-/nix/store/dkfr32yi7p8cdxsnll05q1kax19fl7ay-qtbase-6.9.2}; QD=${QD:-/nix/store/agvpq5n8vcqwnkmn8bp8rlczy3fdxm6n-qtdeclarative-6.9.2}; DS=${DS:-/nix/store/w9ra12n0yabd275v33m8x7lqnnrcgb9f-logos-design-system-1.0.0/lib}
B=${TMPDIR:-/tmp}/gk-film; if [ ! -x "$B" ] || [ "$HERE/film.cpp" -nt "$B" ]; then T=$(mktemp -d); "$QB/libexec/moc" "$HERE/film.cpp" -o "$T/film.moc"; g++ -O2 -std=c++17 -fPIC "$HERE/film.cpp" -o "$B" -I"$T" -I"$QB/include" -I"$QB/include/QtCore" -I"$QB/include/QtGui" -I"$QD/include" -I"$QD/include/QtQml" -I"$QD/include/QtQuick" -L"$QB/lib" -L"$QD/lib" -lQt6Core -lQt6Gui -lQt6Qml -lQt6Quick -Wl,--allow-shlib-undefined; rm -rf "$T"; fi
export QML2_IMPORT_PATH="$QD/lib/qt-6/qml:$DS" QML_IMPORT_PATH="$QD/lib/qt-6/qml:$DS" QT_PLUGIN_PATH="$QB/lib/qt-6/plugins" QT_QUICK_CONTROLS_STYLE=Basic
${LOADER:-} ${LOADER:+--library-path "$QB/lib:$QD/lib:${EXTRA_LIBS:-}"} "$B" "$HERE/../ui/qml/Main.qml" "$1" "$W" "$H" "${3:-1}" "${4:-100000000}" | ffmpeg -y -loglevel error -f rawvideo -pix_fmt rgba -s "${W}x${H}" -r 60 -i - -c:v libx264 -preset medium -crf 21 -pix_fmt yuv420p -movflags +faststart "$2"
