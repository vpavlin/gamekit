// A rounded button that fits the dark palette (the default Basecamp/Qt Basic button is a grey box).
import QtQuick
import QtQuick.Controls

Button {
    id: root
    property bool primary: false
    property bool danger: false
    implicitHeight: 40
    font.pixelSize: 14
    font.bold: primary
    contentItem: Text {
        text: root.text
        font: root.font
        color: !root.enabled ? "#74747f" : (root.primary ? "#ffffff" : (root.danger ? "#ef6f6c" : "#ececf1"))
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        radius: 10
        color: !root.enabled ? "#26262c"
             : (root.primary ? (root.down ? "#d9632a" : "#ff7a3d")
                             : (root.down ? "#2e2e36" : "#1c1c20"))
        border.color: root.primary ? "transparent" : (root.danger ? "#7a3b3b" : "#2e2e36")
        border.width: 1
    }
}
