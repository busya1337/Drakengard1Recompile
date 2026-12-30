import QtQuick
import QtQuick.Window

Item {
    id: control
    property string text: ""
    property bool checked: false
    property bool selected: false
    focus: false
    signal clicked()
    implicitWidth: Math.max(120, label.implicitWidth + 48)
    implicitHeight: 38
    opacity: enabled ? 1 : 0.45

    Rectangle {
        anchors.fill: parent
        color: "transparent"
        border.color: control.selected ? "#ffe2a0" : "transparent"
        border.width: 1
        radius: 3
    }
    Row {
        anchors.verticalCenter: parent.verticalCenter
        x: 8
        spacing: 8
        Rectangle {
            width: 18
            height: 18
            radius: 9
            anchors.verticalCenter: parent.verticalCenter
            color: "#2a181b"
            border.color: control.checked ? "#c9a45c" : "#806343"
            border.width: control.selected ? 2 : 1
            Rectangle {
                anchors.centerIn: parent
                width: 8
                height: 8
                radius: 4
                color: "#e0c47e"
                visible: control.checked
            }
        }
        Text {
            id: label
            anchors.verticalCenter: parent.verticalCenter
            text: control.text
            color: control.selected || control.checked ? "#fff4d2" : "#e8decd"
            font.family: Qt.platform.os === "windows" ? "Georgia" : "DejaVu Serif"
            font.pixelSize: Window.window && Window.window.bigPicture ? 16 : 14
        }
    }
    MouseArea {
        anchors.fill: parent
        enabled: control.enabled
        cursorShape: Qt.PointingHandCursor
        onClicked: control.clicked()
    }
}
