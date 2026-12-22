import QtQuick
import QtQuick.Window

Item {
    id: control
    property string text: ""
    property bool selected: false
    focus: true
    signal clicked()
    function restoreKeyboardFocus() {
        const w = Window.window
        if (w && w.restoreKeyboardFocus) w.restoreKeyboardFocus()
        else control.forceActiveFocus()
    }
    implicitWidth: Math.max(130, label.implicitWidth + 34)
    implicitHeight: Window.window && Window.window.bigPicture ? 50 : 44
    opacity: enabled ? 1 : 0.48
    Rectangle {
        anchors.fill: parent
        color: control.selected ? "#4b1820" : "#241315"
        border.color: control.selected ? "#f0d99c" : "#806343"
        border.width: control.selected ? 2 : 1
        Rectangle { anchors.fill: parent; anchors.margins: 4; color: "transparent"; border.color: control.selected ? "#94784a" : "#362528"; visible: control.selected }
        Rectangle { width: 7; height: 7; x: 2; y: 2; color: "#c9a45c"; visible: control.selected }
        Rectangle { anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.rightMargin: 2; anchors.bottomMargin: 2; width: 7; height: 7; color: "#c9a45c"; visible: control.selected }
    }
    Text {
        id: label
        anchors.centerIn: parent
        text: control.text
        color: control.selected ? "#fff0c1" : "#d8cfc0"
        font.family: Qt.platform.os === "windows" ? "Georgia" : "DejaVu Serif"
        font.pixelSize: Window.window && Window.window.bigPicture ? 17 : 15
    }
    MouseArea {
        anchors.fill: parent
        enabled: control.enabled
        cursorShape: Qt.PointingHandCursor
        onClicked: { control.restoreKeyboardFocus(); control.clicked() }
    }
}
