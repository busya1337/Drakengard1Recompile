import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: page
    objectName: "savesPage"
    property alias backupNameText: backupName.text
    property int selectedControl: 0
    signal confirmRequested(string action, string backupId, string name)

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
            GPanel {
                Layout.fillWidth: true
                Layout.preferredHeight: 185
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 12
                    spacing: 6
                    Text { text: "Активная карта · " + controller.activeCardName; color: "#e0c47e"; font.pixelSize: 17; font.family: window.serif; elide: Text.ElideMiddle; Layout.fillWidth: true }
                    Text { text: controller.activeCardPath; color: "#a99e8e"; font.pixelSize: 11; elide: Text.ElideMiddle; Layout.fillWidth: true }
                    Text { text: controller.activeCardInfo + (controller.cardInUse ? " · используется игрой" : controller.cardValid ? " · исправна" : ""); color: controller.cardValid ? "#b9c982" : "#d58a81"; font.pixelSize: 12; elide: Text.ElideRight; Layout.fillWidth: true }
                    RowLayout {
                        spacing: 5
                        GButton { objectName:"chooseCardButton"; text:"Выбрать карту"; selected: window.focusZone===1 && window.contentIndex===0; onClicked: controller.openBrowser("card",controller.activeCardPath) }
                        GButton { objectName:"newCardButton"; text:"Новая карта"; selected: window.focusZone===1 && window.contentIndex===1; enabled: !controller.gameActive && !controller.cardInUse; onClicked: controller.createNewCard() }
                        GButton { objectName:"openSavesFolderButton"; text:"Открыть папку"; selected: window.focusZone===1 && window.contentIndex===2; onClicked: controller.openSavesFolder() }
                    }
                    RowLayout {
                        spacing: 6
                        TextField {
                            id: backupName
                            objectName:"backupNameInput"
                            text:"Ручная копия"
                            placeholderText:"Имя копии"
                            Layout.fillWidth:true
                            implicitHeight:34
                            color:"#efe6d3"
                            selectionColor:"#75404a"
                            selectedTextColor:"#fff0c1"
                            background:Rectangle { color:"#100a0b"; border.color:backupName.activeFocus?"#e0c47e":"#806343"; border.width:backupName.activeFocus?2:1 }
                            onActiveFocusChanged: window.nameEditing=activeFocus
                            Keys.priority: Keys.BeforeItem
                            Keys.onPressed: function(event) {
                                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Escape) {
                                    window.restoreKeyboardFocus()
                                    event.accepted = true
                                }
                            }
                        }
                        GButton { objectName:"createBackupButton"; text:"Создать копию"; selected: window.focusZone===1 && window.contentIndex===3; enabled: controller.cardValid && !controller.gameActive && !controller.cardInUse; onClicked: window.createManualBackupFromField() }
                    }
                }
            }
            Text { text: controller.savesMessage; color:"#b9c982"; visible:text.length>0; wrapMode:Text.WordWrap; Layout.fillWidth:true }
            Text { text: controller.savesError; color:"#d58a81"; visible:text.length>0; wrapMode:Text.WordWrap; Layout.fillWidth:true }
            Text { text: "Резервные копии"; color:"#e0c47e"; font.family:window.serif; font.pixelSize:17 }
            Text { text: controller.backupWarnings.join("\n"); color:"#d58a81"; visible:controller.backupWarnings.length>0; wrapMode:Text.WordWrap; Layout.fillWidth:true }
            ListView {
                id: backupsList
                objectName:"backupsList"
                Layout.fillWidth:true
                Layout.preferredHeight: Math.min(230, Math.max(70, count * 68))
                clip:true
                model:controller.backupEntries
                interactive:count>3
                spacing:4
                delegate:GPanel {
                    required property var modelData
                    required property int index
                    width:ListView.view.width
                    height:64
                    ColumnLayout {
                        anchors.fill:parent; anchors.margins:6; spacing:2
                        RowLayout {
                            Layout.fillWidth:true
                            Text { text:modelData.dateText+" · "+modelData.name; color:"#e5d6b7"; font.pixelSize:12; elide:Text.ElideRight; Layout.fillWidth:true }
                            Text { text:modelData.manual?"вручную":"авто"; color:"#c9a45c"; font.pixelSize:10 }
                            Text { text:modelData.validCard?"":"повреждена"; color:"#d58a81"; font.pixelSize:10 }
                        }
                        RowLayout {
                            Layout.fillWidth:true
                            Text { text:modelData.reasonLabel+" · "+modelData.sizeText; color:"#a99e8e"; font.pixelSize:10; Layout.fillWidth:true }
                            GButton { objectName:"restoreBackup-"+index; text:"Восстановить"; implicitHeight:29; enabled:!controller.gameActive&&!controller.cardInUse&&modelData.validCard; selected:window.focusZone===1&&window.contentIndex===7+index*2; onClicked:page.confirmRequested("restore",modelData.id,"") }
                            GButton { objectName:"deleteBackup-"+index; text:"Удалить"; implicitHeight:29; enabled:!controller.gameActive&&!controller.cardInUse; selected:window.focusZone===1&&window.contentIndex===8+index*2; onClicked:page.confirmRequested("delete",modelData.id,"") }
                        }
                    }
                }
                Connections {
                    target:window
                    function onContentIndexChanged() {
                        const i=Math.floor((window.contentIndex-7)/2)
                        if(i>=0&&i<backupsList.count) backupsList.positionViewAtIndex(i,ListView.Contain)
                    }
                }
            }
            Text { text:"Импорт и экспорт"; color:"#e0c47e"; font.family:window.serif; font.pixelSize:17 }
            RowLayout {
                Layout.fillWidth:true; spacing:5
                GButton { objectName:"importCardFileButton"; text:"Импортировать файл"; selected:window.focusZone===1&&window.contentIndex===4; enabled:!controller.gameActive&&!controller.cardInUse; onClicked:controller.openBrowser("cardImportFile",controller.savesFolderPath) }
                GButton { objectName:"importCardFolderButton"; text:"Импортировать из папки"; selected:window.focusZone===1&&window.contentIndex===5; enabled:!controller.gameActive&&!controller.cardInUse; onClicked:controller.openBrowser("cardImportFolder",controller.savesFolderPath) }
                GButton { objectName:"exportCardFolderButton"; text:"Экспортировать в папку"; selected:window.focusZone===1&&window.contentIndex===6; enabled:controller.cardValid&&!controller.gameActive&&!controller.cardInUse; onClicked:controller.openBrowser("cardExportFolder",controller.savesFolderPath) }
            }
            Text { text:"Перед импортом и восстановлением текущая карта автоматически копируется. Импорт папки ищет .ps2 и .mcd."; color:"#a99e8e"; font.pixelSize:11; wrapMode:Text.WordWrap; Layout.fillWidth:true }
        }
    }

    Connections {
        target: controller
        function onSavesChanged() {
            const maxIndex = 6 + controller.backupEntries.length * 2
            if (window.currentPage === "Сохранения" && window.contentIndex > maxIndex) window.contentIndex = maxIndex
        }
    }
}
