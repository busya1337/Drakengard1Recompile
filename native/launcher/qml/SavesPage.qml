import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: page
    objectName: "savesPage"

    Flickable {
        anchors.fill: parent
        contentWidth: width
        contentHeight: body.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ColumnLayout {
            id: body
            width: parent.width
            spacing: 10
            Text { text: controller.savesFolderPath; color: "#a99e8e"; font.pixelSize: 11; elide: Text.ElideMiddle; Layout.fillWidth: true }
            Text {
                objectName: "noSavesHint"
                text: controller.saveSlots.length === 1 && !controller.saveSlots[0].exists
                    ? "Сохранений пока нет. Импортируйте образ .ps2 или начните новую игру."
                    : ""
                color: "#a99e8e"; visible: text.length > 0; wrapMode: Text.WordWrap; Layout.fillWidth: true
            }
            Repeater {
                objectName: "saveSlotsRepeater"
                model: controller.saveSlots
                delegate: GPanel {
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    Layout.preferredHeight: 76
                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 8
                        spacing: 10
                        ColumnLayout {
                            spacing: 2
                            Layout.fillWidth: true
                            Text {
                                text: modelData.fileName + " · " + modelData.stateText
                                color: modelData.valid ? "#b9c982" : "#d8cfc0"
                                font.pixelSize: 13
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                            }
                            Text {
                                objectName: "slotDetails-" + modelData.slot
                                text: modelData.progressText +
                                      (modelData.progressText.length > 0 && modelData.detailsText.length > 0 ? " · " : "") +
                                      modelData.detailsText
                                visible: text.length > 0
                                color: "#a99e8e"
                                font.pixelSize: 11
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                            }
                        }
                        GButton {
                            objectName: "selectSlotButton-" + modelData.slot
                            text: modelData.active ? "Активный" : "Сделать активным"
                            enabled: !modelData.active && !controller.gameActive
                            selected: window.focusZone === 1 && window.contentIndex === index
                            onClicked: controller.setActiveSaveSlot(modelData.slot)
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 5
                GButton {
                    objectName: "importPs2Button"
                    text: "Импортировать .ps2"
                    enabled: !controller.gameActive
                    selected: window.focusZone === 1 && window.contentIndex === controller.saveSlots.length
                    onClicked: controller.openBrowser("importPs2", controller.savesFolderPath)
                }
                GButton {
                    objectName: "exportPs2Button"
                    text: "Экспортировать .ps2"
                    enabled: controller.activeSaveSlotValid && !controller.gameActive
                    selected: window.focusZone === 1 && window.contentIndex === controller.saveSlots.length + 1
                    onClicked: controller.openBrowser("exportPs2Folder", controller.savesFolderPath)
                }
                GButton {
                    objectName: "openSavesFolderButton"
                    text: "Открыть папку"
                    selected: window.focusZone === 1 && window.contentIndex === controller.saveSlots.length + 2
                    onClicked: controller.openSavesFolder()
                }
            }
            Text { text: controller.savesMessage; color: "#b9c982"; visible: text.length > 0; wrapMode: Text.WordWrap; Layout.fillWidth: true }
            Text { text: controller.savesError; color: "#d58a81"; visible: text.length > 0; wrapMode: Text.WordWrap; Layout.fillWidth: true }
        }
    }

    Connections {
        target: controller
        function onSavesChanged() {
            const last = controller.saveSlots.length + 2
            if (window.currentPage === "Сохранения" && window.contentIndex > last) window.contentIndex = last
        }
    }
}
