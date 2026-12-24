import QtQuick

Rectangle {
    color: "#1a0f10"
    border.color: "#8e7044"
    border.width: 1
    Rectangle {
        anchors.fill: parent
        anchors.margins: 4
        color: "transparent"
        border.color: "#392326"
    }
    Rectangle { x: 0; y: 0; width: 13; height: 2; color: "#c9a45c" }
    Rectangle { x: 0; y: 0; width: 2; height: 13; color: "#c9a45c" }
    Rectangle { anchors.right: parent.right; anchors.bottom: parent.bottom; width: 13; height: 2; color: "#c9a45c" }
    Rectangle { anchors.right: parent.right; anchors.bottom: parent.bottom; width: 2; height: 13; color: "#c9a45c" }
}
