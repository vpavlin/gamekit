// One of a few choices, side by side: on, or not.
import QtQuick
import QtQuick.Layouts
import Logos.Theme

Rectangle {
    function tok(k, other) { const p = typeof Theme !== "undefined" ? Theme.palette : null; return p && p[k] !== undefined ? p[k] : other }
    id: chip; property string text: ""; property bool on: false; signal clicked()
    implicitWidth: chipText.implicitWidth + 24; implicitHeight: 32; radius: 16; color: on ? tok("surfaceRaised", "#26262c") : "transparent"; border.color: activeFocus ? tok("text", "#ececf1") : on ? tok("primary", "#ff7a3d") : tok("borderHairline", "#2e2e36"); border.width: activeFocus ? 2 : 1
    activeFocusOnTab: true; Accessible.role: Accessible.RadioButton; Accessible.name: text; Accessible.checked: on
    Keys.onSpacePressed: chip.clicked(); Keys.onReturnPressed: chip.clicked()
    Text { id: chipText; anchors.centerIn: parent; text: chip.text; color: chip.on ? tok("text", "#ececf1") : tok("textSecondary", "#a8a8b3"); font.pixelSize: 13 }
    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: chip.clicked() }
}
