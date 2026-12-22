// A named switch, for RtShell's settings.
import QtQuick
import QtQuick.Layouts
import Logos.Theme

RowLayout {
    function tok(k, other) { const p = typeof Theme !== "undefined" ? Theme.palette : null; return p && p[k] !== undefined ? p[k] : other }
    id: tg; property string name: ""; property bool on: false; signal flipped()
    spacing: 10
    Text { text: tg.name; color: tok("text", "#ececf1"); font.pixelSize: 14; Layout.preferredWidth: 110 }
    Rectangle { width: 46; height: 26; radius: 13; color: tg.on ? tok("primary", "#ff7a3d") : tok("surfaceRaised", "#26262c"); border.color: activeFocus ? tok("text", "#ececf1") : tok("borderHairline", "#2e2e36"); border.width: activeFocus ? 2 : 1; activeFocusOnTab: true; Accessible.role: Accessible.CheckBox; Accessible.name: tg.name; Accessible.checked: tg.on; Keys.onSpacePressed: tg.flipped(); Keys.onReturnPressed: tg.flipped(); Rectangle { width: 20; height: 20; radius: 10; y: 3; x: tg.on ? 23 : 3; color: "white" } MouseArea { anchors.fill: parent; anchors.margins: -8; cursorShape: Qt.PointingHandCursor; onClicked: tg.flipped() } }
}
