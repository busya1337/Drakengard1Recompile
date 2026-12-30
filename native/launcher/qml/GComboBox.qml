import QtQuick
import QtQuick.Controls
import QtQuick.Window

Item {
    id: control
    property var options: []
    property int currentIndex: 0
    property string placeholderText: ""
    property bool selected: false
    property bool menuOpen: false
    property int highlightedIndex: Math.max(0, Math.min(options.length - 1, currentIndex))
    signal clicked()
    signal activated(int index)

    function openMenu() {
        if (!enabled || options.length === 0) return
        highlightedIndex = Math.max(0, Math.min(options.length - 1, currentIndex))
        menuOpen = true
    }
    function closeMenu() { menuOpen = false }
    function toggleMenu() { if (menuOpen) closeMenu(); else openMenu() }
    function moveHighlight(delta) {
        if (!menuOpen || options.length === 0) return
        highlightedIndex = (highlightedIndex + delta + options.length) % options.length
    }
    function selectIndex(index) {
        if (index < 0 || index >= options.length) return
        highlightedIndex = index
        menuOpen = false
        activated(index)
    }
    function acceptHighlight() {
        if (!menuOpen) return
        selectIndex(highlightedIndex)
    }

    implicitWidth: 190
    implicitHeight: 38
    opacity: enabled ? 1 : 0.45
    z: menuOpen ? 10 : 0

    Rectangle {
        anchors.fill: parent
        color: !control.enabled ? "#120c0d" : control.selected ? "#6a1f2b" : "#2a181b"
        border.color: !control.enabled ? "#3a3030" : control.selected ? "#ffe2a0" : control.menuOpen ? "#c9a45c" : "#a98754"
        border.width: control.enabled && control.selected ? 2 : 1
        Rectangle {
            anchors.fill: parent
            anchors.margins: 4
            color: "transparent"
            border.color: "#c99f62"
            visible: control.enabled && control.selected
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.leftMargin: 12
            anchors.right: chevron.left
            anchors.rightMargin: 8
            text: control.currentIndex >= 0 && control.currentIndex < control.options.length
                  ? control.options[control.currentIndex] : control.placeholderText
            color: !control.enabled ? "#6f665c" : control.selected ? "#fff4d2" : "#e8decd"
            font.family: Qt.platform.os === "windows" ? "Georgia" : "DejaVu Serif"
            font.pixelSize: Window.window && Window.window.bigPicture ? 17 : 15
            elide: Text.ElideRight
        }
        Text {
            id: chevron
            anchors.right: parent.right
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            text: control.menuOpen ? "▴" : "▾"
            color: control.enabled ? "#c9a45c" : "#6f665c"
            font.pixelSize: 12
        }
    }
    MouseArea {
        anchors.fill: parent
        enabled: control.enabled
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            control.clicked()
            control.toggleMenu()
        }
    }

    Popup {
        id: popup
        parent: control
        x: 0
        y: control.height + 4
        width: control.width
        padding: 4
        visible: control.menuOpen
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        onClosed: {
            if (control.menuOpen)
                control.menuOpen = false
        }
        background: Rectangle {
            color: "#1a0f10"
            border.color: "#8e7044"
            border.width: 1
            Rectangle {
                anchors.fill: parent
                anchors.margins: 3
                color: "transparent"
                border.color: "#392326"
            }
        }
        contentItem: Column {
            spacing: 2
            Repeater {
                model: control.options
                delegate: Rectangle {
                    required property string modelData
                    required property int index
                    width: popup.availableWidth
                    height: 34
                    color: index === control.highlightedIndex ? "#6a1f2b"
                         : index === control.currentIndex ? "#4a1a22" : "transparent"
                    border.color: index === control.highlightedIndex ? "#ffe2a0" : "#392326"
                    border.width: 1
                    Text {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        verticalAlignment: Text.AlignVCenter
                        text: modelData
                        color: index === control.highlightedIndex ? "#fff4d2" : "#e8decd"
                        font.family: Qt.platform.os === "windows" ? "Georgia" : "DejaVu Serif"
                        font.pixelSize: 14
                        elide: Text.ElideRight
                    }
                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onEntered: control.highlightedIndex = index
                        onClicked: control.selectIndex(index)
                    }
                }
            }
        }
    }
}
