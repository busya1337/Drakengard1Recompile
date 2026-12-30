import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

GPanel {
    id: row
    property string fileName: ""
    property string filePath: ""
    property string fileState: "unchecked"
    property string message: ""
    property alias input: pathInput
    property bool editable: false
    property bool selected: false
    signal browse()
    signal pathEdited(string path)
    signal editingChanged(bool editing)
    implicitHeight: 66
    border.color: selected ? "#e0c47e" : "#806343"
    border.width: selected ? 2 : 1
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 9
        Text {
            text: row.fileState === "ok" ? "✓" : row.fileState === "checking" ? "…" : "✗"
            color: row.fileState === "ok" ? "#b9c982" : row.fileState === "checking" ? "#d9bd76" : "#c47b73"
            Layout.preferredWidth: 17
        }
        Text { text: row.fileName; color: "#e1d7c6"; Layout.preferredWidth: 150; elide: Text.ElideRight }
        TextField {
            id: pathInput
            objectName: "filePathInput"
            visible: row.editable
            color: "#d8cfc0"
            selectionColor: "#75404a"
            selectedTextColor: "#fff0c1"
            Layout.fillWidth: true
            background: Rectangle { color: "#100a0b"; border.color: pathInput.activeFocus ? "#e0c47e" : "#594137" }
            Binding { target: pathInput; property: "text"; value: row.filePath; when: !pathInput.activeFocus }
            onEditingFinished: if (text !== row.filePath) row.pathEdited(text)
            onActiveFocusChanged: row.editingChanged(activeFocus)
            Keys.priority: Keys.BeforeItem
            Keys.onReturnPressed: function(event) {
                event.accepted = true
                row.pathEdited(text)
            }
            Keys.onEscapePressed: function(event) {
                event.accepted = true
                pathInput.cancelEdit()
            }
            function cancelEdit() {
                pathInput.text = row.filePath
                pathInput.focus = false
                if (Window.window && Window.window.restoreKeyboardFocus)
                    Window.window.restoreKeyboardFocus()
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Text {
                visible: !row.editable
                text: row.filePath.length ? row.filePath : row.fileState === "checking" ? "Проверка…" : row.message
                color: row.fileState === "checking" ? "#d9bd76" : "#a99e8e"
                elide: Text.ElideMiddle
                Layout.fillWidth: true
            }
            Text {
                objectName: "filePathReason"
                visible: row.fileState === "checking" || (row.fileState !== "ok" && row.message.length > 0)
                text: row.fileState === "checking" ? (row.message.length ? row.message : "Проверка…") : row.message
                color: row.fileState === "checking" ? "#d9bd76" : "#d58a81"
                font.pixelSize: 11
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
        }
        GButton {
            visible: row.editable
            text: "Обзор"
            selected: row.selected
            implicitWidth: 95
            implicitHeight: 38
            onClicked: row.browse()
        }
    }
}
