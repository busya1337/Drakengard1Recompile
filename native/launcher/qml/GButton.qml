import QtQuick
import QtQuick.Window

Item {
    id: control
    property string text: ""
    property bool selected: false
    property bool current: false
    focus: true
    signal clicked()
    function restoreKeyboardFocus() {
        const w = Window.window
        if (w && w.restoreKeyboardFocus) w.restoreKeyboardFocus()
        else control.forceActiveFocus()
    }
    implicitWidth: Math.max(130, label.implicitWidth + 34)
    implicitHeight: Window.window && Window.window.bigPicture ? 50 : 44
    Rectangle {
        anchors.fill: parent
        color: !control.enabled ? "#120c0d" : control.selected ? "#6a1f2b" : control.current ? "#4a1a22" : "#2a181b"
        border.color: !control.enabled ? "#3a3030" : control.selected ? "#ffe2a0" : control.current ? "#c9a45c" : "#a98754"
        border.width: control.enabled && control.selected ? 2 : 1
        Rectangle { anchors.fill: parent; anchors.margins: 4; color: "transparent"; border.color: "#c99f62"; visible: control.enabled && control.selected }
        Rectangle { width: 7; height: 7; x: 2; y: 2; color: "#ffe2a0"; visible: control.enabled && control.selected }
        Rectangle { anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.rightMargin: 2; anchors.bottomMargin: 2; width: 7; height: 7; color: "#ffe2a0"; visible: control.enabled && control.selected }
    }
    Text {
        id: label
        anchors.centerIn: parent
        text: control.text
        color: !control.enabled ? "#6f665c" : control.selected ? "#fff4d2" : control.current ? "#f0d7a0" : "#e8decd"
        font.family: Qt.platform.os === "windows" ? "Georgia" : "DejaVu Serif"
        font.pixelSize: Window.window && Window.window.bigPicture ? 17 : 15
    }
    MouseArea {
        anchors.fill: parent
        enabled: control.enabled
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: { control.restoreKeyboardFocus(); control.clicked() }
    }
}
