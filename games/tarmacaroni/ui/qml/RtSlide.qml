// A named slider, for RtShell's settings: moved() while dragging, done() at the end.
import QtQuick
import QtQuick.Layouts
import Logos.Theme

RowLayout {
    function tok(k, other) { const p = typeof Theme !== "undefined" ? Theme.palette : null; return p && p[k] !== undefined ? p[k] : other }
    id: sl; property string name: ""; property real lo: 0; property real hi: 1; property real value: 0; property string show: ""; signal moved(real v); signal done()
    spacing: 10; Layout.fillWidth: true
    Text { text: sl.name; color: tok("text", "#ececf1"); font.pixelSize: 14; Layout.preferredWidth: 110 }
    Item {
        Layout.fillWidth: true; implicitHeight: 32
        Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 4; radius: 2; color: tok("borderHairline", "#2e2e36") }
        Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width * (sl.value - sl.lo) / (sl.hi - sl.lo); height: 4; radius: 2; color: tok("primary", "#ff7a3d") }
        Rectangle { width: 16; height: 16; radius: 8; color: tok("text", "#ececf1"); anchors.verticalCenter: parent.verticalCenter; x: (parent.width - 16) * (sl.value - sl.lo) / (sl.hi - sl.lo) }
        MouseArea { anchors.fill: parent; function go(x) { sl.moved(sl.lo + (sl.hi - sl.lo) * Math.max(0, Math.min(1, x / width))) } onPressed: function (e) { go(e.x) } onPositionChanged: function (e) { go(e.x) } onReleased: sl.done() }
    }
    Text { text: sl.show; color: tok("textSecondary", "#a8a8b3"); font.pixelSize: 13; Layout.preferredWidth: 40; horizontalAlignment: Text.AlignRight }
}
