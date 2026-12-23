import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: window
    objectName: "launcherWindow"
    width: 1280
    height: 800
    minimumWidth: 1120
    minimumHeight: 700
    visible: true
    title: "Drakengard Launcher"
    color: "#0b0708"

    property string currentPage: "Главная"
    property int focusZone: 0
    property int navIndex: 0
    property int contentIndex: 0
    property int wizardStep: 0
    property int wizardControlIndex: 0
    property bool wizardOpen: controller.configValid && !controller.ready && !controller.busy
    property bool initialSetupChecked: false
    property bool pathEditing: false
    property bool nameEditing: false
    property bool confirmOpen: false
    property string confirmAction: ""
    property string confirmBackupId: ""
    property int confirmIndex: 0
    property bool suppressNextKey: false
    property bool committingInlinePath: false
    property bool bigPicture: false
    property int normalWidth: 1280
    property int normalHeight: 800
    readonly property bool controlsTab: currentPage === "Управление"
    readonly property var pages: ["Главная", "Файлы игры", "Управление", "Графика", "Звук", "Сохранения", "Модификации", "О проекте"]
    readonly property string serif: Qt.platform.os === "windows" ? "Georgia" : "DejaVu Serif"

    function pageControls() {
        if (currentPage === "Главная" && !controller.configValid)
            return []
        if (currentPage === "Главная")
            return [{label: controller.ready ? "Играть" : "Настроить файлы", enabled: true}]
        if (currentPage === "Файлы игры" && controller.configValid)
            return [
                {label: "Обзор ISO", enabled: true}, {label: "Обзор BIOS", enabled: true},
                {label: "Обзор MEC", enabled: true}, {label: "Проверить", enabled: true},
                {label: "Сохранить", enabled: controller.ready && controller.dirty}
            ]
        if (currentPage === "Управление") {
            const list = [
                {label:"Предыдущий профиль", kind:"profile-prev", enabled:controller.controlProfiles.length > 1},
                {label:"Следующий профиль", kind:"profile-next", enabled:controller.controlProfiles.length > 1},
                {label:"Новый профиль", kind:"profile-new", enabled:true},
                {label:"Удалить профиль", kind:"profile-delete", enabled:controller.activeControlProfile !== "default"},
                {label:"Устройство −", kind:"device-down", enabled:controller.controlDevice > 0},
                {label:"Устройство +", kind:"device-up", enabled:controller.controlDevice < 3},
                {label:"Сбросить", kind:"reset", enabled:true},
                {label:"Сохранить", kind:"save", enabled:controller.controlsDirty && controller.controlConflicts.length === 0 && !controller.gameActive}
            ]
            for (let i=0; i<controller.controlBindings.length; ++i) {
                const row = controller.controlBindings[i]
                list.push({label:row.label+" · клавиатура", kind:"capture", id:row.id, capture:"key", enabled:true})
                list.push({label:row.label+" · геймпад", kind:"capture", id:row.id, capture:"pad", enabled:true})
            }
            for (let i=0; i<controller.controlAxes.length; ++i) {
                list.push({label:"Мёртвая зона −", kind:"deadzone", axis:i, up:false, enabled:true})
                list.push({label:"Мёртвая зона +", kind:"deadzone", axis:i, up:true, enabled:true})
                list.push({label:"Чувствительность −", kind:"sensitivity", axis:i, up:false, enabled:true})
                list.push({label:"Чувствительность +", kind:"sensitivity", axis:i, up:true, enabled:true})
                list.push({label:"Инверсия", kind:"invert", axis:i, enabled:true})
            }
            return list
        }
        if (currentPage === "Звук")
            return [{label:"Тише", kind:"volume-down", enabled:!controller.gameActive},
                    {label:"Громче", kind:"volume-up", enabled:!controller.gameActive},
                    {label:controller.muted ? "Включить звук" : "Выключить звук", kind:"mute", enabled:!controller.gameActive}]
        if (currentPage === "Сохранения") {
            const allowed = !controller.gameActive && !controller.cardInUse
            const list = [
                {label:"Выбрать карту",kind:"save-card",enabled:true},
                {label:"Новая карта",kind:"new-card",enabled:allowed},
                {label:"Открыть папку",kind:"open-saves",enabled:true},
                {label:"Создать копию",kind:"manual-backup",enabled:allowed&&controller.cardValid},
                {label:"Импортировать файл",kind:"import-file",enabled:allowed},
                {label:"Импортировать из папки",kind:"import-folder",enabled:allowed},
                {label:"Экспортировать в папку",kind:"export-folder",enabled:allowed&&controller.cardValid}
            ]
            for(let i=0;i<controller.backupEntries.length;++i) {
                const entry=controller.backupEntries[i]
                list.push({label:"Восстановить · "+entry.name,kind:"restore",id:entry.id,enabled:allowed&&entry.validCard})
                list.push({label:"Удалить · "+entry.name,kind:"delete",id:entry.id,enabled:allowed})
            }
            return list
        }
        return []
    }
    function wizardControls() {
        if (wizardStep === 0)
            return [{label: "Выбрать ISO", enabled: true},
                    {label: "Далее", enabled: fileState(0) === "ok"}]
        if (wizardStep === 1)
            return [{label: "Выбрать BIOS", enabled: true},
                    {label: "Выбрать MEC", enabled: true},
                    {label: "Назад", enabled: true},
                    {label: "Далее", enabled: fileState(1) === "ok" && fileState(2) === "ok"}]
        return [{label: "Назад", enabled: true}, {label: "Готово", enabled: controller.ready}]
    }
    function fileState(index) {
        return index < controller.files.length ? controller.files[index].state : "missing"
    }
    function firstEnabled(list, start, delta) {
        if (!list.length) return 0
        let next = start
        for (let i = 0; i < list.length; ++i) {
            next = (next + delta + list.length) % list.length
            if (list[next].enabled) return next
        }
        return start
    }
    function activateSidebar() {
        currentPage = pages[navIndex]
        focusZone = 1
        contentIndex = 0
        if (currentPage === "Сохранения") controller.refreshSaves()
    }
    onCurrentPageChanged: if (currentPage === "Сохранения") controller.refreshSaves()
    function setBigPicture(on) {
        if (bigPicture === on) return
        if (on) {
            normalWidth = width; normalHeight = height; bigPicture = true; showFullScreen()
        } else {
            bigPicture = false; showNormal(); width = normalWidth; height = normalHeight
        }
    }
    function saveUiState() {
        controller.saveUiGeometry(bigPicture ? normalWidth : width, bigPicture ? normalHeight : height)
    }
    function activateControl(index) {
        const controls = pageControls()
        if (index < 0 || index >= controls.length || !controls[index].enabled) return
        const item = controls[index]
        if (item.kind === "profile-prev" || item.kind === "profile-next") {
            const at = controller.controlProfiles.indexOf(controller.activeControlProfile)
            const delta = item.kind === "profile-prev" ? -1 : 1
            controller.selectControlProfile(controller.controlProfiles[(at + delta + controller.controlProfiles.length) % controller.controlProfiles.length])
        } else if (item.kind === "profile-new") controller.createControlProfile()
        else if (item.kind === "profile-delete") controller.deleteControlProfile(controller.activeControlProfile)
        else if (item.kind === "device-down") controller.setControlDevice(controller.controlDevice - 1)
        else if (item.kind === "device-up") controller.setControlDevice(controller.controlDevice + 1)
        else if (item.kind === "reset") controller.resetControlProfile()
        else if (item.kind === "save") controller.saveControls()
        else if (item.kind === "capture") controller.startCapture(item.id, item.capture)
        else if (item.kind === "deadzone") controller.adjustAxisDeadzone(item.axis, item.up)
        else if (item.kind === "sensitivity") controller.adjustAxisSensitivity(item.axis, item.up)
        else if (item.kind === "invert") {
            const axis = controller.controlAxes[item.axis]
            controller.setAxisInvert(item.axis, !axis.invert)
        } else if (item.kind === "volume-down") controller.setVolume(controller.volume - 5)
        else if (item.kind === "volume-up") controller.setVolume(controller.volume + 5)
        else if (item.kind === "mute") controller.setMuted(!controller.muted)
        else if (item.kind === "save-card") controller.openBrowser("card",controller.activeCardPath)
        else if (item.kind === "new-card") controller.createNewCard()
        else if (item.kind === "open-saves") controller.openSavesFolder()
        else if (item.kind === "manual-backup") createManualBackupFromField()
        else if (item.kind === "import-file") controller.openBrowser("cardImportFile",controller.savesFolderPath)
        else if (item.kind === "import-folder") controller.openBrowser("cardImportFolder",controller.savesFolderPath)
        else if (item.kind === "export-folder") controller.openBrowser("cardExportFolder",controller.savesFolderPath)
        else if (item.kind === "restore" || item.kind === "delete") {
            confirmAction=item.kind; confirmBackupId=item.id; confirmIndex=0; confirmOpen=true
        }
    }
    function openSetupWizard() {
        if (controller.gameActive) return
        wizardStep = 0
        wizardControlIndex = 0
        wizardOpen = true
    }
    function closeSetupWizard() {
        wizardOpen = false
    }
    function restoreKeyboardFocus() {
        for (let i = 0; i < filePathsRepeater.count; ++i) {
            const item = filePathsRepeater.itemAt(i)
            if (item && item.input && item.input.activeFocus && item.input.text !== item.filePath) {
                if (i === 0) controller.setIsoPath(item.input.text)
                else if (i === 1) controller.setBiosPath(item.input.text)
                else if (i === 2) controller.setMecPath(item.input.text)
                item.input.text = i === 0 ? controller.isoPath : i === 1 ? controller.biosPath : controller.mecPath
            }
        }
        pathEditing = false
        nameEditing = false
        mainColumn.forceActiveFocus()
    }
    function createManualBackupFromField() {
        restoreKeyboardFocus()
        controller.createManualBackup(savesPage.backupNameText)
    }
    function activateMainControl(index) {
        const controls = pageControls()
        if (index < 0 || index >= controls.length || !controls[index].enabled) return
        if (currentPage === "Главная") {
            if (controller.ready) controller.launchGame()
            else openSetupWizard()
        } else if (currentPage === "Файлы игры") {
            if (index < 3) controller.openBrowser(["iso", "bios", "mec"][index], [controller.isoPath, controller.biosPath, controller.mecPath][index])
            else if (index === 3) controller.verifyNow()
            else controller.saveConfig()
        }
    }
    function activateWizardControl(index) {
        const controls = wizardControls()
        if (index < 0 || index >= controls.length || !controls[index].enabled) return
        if (wizardStep === 0) {
            if (index === 0) controller.openBrowser("iso", controller.isoPath)
            else { wizardStep = 1; wizardControlIndex = 0 }
        } else if (wizardStep === 1) {
            if (index === 0) controller.openBrowser("bios", controller.biosPath)
            else if (index === 1) controller.openBrowser("mec", controller.mecPath)
            else if (index === 2) { wizardStep = 0; wizardControlIndex = 0 }
            else { wizardStep = 2; wizardControlIndex = 0 }
        } else if (index === 0) { wizardStep = 1; wizardControlIndex = 0 }
        else if (controller.ready && (!controller.dirty || controller.saveConfig())) closeSetupWizard()
    }
    function handleGamepadAction(action) {
        if (controller.gameActive) return
        if (confirmOpen) {
            if (action===0||action===2) confirmIndex=0
            else if (action===1||action===3) confirmIndex=1
            else if (action===4) {
                if(confirmIndex===0) {
                    if(confirmAction==="restore") controller.restoreBackup(confirmBackupId)
                    else controller.deleteBackup(confirmBackupId)
                }
                confirmOpen=false
            } else if(action===5) confirmOpen=false
            return
        }
        if (controller.capturing) {
            if (controller.captureKind === "key" && action === 5) controller.cancelCapture()
            return
        }
        if (pathEditing) {
            restoreKeyboardFocus()
        }
        if (nameEditing) restoreKeyboardFocus()
        if (controller.browserOpen) {
            if (action === 0) browserList.currentIndex = browserList.currentIndex <= 0 ? 0 : browserList.currentIndex - 1
            else if (action === 1) browserList.currentIndex = Math.min(controller.browserEntries.length - 1, browserList.currentIndex + 1)
            else if (action === 2) controller.browserUp()
            else if (action === 4) controller.browserEnter(browserList.currentIndex)
            else if (action === 3 && (controller.browserMode==="cardImportFolder"||controller.browserMode==="cardExportFolder")) controller.browserChooseFolder()
            else if (action === 5) controller.browserCancel()
            return
        }
        if (wizardOpen) {
            const controls = wizardControls()
            if (action === 0) wizardControlIndex = firstEnabled(controls, wizardControlIndex, -1)
            else if (action === 1) wizardControlIndex = firstEnabled(controls, wizardControlIndex, 1)
            else if (action === 4) activateWizardControl(wizardControlIndex)
            else if (action === 5) {
                if (wizardStep > 0) wizardStep--
                else closeSetupWizard()
                wizardControlIndex = 0
            }
            return
        }
        if (action === 6) { setBigPicture(!bigPicture); return }
        const controls = pageControls()
        if (focusZone === 0) {
            if (action === 0) navIndex = (navIndex + pages.length - 1) % pages.length
            else if (action === 1) navIndex = (navIndex + 1) % pages.length
            else if (action === 3 || action === 4) activateSidebar()
            return
        }
        if (action === 2 || action === 5) focusZone = 0
        else if (action === 0) contentIndex = firstEnabled(controls, contentIndex, -1)
        else if (action === 1) contentIndex = firstEnabled(controls, contentIndex, 1)
        else if (action === 4 && controls.length) {
            if (currentPage === "Управление" || currentPage === "Звук" || currentPage === "Сохранения") activateControl(contentIndex)
            else activateMainControl(contentIndex)
        }
    }

    Component.onCompleted: {
        const size = controller.loadUiGeometry()
        width = Math.max(minimumWidth, size[0])
        height = Math.max(minimumHeight, size[1])
        if (controller.configValid && !controller.busy) {
            initialSetupChecked = true
            if (!controller.ready) openSetupWizard()
        }
    }
    onClosing: function(close) {
        if (controller.gameActive) {
            close.accepted = false
            window.showMinimized()
            return
        }
        window.saveUiState()
    }
    Shortcut {
        sequence: "F11"
        context: Qt.ApplicationShortcut
        enabled: !controller.gameActive && !controller.capturing && !controller.browserOpen && !window.wizardOpen
        onActivated: window.setBigPicture(!window.bigPicture)
    }
    Connections {
        target: controller
        function onGamepadAction(action) { window.handleGamepadAction(action) }
        function onSavesChanged() {
            const controls = window.pageControls()
            if (window.currentPage==="Сохранения" && controls.length &&
                    (window.contentIndex>=controls.length || !controls[window.contentIndex].enabled))
                window.contentIndex=window.firstEnabled(controls,window.contentIndex,1)
        }
        function onVerificationChanged() {
            const controls = window.pageControls()
            if (window.focusZone === 1 && window.currentPage === "Файлы игры" && controls.length &&
                    (window.contentIndex >= controls.length || !controls[window.contentIndex].enabled))
                window.contentIndex = window.firstEnabled(controls, window.contentIndex, 1)
            if (!window.initialSetupChecked && !controller.busy) {
                window.initialSetupChecked = true
                if (controller.configValid && !controller.ready) window.openSetupWizard()
            }
        }
        function onGameStarted() { window.showMinimized() }
        function onGameFinished(exitCode, crashed) {
            if (window.bigPicture) window.showFullScreen()
            else window.showNormal()
            window.requestActivate()
        }
        function onGameFailed(message) {
            if (window.bigPicture) window.showFullScreen()
            else window.showNormal()
        }
    }

    ColumnLayout {
        id: mainColumn
        objectName: "mainColumn"
        focus: true
        Keys.priority: Keys.AfterItem
        Keys.onPressed: function(event) {
            if (window.suppressNextKey) { window.suppressNextKey = false; event.accepted = true; return }
            if (controller.capturing) {
                if (controller.captureKind === "key") controller.captureKey(event.key)
                else if (event.key === Qt.Key_Escape) controller.cancelCapture()
                event.accepted = true
                return
            }
            if (window.pathEditing) { event.accepted = true; return }
            if (window.nameEditing) { event.accepted = true; return }
            if (event.key === Qt.Key_Up) window.handleGamepadAction(0)
            else if (event.key === Qt.Key_Down) window.handleGamepadAction(1)
            else if (event.key === Qt.Key_Left) window.handleGamepadAction(2)
            else if (event.key === Qt.Key_Right) window.handleGamepadAction(3)
            else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) window.handleGamepadAction(4)
            else if (event.key === Qt.Key_Escape) window.handleGamepadAction(5)
            else return
            event.accepted = true
        }
        anchors.fill: parent
        spacing: 0
        RowLayout {
            objectName: "mainInteractive"
            enabled: !(window.wizardOpen || window.confirmOpen || controller.browserOpen || controller.capturing || controller.gameActive)
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            GPanel {
                Layout.preferredWidth: window.bigPicture ? 300 : 260
                Layout.fillHeight: true
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 20
                    spacing: 9
                    Text {
                        text: "DRAKENGARD"
                        color: "#c9a45c"
                        font.family: window.serif
                        font.pixelSize: window.bigPicture ? 28 : 24
                        font.letterSpacing: 2
                        Layout.bottomMargin: 17
                    }
                    Repeater {
                        model: window.pages
                        delegate: GButton {
                            required property string modelData
                            required property int index
                            Layout.fillWidth: true
                            text: modelData
                            selected: window.navIndex === index && window.focusZone === 0
                            onClicked: { window.navIndex = index; window.activateSidebar() }
                        }
                    }
                    Item { Layout.fillHeight: true }
                    Text { text: "ЭКСПЕРИМЕНТАЛЬНАЯ СБОРКА"; color: "#827666"; font.pixelSize: 10 }
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#0b0708"
                gradient: Gradient {
                    GradientStop { position: 0; color: "#130b0d" }
                    GradientStop { position: 1; color: "#080607" }
                }
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 32
                    spacing: 17
                    Text {
                        text: window.currentPage
                        color: "#e0c47e"
                        font.family: window.serif
                        font.pixelSize: window.bigPicture ? 34 : 29
                    }
                    Rectangle { Layout.fillWidth: true; height: 1; color: "#94784a" }
                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 13
                            visible: !controller.configValid && window.currentPage !== "Сохранения"
                            Text {
                                objectName: "configErrorText"
                                text: "Установка неполная\n\n" + controller.configError + "\n\nПроверьте config/Drakengard.ini рядом с файлами игры."
                                color: "#d8cfc0"
                                font.family: window.serif
                                font.pixelSize: 18
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                        }
                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 13
                            visible: controller.configValid && window.currentPage === "Главная"
                            Text {
                                text: controller.ready ? "Профиль PAL RU SLES-52322 1.01 готов к запуску."
                                                       : controller.busy ? "Проверка файлов…" : "Требуется настройка файлов игры."
                                color: controller.ready ? "#b9c982" : "#d8cfc0"
                                font.family: window.serif
                                font.pixelSize: 19
                            }
                            Text {
                                visible: controller.statusMessage.length > 0 || controller.launchError.length > 0
                                text: controller.launchError.length ? controller.launchError : controller.statusMessage
                                color: "#d8cfc0"
                                wrapMode: Text.WordWrap
                            }
                            Repeater {
                                model: controller.files
                                delegate: FileStatusRow {
                                                    required property var modelData
                                                    required property int index
                                    objectName: "fileStatusRow-" + index
                                    Layout.fillWidth: true
                                    fileName: modelData.name
                                    filePath: modelData.path
                                    fileState: modelData.state
                                    message: modelData.message
                                    visible: window.currentPage === "Главная"
                                }
                            }
                            GButton {
                                visible: controller.configValid && !controller.ready
                                text: "Настроить файлы"
                                selected: window.focusZone === 1 && window.currentPage === "Главная" && window.contentIndex === 0
                                onClicked: window.activateMainControl(0)
                            }
                        }
                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 10
                            visible: controller.configValid && window.currentPage === "Файлы игры"
                            Repeater {
                                id: filePathsRepeater
                                objectName: "filePathsRepeater"
                                model: controller.files
                                delegate: FilePathRow {
                                    required property var modelData
                                    required property int index
                                    objectName: "filePathRow-" + index
                                    Layout.fillWidth: true
                                    fileName: modelData.name
                                    filePath: modelData.path
                                    fileState: modelData.state
                                    message: modelData.message
                                    editable: index < 3
                                    selected: window.focusZone === 1 && window.contentIndex === index
                                    onBrowse: controller.openBrowser(["iso", "bios", "mec"][index], modelData.path)
                                    onEditingChanged: function(editing) { window.pathEditing = editing }
                                    onPathEdited: function(path) {
                                        const wasCommitting = window.committingInlinePath
                                        window.suppressNextKey = true
                                        window.committingInlinePath = true
                                        if (index === 0) controller.setIsoPath(path)
                                        else if (index === 1) controller.setBiosPath(path)
                                        else if (index === 2) controller.setMecPath(path)
                                        input.text = filePath
                                        window.committingInlinePath = wasCommitting
                                        if (!wasCommitting) window.restoreKeyboardFocus()
                                    }
                                }
                            }
                            RowLayout {
                                Layout.topMargin: 6
                                GButton {
                                    objectName: "verifyButton"
                                    text: "Проверить"
                                    selected: window.focusZone === 1 && window.contentIndex === 3
                                    onClicked: controller.verifyNow()
                                }
                                GButton {
                                    text: "Сохранить"
                                    enabled: controller.ready && controller.dirty
                                    selected: window.focusZone === 1 && window.contentIndex === 4
                                    onClicked: controller.saveConfig()
                                }
                            }
                            Text { text: "Другие языки — в будущих обновлениях"; color: "#a99e8e"; font.pixelSize: 13 }
                            GButton { text: "Язык: Русский"; enabled: false; selected: false }
                        }
                        ColumnLayout {
                            anchors.fill: parent
                            visible: controller.configValid && window.currentPage === "Управление"
                            spacing: 8
                            Text { text: "Профиль " + controller.activeControlProfile + " · устройство " + (controller.controlDevice + 1); color: "#e0c47e"; font.pixelSize: 16 }
                            RowLayout {
                                Layout.fillWidth: true; spacing: 5
                                Repeater {
                                    model: [
                                        {text:"‹", enabled:controller.controlProfiles.length > 1},
                                        {text:"›", enabled:controller.controlProfiles.length > 1},
                                        {text:"Новый", enabled:true},
                                        {text:"Удалить", enabled:controller.activeControlProfile !== "default"},
                                        {text:"Устр. −", enabled:controller.controlDevice > 0},
                                        {text:"Устр. +", enabled:controller.controlDevice < 3}
                                    ]
                                    delegate: GButton {
                                        required property var modelData
                                        required property int index
                                        text:modelData.text; enabled:modelData.enabled
                                        selected:window.focusZone===1&&window.contentIndex===index
                                        implicitWidth:index===3?88:70; implicitHeight:38
                                        onClicked:{window.focusZone=1;window.contentIndex=index;window.activateControl(index)}
                                    }
                                }
                            }
                            RowLayout {
                                GButton { text:"Сбросить раскладку"; selected:window.focusZone===1&&window.contentIndex===6; implicitWidth:190; onClicked:{window.focusZone=1;window.contentIndex=6;controller.resetControlProfile()} }
                                GButton { text:"Сохранить"; enabled:controller.controlsDirty&&controller.controlConflicts.length===0&&!controller.gameActive; selected:window.focusZone===1&&window.contentIndex===7; implicitWidth:120; onClicked:{window.focusZone=1;window.contentIndex=7;controller.saveControls()} }
                                Item { Layout.fillWidth:true }
                            }
                            Text {
                                visible: controller.controlsError.length > 0 || controller.controlConflicts.length > 0
                                text: controller.controlsError.length ? controller.controlsError : "Конфликты: " + controller.controlConflicts.join("; ")
                                color: "#d58a81"; wrapMode: Text.WordWrap; Layout.fillWidth: true
                            }
                            Flickable {
                                id: controlsScroll
                                objectName: "controlsScroll"
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                contentWidth: width
                                contentHeight: controlContent.implicitHeight
                                boundsBehavior: Flickable.StopAtBounds
                                function revealControls() {
                                    contentY = window.contentIndex >= 56 ? Math.max(0, contentHeight - height) : 0
                                }
                                ColumnLayout {
                                    id: controlContent
                                    width: controlsScroll.width
                                    spacing: 12
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 14
                                        ColumnLayout {
                                            Layout.fillWidth: true
                                            Layout.minimumWidth: 0
                                            spacing: 8
                                            Text { text: "Назначения клавиатуры и геймпада"; color: "#e0c47e"; font.pixelSize: 16 }
                                            ListView {
                                                id: bindingsList
                                                objectName: "controlBindingsList"
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: window.width >= 1100 ? 357 : 330
                                                clip: true
                                                model: controller.controlBindings
                                                interactive: true
                                                spacing: 3
                                                onModelChanged: positionViewAtIndex(Math.max(0, Math.min(count - 1, Math.floor((window.contentIndex - 8) / 2))), ListView.Contain)
                                                Connections {
                                                    target: window
                                                    function onContentIndexChanged() {
                                                        if (window.contentIndex >= 8 && window.contentIndex <= 55)
                                                            bindingsList.positionViewAtIndex(Math.floor((window.contentIndex - 8) / 2), ListView.Contain)
                                                        controlsScroll.revealControls()
                                                    }
                                                }
                                                delegate: RowLayout {
                                                    required property var modelData
                                                    required property int index
                                                    width: ListView.view.width
                                                    height: 42
                                                    spacing: 7
                                                    Text { text: modelData.label; color: "#d8cfc0"; font.pixelSize: 14; Layout.fillWidth: true; elide: Text.ElideRight }
                                                    GButton {
                                                        objectName: "binding-key-" + index
                                                        text: modelData.keyLabel; implicitWidth: 122; implicitHeight: 40
                                                        selected: window.focusZone === 1 && window.contentIndex === 8 + index * 2
                                                        onClicked: { window.focusZone=1; window.contentIndex=8+index*2; controller.startCapture(modelData.id,"key") }
                                                    }
                                                    GButton {
                                                        objectName: "binding-pad-" + index
                                                        text: modelData.padLabel; implicitWidth: 122; implicitHeight: 40
                                                        selected: window.focusZone === 1 && window.contentIndex === 9 + index * 2
                                                        onClicked: { window.focusZone=1; window.contentIndex=9+index*2; controller.startCapture(modelData.id,"pad") }
                                                    }
                                                }
                                            }
                                            Text { visible: window.width < 1100; text: "Настройки осей"; color: "#e0c47e"; font.pixelSize: 16 }
                                            ListView {
                                                id: axesList
                                                objectName: "controlAxesList"
                                                visible: window.width < 1100
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 4 * 56
                                                clip: true
                                                model: controller.controlAxes
                                                interactive: false
                                                spacing: 5
                                                delegate: ColumnLayout {
                                                    required property var modelData
                                                    required property int index
                                                    readonly property bool axisInverted: modelData.invert
                                                    width: ListView.view.width
                                                    height: 56
                                                    spacing: 3
                                                    Text { text: modelData.label + " · зона " + Number(modelData.deadzone).toFixed(2) + " · чувств. " + Number(modelData.sensitivity).toFixed(1); color: "#d8cfc0"; font.pixelSize: 13 }
                                                    RowLayout {
                                                        spacing: 5
                                                        Repeater {
                                                            model: ["− DZ", "+ DZ", "− Чувств.", "+ Чувств.", modelData.invert ? "Инверсия ✓" : "Инверсия"]
                                                            delegate: GButton {
                                                                required property int index
                                                                required property string modelData
                                                                readonly property int axisIndex: parent.parent.index
                                                                text: modelData
                                                                implicitWidth: index === 4 ? 100 : index > 1 ? 83 : 68
                                                                implicitHeight: 38
                                                                selected: window.focusZone === 1 && window.contentIndex === 56 + axisIndex * 5 + index
                                                                onClicked: {
                                                                    const axis = axisIndex
                                                                    window.focusZone = 1
                                                                    window.contentIndex = 56 + axis * 5 + index
                                                                    if (index === 0) controller.adjustAxisDeadzone(axis, false)
                                                                    else if (index === 1) controller.adjustAxisDeadzone(axis, true)
                                                                    else if (index === 2) controller.adjustAxisSensitivity(axis, false)
                                                                    else if (index === 3) controller.adjustAxisSensitivity(axis, true)
                                                                    else controller.setAxisInvert(axis, !parent.parent.axisInverted)
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                        GPanel {
                                            visible: window.width >= 1100
                                            Layout.preferredWidth: 300
                                            Layout.minimumWidth: 300
                                            Layout.preferredHeight: 490
                                            Layout.alignment: Qt.AlignTop
                                            ColumnLayout {
                                                anchors.fill: parent; anchors.margins: 8; spacing: 4
                                                Text { text:"ГЕЙМПАД"; color:"#e0c47e"; font.pixelSize:15; Layout.alignment:Qt.AlignHCenter }
                                                GridLayout {
                                                    columns: 4; Layout.alignment: Qt.AlignHCenter
                                                    Repeater {
                                                        model:[{token:"L2",label:"L2"},{token:"L1",label:"L1"},{token:"R1",label:"R1"},{token:"R2",label:"R2"},
                                                               {token:"SELECT",label:"SELECT"},{token:"START",label:"START"},{token:"L3",label:"L3"},{token:"R3",label:"R3"},
                                                               {token:"NORTH",label:"△"},{token:"WEST",label:"□"},{token:"SOUTH",label:"×"},{token:"EAST",label:"○"},
                                                               {token:"DPAD_UP",label:"↑"},{token:"DPAD_LEFT",label:"←"},{token:"DPAD_DOWN",label:"↓"},{token:"DPAD_RIGHT",label:"→"}]
                                                        delegate: Rectangle {
                                                            required property var modelData
                                                            width: 48; height: 20; radius: 4
                                                            color: controller.gamepadPressedTokens.indexOf(modelData.token)>=0 ? "#9b6b32" : "#261719"
                                                            border.color:"#806343"
                                                            Text { anchors.centerIn:parent; text:parent.modelData.label; color:"#e8d6ae"; font.pixelSize:10 }
                                                        }
                                                    }
                                                }
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    Repeater {
                                                        model:[{label:"Левый стик",x:controller.gamepadLeftX,y:controller.gamepadLeftY},{label:"Правый стик",x:controller.gamepadRightX,y:controller.gamepadRightY}]
                                                        delegate: ColumnLayout {
                                                            required property var modelData
                                                            Layout.fillWidth: true
                                                            Text { text:modelData.label; color:"#a99e8e"; Layout.alignment:Qt.AlignHCenter }
                                                            Rectangle {
                                                                width:54; height:54; radius:27; color:"#100a0b"; border.color:"#806343"; Layout.alignment:Qt.AlignHCenter
                                                                Rectangle { width:9; height:9; radius:5; color:"#e0c47e"; x:Math.max(1,Math.min(parent.width-width-1,(parent.width-width)/2+modelData.x*(parent.width-width)/2)); y:Math.max(1,Math.min(parent.height-height-1,(parent.height-height)/2+modelData.y*(parent.height-height)/2)) }
                                                            }
                                                        }
                                                    }
                                                }
                                                Text { text: "НАСТРОЙКИ ОСЕЙ"; color: "#e0c47e"; font.pixelSize: 14; Layout.alignment: Qt.AlignHCenter }
                                                ListView {
                                                    Layout.fillWidth: true
                                                    Layout.fillHeight: true
                                                    clip: true
                                                    model: controller.controlAxes
                                                    interactive: false
                                                    spacing: 5
                                                    delegate: ColumnLayout {
                                                        required property var modelData
                                                        required property int index
                                                        readonly property bool axisInverted: modelData.invert
                                                        width: ListView.view.width
                                                        height: 46
                                                        spacing: 1
                                                        Text { text: modelData.label + " · " + Number(modelData.deadzone).toFixed(2) + " / " + Number(modelData.sensitivity).toFixed(1); color: "#d8cfc0"; font.pixelSize: 11 }
                                                        GridLayout {
                                                            columns: 5
                                                            rowSpacing: 1; columnSpacing: 2
                                                            Repeater {
                                                                model: ["−DZ", "+DZ", "−Ч", "+Ч", modelData.invert ? "Инв. ✓" : "Инв."]
                                                                delegate: GButton {
                                                                    required property int index
                                                                    required property string modelData
                                                                    readonly property int axisIndex: parent.parent.index
                                                                    objectName: "axis-option-" + axisIndex + "-" + index
                                                                    text: modelData
                                                                    implicitWidth: index === 4 ? 54 : 44
                                                                    implicitHeight: 26
                                                                    selected: window.focusZone === 1 && window.contentIndex === 56 + axisIndex * 5 + index
                                                                    onClicked: {
                                                                        const axis = axisIndex
                                                                        window.focusZone = 1
                                                                        window.contentIndex = 56 + axis * 5 + index
                                                                        if (index === 0) controller.adjustAxisDeadzone(axis, false)
                                                                        else if (index === 1) controller.adjustAxisDeadzone(axis, true)
                                                                        else if (index === 2) controller.adjustAxisSensitivity(axis, false)
                                                                        else if (index === 3) controller.adjustAxisSensitivity(axis, true)
                                                                        else controller.setAxisInvert(axis, !parent.parent.axisInverted)
                                                                    }
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                    GPanel {
                                        visible: window.width < 1100
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 180
                                        ColumnLayout {
                                            anchors.fill: parent; anchors.margins: 10; spacing: 6
                                            Text { text: "ГЕЙМПАД"; color: "#e0c47e"; Layout.alignment: Qt.AlignHCenter }
                                            Flow {
                                                Layout.fillWidth: true
                                                spacing: 4
                                                Repeater {
                                                    model: ["L2","L1","R1","R2","SELECT","START","L3","R3","NORTH","WEST","SOUTH","EAST","DPAD_UP","DPAD_LEFT","DPAD_DOWN","DPAD_RIGHT"]
                                                    delegate: Rectangle {
                                                        required property string modelData
                                                        width: 52; height: 26; radius: 4
                                                        color: controller.gamepadPressedTokens.indexOf(modelData) >= 0 ? "#9b6b32" : "#261719"
                                                        border.color: "#806343"
                                                        Text { anchors.centerIn: parent; text: parent.modelData; color: "#e8d6ae"; font.pixelSize: 9 }
                                                    }
                                                }
                                            }
                                            Text { text: "Левый стик  " + controller.gamepadLeftX.toFixed(2) + ", " + controller.gamepadLeftY.toFixed(2) + "     Правый стик  " + controller.gamepadRightX.toFixed(2) + ", " + controller.gamepadRightY.toFixed(2); color: "#a99e8e"; Layout.alignment: Qt.AlignHCenter }
                                        }
                                    }
                                }
                            }
                        }
                        ColumnLayout {
                            anchors.fill: parent; visible: controller.configValid && window.currentPage === "Звук"; spacing: 18
                            Text { text: "Громкость игры · " + controller.volume + "%"; color:"#e0c47e"; font.pixelSize:22 }
                            Rectangle { Layout.fillWidth:true; height:22; color:"#1a1011";border.color:"#806343"; Rectangle { width:parent.width*controller.volume/100;height:parent.height;color:"#94784a" } }
                            RowLayout {
                                GButton { text:"Тише −5"; selected:window.focusZone===1&&window.contentIndex===0; onClicked:{window.focusZone=1;window.contentIndex=0;controller.setVolume(controller.volume-5)} }
                                GButton { text:"Громче +5"; selected:window.focusZone===1&&window.contentIndex===1; onClicked:{window.focusZone=1;window.contentIndex=1;controller.setVolume(controller.volume+5)} }
                                GButton { text:controller.muted?"Включить звук":"Выключить звук"; selected:window.focusZone===1&&window.contentIndex===2; onClicked:{window.focusZone=1;window.contentIndex=2;controller.setMuted(!controller.muted)} }
                            }
                            Text { text:"Меняется только громкость игры. Системная громкость не затрагивается."; color:"#a99e8e"; wrapMode:Text.WordWrap; Layout.fillWidth:true }
                            Text { text:controller.audioError; color:"#d58a81"; visible:text.length>0 }
                        }
                        ColumnLayout {
                            anchors.fill:parent; visible:controller.configValid&&window.currentPage==="Графика"; spacing:8
                            Text { text:"Пункты станут доступны после поддержки движком."; color:"#a99e8e" }
                            Repeater {
                                objectName:"graphicsOptions"
                                model:["Режим окна","Монитор","Разрешение","Пропорции","Внутренний масштаб","Вертикальная синхронизация","Фильтрация текстур","Счётчик FPS"]
                                delegate:GButton { required property string modelData; required property int index; objectName:"graphicsOption-"+index; text:modelData+" — Пока не поддерживается движком"; enabled:false; selected:false; Layout.fillWidth:true; implicitHeight:38 }
                            }
                        }
                        ColumnLayout {
                            anchors.fill:parent
                            visible: controller.configValid && ["Модификации","О проекте"].indexOf(window.currentPage)>=0
                            Text {
                                text: window.currentPage === "Модификации" ? "Поддержка модификаций будет отдельным обновлением."
                                    : "Версия " + controller.appVersion + "\nПрофиль PAL RU SLES-52322 1.01\nЭкспериментальная сборка.\nF11 / Start — во весь экран.\nДругие языки — в будущих обновлениях."
                                color:"#d8cfc0";font.family:window.serif;font.pixelSize:window.bigPicture?22:18;wrapMode:Text.WordWrap
                            }
                        }
                        SavesPage {
                            id: savesPage
                            anchors.fill: parent
                            visible: window.currentPage === "Сохранения"
                            onConfirmRequested: function(actionName,id,name) {
                                window.confirmAction=actionName
                                window.confirmBackupId=id
                                window.confirmIndex=0
                                window.confirmOpen=true
                            }
                        }
                    }
                }
            }
        }
        GPanel {
            objectName: "bottomBar"
            enabled: !(window.wizardOpen || controller.browserOpen || controller.capturing || controller.gameActive)
            Layout.fillWidth: true
            Layout.preferredHeight: window.bigPicture ? 84 : 72
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 20
                anchors.rightMargin: 20
                spacing: 16
                Text {
                    text: "v" + controller.appVersion + "  ·  " + controller.gamepadStatus
                    color: "#aaa08f"
                    font.pixelSize: window.bigPicture ? 15 : 12
                    Layout.preferredWidth: window.bigPicture ? 320 : 260
                    elide: Text.ElideRight
                }
                Text {
                    text: controller.gameActive && !controller.gameRunning ? "Запуск игры…"
                          : controller.ready ? "Готово к запуску"
                          : controller.busy ? "Проверка…"
                          : controller.gameRunning ? "Игра выполняется"
                          : controller.launchError.length ? controller.launchError : "Запуск недоступен: проверьте файлы игры"
                    color: controller.ready ? "#b9c982" : "#bd7771"
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
                GButton {
                    objectName: "playButton"
                    text: controller.gameRunning ? "ИГРА ЗАПУЩЕНА" : controller.gameActive ? "ЗАПУСК…" : "ИГРАТЬ"
                    enabled: controller.ready && !controller.busy && !controller.gameActive
                    selected: window.currentPage === "Главная" && window.focusZone === 1 &&
                              window.contentIndex === 0 && controller.ready
                    implicitWidth: window.bigPicture ? 210 : 180
                    implicitHeight: window.bigPicture ? 60 : 52
                    onClicked: controller.launchGame()
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: window.wizardOpen && !window.confirmOpen
        color: "#e00b0708"
        z: 10
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            onPressed: function(mouse) { mouse.accepted = true }
            onWheel: function(wheel) { wheel.accepted = true }
        }
        GPanel {
            anchors.centerIn: parent
            width: Math.min(parent.width - 50, 760)
            height: Math.min(parent.height - 70, 590)
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 27
                spacing: 15
                Text {
                    text: "Первый запуск · шаг " + (window.wizardStep + 1) + " из 3"
                    color: "#e0c47e"
                    font.family: window.serif
                    font.pixelSize: 25
                }
                Rectangle { Layout.fillWidth: true; height: 1; color: "#94784a" }
                Text {
                    text: ["Выберите ISO образ игры.",
                           "Выберите BIOS и MEC. MEC автоматически ищется рядом с BIOS.",
                           "Проверьте файлы пакета. Завершение сохранит профиль."][window.wizardStep]
                    color: "#d8cfc0"
                    font.pixelSize: 17
                    wrapMode: Text.WordWrap
                }
                Repeater {
                    model: controller.files
                    delegate: FileStatusRow {
                        required property var modelData
                        required property int index
                        visible: window.wizardStep === 2 || (window.wizardStep === 0 && index === 0) ||
                                 (window.wizardStep === 1 && (index === 1 || index === 2))
                        Layout.fillWidth: true
                        fileName: modelData.name
                        filePath: modelData.path
                        fileState: modelData.state
                        message: modelData.message
                    }
                }
                Item { Layout.fillHeight: true }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    Repeater {
                        model: window.wizardControls()
                        delegate: GButton {
                            required property var modelData
                            required property int index
                            text: modelData.label
                            enabled: modelData.enabled
                            selected: window.wizardControlIndex === index
                            onClicked: { window.wizardControlIndex = index; window.activateWizardControl(index) }
                        }
                    }
                    GButton {
                        text: "Закрыть"
                        selected: false
                        onClicked: window.closeSetupWizard()
                    }
                }
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        visible: controller.browserOpen
        color: "#e00b0708"
        z: 20
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            onPressed: function(mouse) { mouse.accepted = true }
            onWheel: function(wheel) { wheel.accepted = true }
        }
        GPanel {
            anchors.centerIn: parent
            width: Math.min(parent.width - 50, 900)
            height: Math.min(parent.height - 70, 670)
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 25
                spacing: 12
                Text { text: "Выбор · " + ({"iso":"Образ игры","bios":"BIOS","mec":"MEC","card":"Карта памяти","cardImportFile":"Импорт карты (файл)","cardImportFolder":"Импорт карты (папка)","cardExportFolder":"Экспорт карты (папка)"}[controller.browserMode] || controller.browserMode); color: "#e0c47e"; font.family: window.serif; font.pixelSize: 23 }
                TextField {
                    id: pathField
                    objectName: "browserPath"
                    Layout.fillWidth: true
                    Binding { target: pathField; property: "text"; value: controller.browserPath; when: !pathField.activeFocus }
                    color: "#efe6d3"
                    selectionColor: "#75404a"
                    selectedTextColor: "#fff0c1"
                    placeholderText: "Введите путь к папке и нажмите Enter"
                    background: Rectangle { color: "#100a0b"; border.color: pathField.activeFocus ? "#e0c47e" : "#806343"; border.width: pathField.activeFocus ? 2 : 1 }
                    onActiveFocusChanged: window.pathEditing = activeFocus
                    Keys.priority: Keys.BeforeItem
                    Keys.onReturnPressed: function(event) {
                        event.accepted = true
                        window.suppressNextKey = true
                        controller.browserSetPath(text)
                        mainColumn.forceActiveFocus()
                    }
                    Keys.onEscapePressed: function(event) {
                        event.accepted = true
                        window.pathEditing = false
                        mainColumn.forceActiveFocus()
                    }
                }
                Text { text: controller.browserMode==="cardImportFolder"||controller.browserMode==="cardExportFolder" ? "→ — выбрать эту папку; Enter — открыть папку." : "Введите папку вручную или выберите её из списка."; color: "#a99e8e"; font.pixelSize: 12 }
                Text { text: controller.browserError; color: "#d58a81"; visible: text.length > 0 }
                ListView {
                    id: browserList
                    objectName: "browserList"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: controller.browserEntries
                    currentIndex: model && model.length ? 0 : -1
                    onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
                    delegate: Item {
                        required property var modelData
                        required property int index
                        width: ListView.view.width
                        height: 42
                        Rectangle {
                            anchors.fill: parent
                            color: browserList.currentIndex === index ? "#4b1820" : "#160d0e"
                            border.color: browserList.currentIndex === index ? "#e0c47e" : "#392326"
                            border.width: browserList.currentIndex === index ? 2 : 1
                        }
                        Text {
                            anchors.left: parent.left
                            anchors.leftMargin: 13
                            anchors.verticalCenter: parent.verticalCenter
                            text: (modelData.isDir ? "▸  " : "   ") + modelData.name
                            color: browserList.currentIndex === index ? "#fff0c1" : "#d8cfc0"
                            elide: Text.ElideMiddle
                            width: parent.width - 25
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: { mainColumn.forceActiveFocus(); window.pathEditing = false; browserList.currentIndex = index; if (!modelData.isDir) controller.browserEnter(index) }
                            onDoubleClicked: controller.browserEnter(index)
                        }
                    }
                }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    GButton { text: "Вверх"; selected: false; onClicked: controller.browserUp() }
                    GButton { text: "Выбрать"; selected: false; enabled: browserList.currentIndex >= 0; onClicked: controller.browserEnter(browserList.currentIndex) }
                    GButton { visible:controller.browserMode==="cardImportFolder"||controller.browserMode==="cardExportFolder"; text:controller.browserMode==="cardExportFolder"?"Экспортировать сюда":"Выбрать эту папку"; selected:false; onClicked:controller.browserChooseFolder() }
                    GButton { text: "Отмена"; selected: false; onClicked: controller.browserCancel() }
                }
            }
        }
    }

    Rectangle {
        objectName: "captureOverlay"
        anchors.fill: parent
        visible: controller.capturing
        z: 30
        color: "#e00b0708"
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            onPressed: function(mouse) { mouse.accepted = true }
            onWheel: function(wheel) { wheel.accepted = true }
        }
        GPanel {
            anchors.centerIn: parent
            width: Math.min(parent.width - 40, 560)
            height: 245
            ColumnLayout {
                anchors.fill: parent; anchors.margins: 24; spacing: 15
                Text { text: "Переназначение · " + (controller.captureKind === "key" ? "клавиатура" : "геймпад"); color:"#e0c47e"; font.family:window.serif;font.pixelSize:22 }
                Text { text: controller.captureKind === "key" ? "Нажмите клавишу…" : "Нажмите кнопку или направьте стик…"; color:"#d8cfc0";font.pixelSize:18;Layout.fillWidth:true;wrapMode:Text.WordWrap }
                Text { objectName:"capturePrompt"; text: controller.captureKind === "pad" ? "START + SELECT — отмена" : "Back на геймпаде — отмена"; color:"#a99e8e";font.pixelSize:13 }
                Item { Layout.fillHeight:true }
                GButton { text:"Отмена"; selected:true; Layout.alignment:Qt.AlignRight; onClicked:controller.cancelCapture() }
            }
        }
    }

    Rectangle {
        objectName:"savesConfirmOverlay"
        anchors.fill:parent
        visible:window.confirmOpen
        z:40
        color:"#e00b0708"
        MouseArea { anchors.fill:parent; onPressed:function(mouse){mouse.accepted=true} }
        GPanel {
            anchors.centerIn:parent
            width:Math.min(parent.width-40,560); height:260
            ColumnLayout {
                anchors.fill:parent; anchors.margins:24; spacing:14
                Text { text:window.confirmAction==="restore"?"Восстановить копию?":"Удалить копию?"; color:"#e0c47e"; font.family:window.serif; font.pixelSize:23 }
                Text { text:window.confirmAction==="restore"?"Активная карта будет заменена. Перед заменой будет создана защитная копия.":"Резервная копия и её метаданные будут удалены."; color:"#d8cfc0"; wrapMode:Text.WordWrap; Layout.fillWidth:true }
                Item { Layout.fillHeight:true }
                RowLayout {
                    Layout.alignment:Qt.AlignRight
                    GButton { objectName:"confirmSavesAction"; text:"Подтвердить"; selected:window.confirmIndex===0; onClicked:{window.confirmIndex=0;window.handleGamepadAction(4)} }
                    GButton { objectName:"cancelSavesAction"; text:"Отмена"; selected:window.confirmIndex===1; onClicked:{window.confirmIndex=1;window.handleGamepadAction(4)} }
                }
            }
        }
    }

}
