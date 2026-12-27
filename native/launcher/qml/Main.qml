import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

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
    property string debugLogText: ""
    property int focusZone: 0
    property int navIndex: 0
    property int contentIndex: 0
    property int wizardStep: 0
    property int wizardControlIndex: 0
    property string pickerMode: ""
    property int importChoiceIndex: 0
    property bool importChoiceWasOpen: false
    property bool wizardOpen: controller.configValid && !controller.ready && !controller.busy
    property bool initialSetupChecked: false
    property bool pathEditing: false
    property bool nameEditing: false
    property bool suppressNextKey: false
    property bool committingInlinePath: false
    property bool bigPicture: false
    property int normalWidth: 1280
    property int normalHeight: 800
    readonly property bool controlsTab: currentPage === "Управление"
    readonly property var pages: controller.debugTabVisible ? ["Главная", "Файлы игры", "Управление", "Графика", "Звук", "Сохранения", "Модификации", "О проекте", "Debug"] : ["Главная", "Файлы игры", "Управление", "Графика", "Звук", "Сохранения", "Модификации", "О проекте"]
    function refreshDebugLog() { debugLogText = controller.debugLog() }
    readonly property string serif: Qt.platform.os === "windows" ? "Georgia" : "DejaVu Serif"

    function pageControls() {
        if (currentPage === "Главная" && !controller.configValid)
            return []
        if (currentPage === "Главная")
            return [{label: controller.buildFailed ? "Повторить сборку" : controller.ready ? "Играть" : "Настроить файлы", enabled: true}]
        if (currentPage === "Файлы игры" && controller.configValid)
            return [
                {label: "Обзор ISO", enabled: true}, {label: "Проверить", enabled: true},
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
            list.push({label:"Чувствительность мыши", kind:"mouse-sensitivity", enabled:true})
            list.push({label:"Центрирование мыши", kind:"mouse-center-rate", enabled:true})
            list.push({label:"Инверсия мыши X", kind:"mouse-invert-x", enabled:true})
            list.push({label:"Инверсия мыши Y", kind:"mouse-invert-y", enabled:true})
            return list
        }
        if (currentPage === "Графика" && controller.configValid) {
            const list = []
            const sizeOptions = controller.gameWindowSizeOptions
            for (let i = 0; i < sizeOptions.length; ++i) {
                const option = sizeOptions[i]
                list.push({label: option.label, kind: "game-window-size", width: option.width, height: option.height,
                           objectName: "gameWindowSizeOption-" + i,
                           enabled: !(controller.gameActive || controller.buildActive)})
            }
            const aspectOptions = controller.aspectOptions
            for (let i = 0; i < aspectOptions.length; ++i) {
                const option = aspectOptions[i]
                list.push({label: option.label, kind: "graphics-aspect", value: option.value,
                           objectName: "aspectOption-" + i,
                           enabled: !(controller.gameActive || controller.buildActive)})
            }
            const gpuOptions = controller.gpuScaleOptions
            for (let i = 0; i < gpuOptions.length; ++i) {
                const option = gpuOptions[i]
                list.push({label: option.label, kind: "graphics-gpu-scale", value: option.value,
                           objectName: "gpuScaleOption-" + i,
                           enabled: !(controller.gameActive || controller.buildActive)})
            }
            return list
        }
        if (currentPage === "Звук")
            return [{label:"Громкость", kind:"volume", enabled:!controller.gameActive},
                    {label:controller.muted ? "Включить звук" : "Выключить звук", kind:"mute", enabled:!controller.gameActive}]
        if (currentPage === "Debug")
            return [{label:controller.testMenuEnabled ? "Тестовое меню: вкл" : "Тестовое меню: выкл", kind:"test-menu", enabled:controller.configValid && !(controller.gameActive || controller.buildActive)}]
        if (currentPage === "Сохранения") {
            const list = []
            for (let i=0; i<controller.saveSlots.length; ++i) {
                const slot = controller.saveSlots[i]
                list.push({label:slot.fileName+" · "+slot.stateText,kind:"save-slot",
                           slot:slot.slot,enabled:!slot.active&&!controller.gameActive})
            }
            list.push({label:"Импортировать .ps2",kind:"import-ps2",enabled:!controller.gameActive})
            list.push({label:"Экспортировать .ps2",kind:"export-ps2",enabled:controller.activeSaveSlotValid&&!controller.gameActive})
            list.push({label:"Открыть папку",kind:"open-saves",enabled:true})
            return list
        }
        return []
    }
    function wizardControls() {
        if (wizardStep === 0)
            return [{label: "Выбрать ISO", enabled: true},
                    {label: "Далее", enabled: fileState(0) === "ok"}]
        if (wizardStep === 1)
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
    function findVisualByName(item, name) {
        if (!item) return null
        if (item.objectName === name) return item
        const children = item.children
        if (!children) return null
        for (let i = 0; i < children.length; ++i) {
            const found = findVisualByName(children[i], name)
            if (found) return found
        }
        return null
    }
    function scrollItemIntoView(scrollItem, item) {
        if (!scrollItem || !item || !scrollItem.contentItem) return
        const content = scrollItem.contentItem
        const pos = item.mapToItem(content, 0, 0)
        const margin = 8
        const maxY = Math.max(0, scrollItem.contentHeight - scrollItem.height)
        let target = scrollItem.contentY
        if (pos.y < target + margin) target = pos.y - margin
        else if (pos.y + item.height > target + scrollItem.height - margin)
            target = pos.y + item.height - scrollItem.height + margin
        scrollItem.contentY = Math.max(0, Math.min(maxY, target))
    }
    function revealGraphicsControl(attempt) {
        if (window.currentPage !== "Графика") return
        const scrollItem = findVisualByName(window.contentItem, "graphicsScroll")
        if (!scrollItem) return
        const controls = window.pageControls()
        if (window.contentIndex < 0 || window.contentIndex >= controls.length) return
        const name = controls[window.contentIndex].objectName
        if (!name) return
        let target = findVisualByName(scrollItem, name)
        if (!target && scrollItem.contentItem) target = findVisualByName(scrollItem.contentItem, name)
        if (target) {
            scrollItemIntoView(scrollItem, target)
            return
        }
        if (attempt < 3)
            Qt.callLater(function() { window.revealGraphicsControl(attempt + 1) })
    }
    function scheduleGraphicsReveal() {
        if (window.currentPage !== "Графика" || window.focusZone !== 1) return
        window.revealGraphicsControl(0)
        Qt.callLater(function() { window.revealGraphicsControl(0) })
    }
    function activateSidebar() {
        currentPage = pages[navIndex]
        focusZone = 1
        contentIndex = 0
        if (currentPage === "Сохранения") controller.refreshSaves()
    }
    onCurrentPageChanged: {
        const pageIndex = pages.indexOf(currentPage)
        if (pageIndex >= 0) navIndex = pageIndex
        if (currentPage === "Сохранения") controller.refreshSaves()
        if (currentPage === "Debug") refreshDebugLog()
        if (currentPage === "Графика")
            Qt.callLater(function() { window.scheduleGraphicsReveal() })
    }
    onContentIndexChanged: {
        if (currentPage === "Графика")
            window.scheduleGraphicsReveal()
    }
    Timer { interval: 500; repeat: true; running: window.currentPage === "Debug"; onTriggered: window.refreshDebugLog() }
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
        } else if (item.kind === "mouse-invert-x") controller.setMouseSettings(controller.mouseSensitivity, !controller.mouseInvertX, controller.mouseInvertY, controller.mouseCenterRate)
        else if (item.kind === "mouse-invert-y") controller.setMouseSettings(controller.mouseSensitivity, controller.mouseInvertX, !controller.mouseInvertY, controller.mouseCenterRate)
        else if (item.kind === "test-menu") controller.setTestMenuEnabled(!controller.testMenuEnabled)
        else if (item.kind === "game-window-size") controller.setGameWindowSize(item.width, item.height)
        else if (item.kind === "graphics-aspect") controller.setGraphicsAspect(item.value)
        else if (item.kind === "graphics-gpu-scale") controller.setGpuScale(item.value)
        else if (item.kind === "mute") controller.setMuted(!controller.muted)
        else if (item.kind === "save-slot") controller.setActiveSaveSlot(item.slot)
        else if (item.kind === "open-saves") controller.openSavesFolder()
        else if (item.kind === "import-ps2") controller.openBrowser("importPs2",controller.savesFolderPath)
        else if (item.kind === "export-ps2") controller.openBrowser("exportPs2Folder",controller.savesFolderPath)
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
                if (i === 0) controller.setIsoPath(item.input.text)
                item.input.text = controller.isoPath
            }
        }
        pathEditing = false
        nameEditing = false
        mainColumn.forceActiveFocus()
    }
    function activateMainControl(index) {
        const controls = pageControls()
        if (index < 0 || index >= controls.length || !controls[index].enabled) return
        if (currentPage === "Главная") {
            if (controller.buildFailed) controller.startKitBuild()
            else if (controller.ready) controller.launchGame()
            else openSetupWizard()
        } else if (currentPage === "Файлы игры") {
            if (index === 0) controller.openBrowser("iso", controller.isoPath)
            else if (index === 1) controller.verifyNow()
            else controller.saveConfig()
        }
    }
    function activateWizardControl(index) {
        const controls = wizardControls()
        if (index < 0 || index >= controls.length || !controls[index].enabled) return
        if (wizardStep === 0) {
            if (index === 0) controller.openBrowser("iso", controller.isoPath)
            else { wizardStep = 1; wizardControlIndex = 0 }
        } else if (index === 0) { wizardStep = 0; wizardControlIndex = 0 }
        else if (controller.ready && (!controller.dirty || controller.saveConfig())) closeSetupWizard()
    }
    function handleGamepadAction(action) {
        if (controller.gameActive || controller.buildActive) {
            if (focusZone === 0) {
                if (action === 0) navIndex = (navIndex + pages.length - 1) % pages.length
                else if (action === 1) navIndex = (navIndex + 1) % pages.length
                else if (action === 3 || action === 4) activateSidebar()
            } else if (action === 2 || action === 5) focusZone = 0
            return
        }
        if (controller.importChoiceOpen) {
            if (action === 0 || action === 2) importChoiceIndex = 0
            else if (action === 1 || action === 3)
                importChoiceIndex = controller.importChoiceCanCreateNew ? 1 : 0
            else if (action === 4) controller.acceptImportChoice(importChoiceIndex === 1)
            else if (action === 5) controller.cancelImportChoice()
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
        if (controller.browserOpen) return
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
        if (focusZone === 1 && currentPage === "Графика" && (action === 2 || action === 3)) {
            if (contentIndex >= 0 && contentIndex < controls.length) {
                const focused = controls[contentIndex]
                const direction = action === 3 ? 1 : -1
                if (focused.kind === "game-window-size") {
                    const options = controller.gameWindowSizeOptions
                    if (options.length) {
                        let current = 0
                        for (let i = 0; i < options.length; ++i) {
                            if (options[i].width === controller.gameWidth && options[i].height === controller.gameHeight) {
                                current = i
                                break
                            }
                        }
                        const next = (current + direction + options.length) % options.length
                        contentIndex = next
                        controller.setGameWindowSize(options[next].width, options[next].height)
                    }
                } else if (focused.kind === "graphics-aspect") {
                    const options = controller.aspectOptions
                    let current = 0
                    for (let i = 0; i < options.length; ++i) {
                        if (options[i].value === controller.graphicsAspect) {
                            current = i
                            break
                        }
                    }
                    const next = (current + direction + options.length) % options.length
                    contentIndex = controller.gameWindowSizeOptions.length + next
                    controller.setGraphicsAspect(options[next].value)
                } else if (focused.kind === "graphics-gpu-scale") {
                    const options = controller.gpuScaleOptions
                    let current = 0
                    for (let i = 0; i < options.length; ++i) {
                        if (options[i].value === controller.graphicsGpuScale) {
                            current = i
                            break
                        }
                    }
                    const next = (current + direction + options.length) % options.length
                    contentIndex = controller.gameWindowSizeOptions.length + controller.aspectOptions.length + next
                    controller.setGpuScale(options[next].value)
                }
            }
            return
        }
        if (focusZone === 1 && contentIndex < controls.length &&
                ["volume", "mouse-sensitivity", "mouse-center-rate"].indexOf(controls[contentIndex].kind) >= 0 &&
                (action === 2 || action === 3)) {
            const item = controls[contentIndex]
            const direction = action === 3 ? 1 : -1
            if (item.kind === "volume") controller.setVolume(Math.max(0, Math.min(100, controller.volume + direction * 5)))
            else if (item.kind === "mouse-sensitivity") {
                const sensitivity = Math.round(Math.max(0.0001, Math.min(1, controller.mouseSensitivity + direction * 0.0005)) * 10000) / 10000
                controller.setMouseSettings(sensitivity, controller.mouseInvertX, controller.mouseInvertY, controller.mouseCenterRate)
            } else {
                const rate = Math.round(Math.max(0, Math.min(1, controller.mouseCenterRate + direction * 0.01)) * 100) / 100
                controller.setMouseSettings(controller.mouseSensitivity, controller.mouseInvertX, controller.mouseInvertY, rate)
            }
            return
        }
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
            if (currentPage === "Управление" || currentPage === "Звук" || currentPage === "Сохранения" || currentPage === "Debug" || currentPage === "Графика") activateControl(contentIndex)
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
        if (controller.gameActive || controller.buildActive) {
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
            if (controller.importChoiceOpen) {
                window.importChoiceIndex = 0
                window.importChoiceWasOpen = true
            } else if (window.importChoiceWasOpen) {
                window.importChoiceWasOpen = false
                mainColumn.forceActiveFocus()
            }
            const controls = window.pageControls()
            if (window.currentPage==="Сохранения" && controls.length &&
                    (window.contentIndex>=controls.length || !controls[window.contentIndex].enabled))
                window.contentIndex=window.firstEnabled(controls,window.contentIndex,1)
        }
        function onGraphicsChanged() {
            const controls = window.pageControls()
            if (window.focusZone === 1 && window.currentPage === "Графика" && controls.length &&
                    (window.contentIndex >= controls.length || !controls[window.contentIndex].enabled))
                window.contentIndex = window.firstEnabled(controls, window.contentIndex, 1)
            if (window.currentPage === "Графика")
                Qt.callLater(function() { window.scheduleGraphicsReveal() })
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
            enabled: !(window.wizardOpen || controller.importChoiceOpen || controller.browserOpen || controller.capturing)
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
                        objectName: "navRepeater"
                        model: window.pages
                        delegate: GButton {
                            required property string modelData
                            required property int index
                            objectName: "navButton-" + index
                            Layout.fillWidth: true
                            text: modelData
                            current: window.currentPage === modelData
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
                            enabled: !(controller.gameActive || controller.buildActive)
                            visible: !controller.configValid && window.currentPage !== "Сохранения" && window.currentPage !== "Debug"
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
                            enabled: !(controller.gameActive || controller.buildActive)
                            visible: controller.configValid && window.currentPage === "Главная"
                            Text {
                                objectName: "buildStatusText"
                                text: controller.buildStatus
                                visible: controller.buildStatus.length > 0
                                color: controller.buildFailed ? "#d58a81" : "#b9c982"
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                            ColumnLayout {
                                objectName: "buildProgressBar"
                                visible: controller.buildActive
                                Layout.fillWidth: true
                                spacing: 4
                                Rectangle {
                                    Layout.fillWidth: true
                                    height: 12
                                    radius: 5
                                    color: "#261719"
                                    border.color: "#806343"
                                    Rectangle {
                                        height: parent.height
                                        width: parent.width * controller.buildProgress / 100
                                        radius: parent.radius
                                        color: "#b58b4b"
                                    }
                                }
                                Text { text: controller.buildProgress + "%"; color: "#d8cfc0"; font.pixelSize: 12 }
                            }
                            GButton {
                                objectName: "retryBuildButton"
                                text: "Повторить сборку"
                                visible: controller.buildFailed && !controller.buildActive
                                onClicked: controller.startKitBuild()
                            }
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
                            Text {
                                objectName: "verificationErrorText"
                                visible: !controller.busy && !controller.ready && controller.verificationMessage.length > 0
                                text: controller.verificationMessage
                                color: "#d58a81"
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                            }
                            GridLayout {
                                id: homeStats
                                objectName: "homeStats"
                                visible: window.currentPage === "Главная"
                                Layout.fillWidth: true
                                columns: 2
                                columnSpacing: 10
                                rowSpacing: 8
                                GPanel {
                                    objectName: "homePlayTimeCard"
                                    Layout.fillWidth: true; Layout.preferredHeight: 112
                                    ColumnLayout {
                                        anchors.fill: parent; anchors.margins: 10; spacing: 3
                                        Text { text: "Время в игре"; color: "#e0c47e"; font.pixelSize: 14 }
                                        Text {
                                            objectName: "homePlayTimeValue"
                                            text: controller.savePlayTime.length > 0 ? controller.savePlayTime
                                                : "— · " + (controller.saveDataMessage.length > 0
                                                    ? controller.saveDataMessage : "сохранение не найдено")
                                            color: "#d8cfc0"; font.pixelSize: 12; wrapMode: Text.WordWrap
                                            Layout.fillWidth: true
                                        }
                                    }
                                }
                                GPanel {
                                    objectName: "homeSaveCard"
                                    Layout.fillWidth: true; Layout.preferredHeight: 112
                                    ColumnLayout {
                                        anchors.fill: parent; anchors.margins: 10; spacing: 3
                            Text { text: "Слот сохранения"; color: "#e0c47e"; font.pixelSize: 14 }
                                        Text {
                                            objectName: "homeSaveSlotSummary"
                                            text: controller.activeSaveSlotName + " · " + controller.activeSaveSlotInfo
                                            color: controller.activeSaveSlotValid ? "#d8cfc0" : "#d58a81"
                                            font.pixelSize: 12; wrapMode: Text.WordWrap; Layout.fillWidth: true
                                        }
                                        Text {
                                            objectName: "homeSaveProgress"
                                            text: controller.activeSaveSlotProgress
                                            visible: text.length > 0
                                            color: "#d8cfc0"; font.pixelSize: 11
                                            elide: Text.ElideRight; Layout.fillWidth: true
                                        }
                                        Text {
                                            objectName: "homeSaveDetails"
                                            text: controller.activeSaveSlotDetails
                                            visible: text.length > 0
                                            color: "#a99e8e"; font.pixelSize: 10
                                            wrapMode: Text.WordWrap; Layout.fillWidth: true
                                        }
                                    }
                                }
                                GPanel {
                                    objectName: "homeProfileCard"
                                    Layout.fillWidth: true; Layout.preferredHeight: 70
                                    ColumnLayout {
                                        anchors.fill: parent; anchors.margins: 10; spacing: 3
                                        Text { text: "Профиль"; color: "#e0c47e"; font.pixelSize: 14 }
                                        Text { text: "PAL RU · SLES-52322 · 1.01"; color: "#d8cfc0"; font.pixelSize: 12 }
                                    }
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
                            enabled: !(controller.gameActive || controller.buildActive)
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
                                    editable: index < 1
                                    selected: window.focusZone === 1 && window.contentIndex === index
                                    onBrowse: controller.openBrowser("iso", modelData.path)
                                    onEditingChanged: function(editing) { window.pathEditing = editing }
                                    onPathEdited: function(path) {
                                        const wasCommitting = window.committingInlinePath
                                        window.suppressNextKey = true
                                        window.committingInlinePath = true
                                        if (index === 0) controller.setIsoPath(path)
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
                                    selected: window.focusZone === 1 && window.contentIndex === 1
                                    onClicked: controller.verifyNow()
                                }
                                GButton {
                                    text: "Сохранить"
                                    enabled: controller.ready && controller.dirty
                                    selected: window.focusZone === 1 && window.contentIndex === 2
                                    onClicked: controller.saveConfig()
                                }
                            }
                            Text { text: "Другие языки — в будущих обновлениях"; color: "#a99e8e"; font.pixelSize: 13 }
                            GButton { text: "Язык: Русский"; enabled: false; selected: false }
                        }
                        ColumnLayout {
                            anchors.fill: parent
                            enabled: !(controller.gameActive || controller.buildActive)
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
                                    GPanel {
                                        objectName: "mouseSettingsPanel"
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 236
                                        ColumnLayout {
                                            anchors.fill: parent; anchors.margins: 10; spacing: 5
                                            Text { text: "МЫШЬ · ОБЗОР КАМЕРОЙ"; color: "#e0c47e"; font.pixelSize: 15 }
                                            RowLayout {
                                                Layout.fillWidth: true
                                                Text { text: "Чувствительность · " + Number(controller.mouseSensitivity).toFixed(4); color: "#d8cfc0"; Layout.preferredWidth: 210 }
                                                GSlider {
                                                    objectName: "mouseSensitivitySlider"
                                                    Layout.fillWidth: true
                                                    from: 0.0001; to: 1.0; stepSize: 0.0001
                                                    modelValue: controller.mouseSensitivity
                                                    selectedIndex: 76
                                                    selected: window.focusZone === 1 && window.contentIndex === 76
                                                    onCommitRequested: function(value) {
                                                        window.focusZone = 1; window.contentIndex = 76
                                                        controller.setMouseSettings(Math.round(value * 10000) / 10000, controller.mouseInvertX, controller.mouseInvertY, controller.mouseCenterRate)
                                                    }
                                                }
                                            }
                                            RowLayout {
                                                Layout.fillWidth: true
                                                Text { text: "Центрирование · " + Number(controller.mouseCenterRate).toFixed(2); color: "#d8cfc0"; Layout.preferredWidth: 210 }
                                                GSlider {
                                                    objectName: "mouseCenterRateSlider"
                                                    Layout.fillWidth: true
                                                    from: 0; to: 1; stepSize: 0.01
                                                    modelValue: controller.mouseCenterRate
                                                    selectedIndex: 77
                                                    selected: window.focusZone === 1 && window.contentIndex === 77
                                                    onCommitRequested: function(value) {
                                                        window.focusZone = 1; window.contentIndex = 77
                                                        controller.setMouseSettings(controller.mouseSensitivity, controller.mouseInvertX, controller.mouseInvertY, Math.round(value * 100) / 100)
                                                    }
                                                }
                                            }
                                            RowLayout {
                                                GButton {
                                                    objectName: "mouseInvertXButton"
                                                    text: "Инверсия X: " + (controller.mouseInvertX ? "вкл" : "выкл")
                                                    selected: window.focusZone === 1 && window.contentIndex === 78
                                                    onClicked: { window.focusZone = 1; window.contentIndex = 78; controller.setMouseSettings(controller.mouseSensitivity, !controller.mouseInvertX, controller.mouseInvertY, controller.mouseCenterRate) }
                                                }
                                                GButton {
                                                    objectName: "mouseInvertYButton"
                                                    text: "Инверсия Y: " + (controller.mouseInvertY ? "вкл" : "выкл")
                                                    selected: window.focusZone === 1 && window.contentIndex === 79
                                                    onClicked: { window.focusZone = 1; window.contentIndex = 79; controller.setMouseSettings(controller.mouseSensitivity, controller.mouseInvertX, !controller.mouseInvertY, controller.mouseCenterRate) }
                                                }
                                            }
                                            Text { objectName: "mouseErrorText"; text: controller.mouseError; visible: text.length > 0; color: "#d58a81"; wrapMode: Text.WordWrap }
                                        }
                                    }
                                }
                            }
                        }
                        ColumnLayout {
                            anchors.fill: parent; enabled: !(controller.gameActive || controller.buildActive); visible: controller.configValid && window.currentPage === "Звук"; spacing: 18
                            Text { text: "Громкость игры · " + controller.volume + "%"; color:"#e0c47e"; font.pixelSize:22 }
                            GSlider {
                                objectName: "volumeSlider"
                                Layout.fillWidth: true
                                from: 0; to: 100; stepSize: 1
                                modelValue: controller.volume
                                selectedIndex: 0
                                selected: window.focusZone === 1 && window.contentIndex === 0
                                onCommitRequested: function(value) { controller.setVolume(Math.round(value)) }
                            }
                            RowLayout {
                                GButton { objectName:"muteButton"; text:controller.muted?"Включить звук":"Выключить звук"; selected:window.focusZone===1&&window.contentIndex===1; onClicked:{window.focusZone=1;window.contentIndex=1;controller.setMuted(!controller.muted)} }
                            }
                            Text { text:"Меняется только громкость игры. Системная громкость не затрагивается."; color:"#a99e8e"; wrapMode:Text.WordWrap; Layout.fillWidth:true }
                            Text { text:controller.audioError; color:"#d58a81"; visible:text.length>0 }
                        }
                        Flickable {
                            id: graphicsScroll
                            objectName: "graphicsScroll"
                            anchors.fill: parent
                            visible: controller.configValid && window.currentPage === "Графика"
                            clip: true
                            contentWidth: width
                            contentHeight: graphicsContent.implicitHeight
                            boundsBehavior: Flickable.StopAtBounds
                            ColumnLayout {
                                id: graphicsContent
                                width: graphicsScroll.width
                                spacing: 8
                                Text { text:"Применяется при следующем запуске игры."; color:"#a99e8e"; wrapMode:Text.WordWrap; Layout.fillWidth:true }
                                Text { text:"Размер игрового окна"; color:"#e0c47e"; font.pixelSize:17 }
                                Repeater {
                                    objectName:"gameWindowSizeOptions"
                                    model:controller.gameWindowSizeOptions
                                    delegate:GButton {
                                        required property var modelData
                                        required property int index
                                        objectName:"gameWindowSizeOption-"+index
                                        text:modelData.label
                                        Layout.fillWidth:true
                                        implicitHeight:38
                                        enabled:!(controller.gameActive||controller.buildActive)
                                        current:modelData.width===controller.gameWidth&&modelData.height===controller.gameHeight
                                        selected:window.focusZone===1&&window.currentPage==="Графика"&&window.contentIndex===index
                                        onClicked:{window.focusZone=1;window.contentIndex=index;controller.setGameWindowSize(modelData.width,modelData.height)}
                                    }
                                }
                                Text { text:"Пропорции"; color:"#e0c47e"; font.pixelSize:17 }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Repeater {
                                        objectName:"aspectOptions"
                                        model:controller.aspectOptions
                                        delegate:GButton {
                                            required property var modelData
                                            required property int index
                                            objectName:"aspectOption-"+index
                                            text:modelData.label
                                            Layout.fillWidth:true
                                            implicitHeight:38
                                            enabled:!(controller.gameActive||controller.buildActive)
                                            current:modelData.value===controller.graphicsAspect
                                            selected:window.focusZone===1&&window.currentPage==="Графика"&&window.contentIndex===controller.gameWindowSizeOptions.length+index
                                            onClicked:{window.focusZone=1;window.contentIndex=controller.gameWindowSizeOptions.length+index;controller.setGraphicsAspect(modelData.value)}
                                        }
                                    }
                                }
                                Text { text:"Внутренний масштаб GPU"; color:"#e0c47e"; font.pixelSize:17 }
                                Text {
                                    objectName:"gpuScaleHint"
                                    text:"2× включает GPU 4-выборочный суперсэмплинг и 2× прогрессивный снапшот. Непрогрессивная презентация остаётся в нативном размере; неподдерживаемые команды автоматически откатываются на 1×."
                                    color:"#a99e8e"
                                    wrapMode:Text.WordWrap
                                    Layout.fillWidth:true
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8
                                    Repeater {
                                        objectName:"gpuScaleOptions"
                                        model:controller.gpuScaleOptions
                                        delegate:GButton {
                                            required property var modelData
                                            required property int index
                                            objectName:"gpuScaleOption-"+index
                                            text:modelData.label
                                            Layout.fillWidth:true
                                            implicitHeight:38
                                            enabled:!(controller.gameActive||controller.buildActive)
                                            current:modelData.value===controller.graphicsGpuScale
                                            selected:window.focusZone===1&&window.currentPage==="Графика"&&window.contentIndex===controller.gameWindowSizeOptions.length+controller.aspectOptions.length+index
                                            onClicked:{window.focusZone=1;window.contentIndex=controller.gameWindowSizeOptions.length+controller.aspectOptions.length+index;controller.setGpuScale(modelData.value)}
                                        }
                                    }
                                }
                                Text {
                                    objectName:"graphicsErrorText"
                                    text:controller.graphicsError
                                    visible:text.length>0
                                    color:"#d58a81"
                                    wrapMode:Text.WordWrap
                                    Layout.fillWidth:true
                                }
                                Text { text:"Остальные параметры станут доступны после поддержки движком."; color:"#a99e8e"; wrapMode:Text.WordWrap; Layout.fillWidth:true }
                                Repeater {
                                    objectName:"graphicsOptions"
                                    model:["Режим окна","Монитор","Вертикальная синхронизация","Фильтрация текстур","Счётчик FPS"]
                                    delegate:GButton { required property string modelData; required property int index; objectName:"graphicsOption-"+index; text:modelData+" — Пока не поддерживается движком"; enabled:false; selected:false; Layout.fillWidth:true; implicitHeight:38 }
                                }
                            }
                        }
                        ColumnLayout {
                            anchors.fill:parent
                            enabled: !(controller.gameActive || controller.buildActive)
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
                            enabled: !(controller.gameActive || controller.buildActive)
                            visible: window.currentPage === "Сохранения"
                        }
                        ColumnLayout {
                            objectName: "debugPage"
                            anchors.fill: parent
                            visible: window.currentPage === "Debug"
                            spacing: 8
                            GButton {
                                objectName: "testMenuToggle"
                                text: controller.testMenuEnabled ? "Тестовое меню (F10): вкл" : "Тестовое меню (F10): выкл"
                                enabled: controller.configValid && !(controller.gameActive || controller.buildActive)
                                selected: window.focusZone === 1 && window.contentIndex === 0
                                onClicked: { window.focusZone = 1; window.contentIndex = 0; window.activateControl(0) }
                            }
                            Text {
                                objectName: "debugSettingsErrorText"
                                text: controller.debugSettingsError
                                visible: text.length > 0
                                color: "#d58a81"
                                wrapMode: Text.WordWrap
                            }
                            Text { text: "Диагностические журналы"; color: "#e0c47e"; font.pixelSize: 17 }
                            Text { text: "Обновление в реальном времени · logs/launcher.log · logs/game.log · logs/build.log"; color: "#a99e8e"; wrapMode: Text.WordWrap }
                            Rectangle {
                                Layout.fillWidth: true; Layout.fillHeight: true; color: "#100d0e"; border.color: "#806343"; radius: 5
                                Flickable {
                                    id: debugFlick; anchors.fill: parent; anchors.margins: 10; clip: true
                                    contentWidth: width; contentHeight: debugText.implicitHeight
                                    TextArea {
                                        id: debugText; objectName: "debugLogView"; width: debugFlick.width
                                        text: window.debugLogText; readOnly: true; selectByMouse: true
                                        color: "#d8cfc0"; selectionColor: "#806343"; wrapMode: TextEdit.Wrap
                                        background: null
                                        onTextChanged: debugFlick.contentY = Math.max(0, debugFlick.contentHeight - debugFlick.height)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        GPanel {
            objectName: "bottomBar"
            enabled: !(window.wizardOpen || controller.importChoiceOpen || controller.browserOpen || controller.capturing)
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
                    text: controller.buildActive || controller.buildFailed ? controller.buildStatus
                          : controller.gameActive && !controller.gameRunning ? "Запуск игры…"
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
                    text: controller.buildActive ? "СБОРКА…" : controller.gameRunning ? "ИГРА ЗАПУЩЕНА" : controller.gameActive ? "ЗАПУСК…" : "ИГРАТЬ"
                    enabled: controller.ready && !controller.busy && !controller.gameActive && !controller.buildActive && !controller.buildRequired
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
        visible: window.wizardOpen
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
                    text: "Первый запуск · шаг " + (window.wizardStep + 1) + " из 2"
                    color: "#e0c47e"
                    font.family: window.serif
                    font.pixelSize: 25
                }
                Rectangle { Layout.fillWidth: true; height: 1; color: "#94784a" }
                Text {
                    objectName: "wizardStepText"
                    text: ["Выберите ISO образ игры.",
                           "Проверьте выбранные файлы."][window.wizardStep]
                    color: "#d8cfc0"
                    font.pixelSize: 17
                    wrapMode: Text.WordWrap
                }
                Repeater {
                    model: controller.files
                    delegate: FileStatusRow {
                        required property var modelData
                        required property int index
                        visible: window.wizardStep === 1 || (window.wizardStep === 0 && index === 0)
                        Layout.fillWidth: true
                        fileName: modelData.name
                        filePath: modelData.path
                        fileState: modelData.state
                        message: modelData.message
                    }
                }
                Text {
                    objectName: "wizardBusyText"
                    visible: controller.busy
                    text: "Проверка файлов…"
                    color: "#d9bd76"
                }
                Text {
                    objectName: "wizardVerificationError"
                    visible: !controller.busy && controller.verificationMessage.length > 0
                    text: controller.verificationMessage
                    color: "#d58a81"
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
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

    Connections {
        target: controller
        function onPickerRequested(mode, startFolder, title, nameFilters, folderMode) {
            window.pickerMode = mode
            if (folderMode) {
                fileDialog.nameFilters = nameFilters
                folderDialog.title = title
                folderDialog.currentFolder = startFolder
                folderDialog.open()
            } else {
                fileDialog.title = title
                fileDialog.currentFolder = startFolder
                fileDialog.nameFilters = nameFilters
                fileDialog.open()
            }
        }
    }
    FileDialog {
        id: fileDialog
        objectName: "fileDialog"
        parentWindow: window
        fileMode: FileDialog.OpenFile
        onAccepted: controller.applyPickedPath(window.pickerMode, selectedFile)
        onRejected: controller.browserCancel()
    }
    FolderDialog {
        id: folderDialog
        objectName: "folderDialog"
        parentWindow: window
        onAccepted: controller.applyPickedPath(window.pickerMode, selectedFolder)
        onRejected: controller.browserCancel()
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
        objectName: "importChoiceOverlay"
        anchors.fill: parent
        visible: controller.importChoiceOpen
        z: 25
        color: "#e00b0708"
        MouseArea { anchors.fill: parent; onPressed: function(mouse) { mouse.accepted = true } }
        GPanel {
            anchors.centerIn: parent
            width: Math.min(parent.width - 40, 620)
            height: 245
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 24
                spacing: 12
                Text { text: "Куда импортировать сохранение?"; color: "#e0c47e"; font.family: window.serif; font.pixelSize: 22 }
                Text { text: "Выберите, какой слот заменить или использовать для импорта."; color: "#d8cfc0"; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                Item { Layout.fillHeight: true }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    GButton {
                        objectName: "importCurrentSlotButton"
                        text: "В текущий слот (" + controller.activeSaveSlotName + ")"
                        selected: window.importChoiceIndex === 0
                        onClicked: controller.acceptImportChoice(false)
                    }
                    GButton {
                        objectName: "importNewSlotButton"
                        text: controller.importChoiceCanCreateNew
                            ? "В новый слот (slot" +
                              (controller.importChoiceNewSlot < 10 ? "0" : "") +
                              controller.importChoiceNewSlot + ".dat)"
                            : "Новый слот недоступен"
                        enabled: controller.importChoiceCanCreateNew
                        selected: window.importChoiceIndex === 1
                        onClicked: controller.acceptImportChoice(true)
                    }
                    GButton {
                        objectName: "cancelImportChoiceButton"
                        text: "Отмена"
                        selected: false
                        onClicked: controller.cancelImportChoice()
                    }
                }
            }
        }
    }

}
