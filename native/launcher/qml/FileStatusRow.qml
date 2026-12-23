import QtQuick
import QtQuick.Layouts

GPanel {
    property string fileName: ""
    property string filePath: ""
    property string fileState: "unchecked"
    property string message: ""
    implicitHeight: 58
    color: "#170d0f"
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 10
        Text {
            text: fileState === "ok" ? "✓" : fileState === "checking" ? "…" : "✗"
            color: fileState === "ok" ? "#b9c982" : fileState === "checking" ? "#d9bd76" : "#c47b73"
            font.pixelSize: 18
            Layout.preferredWidth: 18
        }
        Text {
            text: fileName
            color: "#e1d7c6"
            font.pixelSize: 13
            Layout.preferredWidth: 170
            elide: Text.ElideRight
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 1
            Text {
                text: filePath.length ? filePath : fileState === "checking" ? "Проверка…" : message
                color: fileState === "checking" ? "#d9bd76" : "#a99e8e"
                font.pixelSize: 12
                elide: Text.ElideMiddle
                Layout.fillWidth: true
            }
            Text {
                objectName: "fileStatusReason"
                visible: fileState === "checking" || (fileState !== "ok" && message.length > 0 && filePath.length > 0)
                text: fileState === "checking" ? (message.length ? message : "Проверка…") : message
                color: fileState === "checking" ? "#d9bd76" : "#d58a81"
                font.pixelSize: 10
                elide: Text.ElideRight
                Layout.fillWidth: true
            }
        }
    }
}
