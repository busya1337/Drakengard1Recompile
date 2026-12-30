import QtQuick
import QtQuick.Controls

Slider {
    id: control
    property real modelValue: from
    property bool selected: false
    property int selectedIndex: -1
    signal commitRequested(real value)

    focusPolicy: Qt.NoFocus
    snapMode: Slider.SnapAlways
    implicitWidth: 240
    implicitHeight: 44

    function syncModelValue() {
        if (!pressed)
            value = modelValue
    }
    onModelValueChanged: syncModelValue()
    onFromChanged: syncModelValue()
    onToChanged: syncModelValue()
    Component.onCompleted: syncModelValue()
    onPressedChanged: {
        if (pressed) {
            const w = Window.window
            if (w) {
                w.focusZone = 1
                w.contentIndex = selectedIndex
            }
        } else {
            const target = Math.max(from, Math.min(to,
                from + Math.round((value - from) / stepSize) * stepSize))
            commitRequested(target)
            value = modelValue
        }
    }
    background: Rectangle {
        x: control.leftPadding
        y: control.topPadding + (control.availableHeight - height) / 2
        width: control.availableWidth
        height: 8
        radius: 4
        color: "#1a1011"
        border.color: control.selected ? "#ffe2a0" : "#806343"
        Rectangle {
            width: control.visualPosition * parent.width
            height: parent.height
            radius: parent.radius
            color: "#94784a"
        }
    }
    handle: Rectangle {
        x: control.leftPadding + control.visualPosition * (control.availableWidth - width)
        y: control.topPadding + (control.availableHeight - height) / 2
        width: 20
        height: 20
        radius: 10
        color: control.enabled ? "#e0c47e" : "#6f665c"
        border.color: control.selected ? "#fff4d2" : "#a98754"
    }
    opacity: enabled ? 1 : 0.45
}
