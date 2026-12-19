// A dark rounded text field to match the view's palette.
import QtQuick
import QtQuick.Controls

TextField {
    id: root
    color: "#ececf1"
    placeholderTextColor: "#74747f"
    selectionColor: "#ff7a3d"
    selectedTextColor: "#ffffff"
    font.pixelSize: 14
    background: Rectangle {
        radius: 10
        color: "#141a28"
        border.color: root.activeFocus ? "#ff7a3d" : "#2e2e36"
        border.width: 1
    }
}
