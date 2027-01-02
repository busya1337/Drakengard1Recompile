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
    property string controlTab: "Назначения"
    property bool controlTabInitialized: false
    property int wizardStep: 0
    property int wizardControlIndex: 0
    property string pickerMode: ""
    property int importChoiceIndex: 0
    property bool importChoiceWasOpen: false
    property bool newProfileDialogOpen: false
    property int newProfileChoiceIndex: 0
    property string profileFilter: "keyboard"
    property string lastActiveProfile: controller.activeControlProfile
    property bool wizardOpen: controller.configValid && !controller.ready && !controller.busy
    property bool initialSetupChecked: false
    property bool pathEditing: false
    property bool nameEditing: false
    property string lastPerfOverlay: ""
    property bool suppressNextKey: false
    property bool committingInlinePath: false
    property bool bigPicture: false
    property int normalWidth: 1280
    property int normalHeight: 800
    readonly property bool controlsTab: currentPage === "Управление"
    readonly property int totalActionCount: {
        let count = 0
        const sections = controller.actionBindingSections
        for (let s = 0; s < sections.length; ++s)
            count += sections[s].actions.length
        return count
    }
    readonly property int mouseControlBase: 9 + totalActionCount
    readonly property var filteredProfileOptions: {
        const rows = controller.controlProfileOptions
        const result = []
        for (let i = 0; i < rows.length; ++i)
            if (rows[i].type === window.profileFilter)
                result.push(rows[i])
        return result
    }
    readonly property var profileComboOptions: {
        const rows = window.filteredProfileOptions
        const labels = []
        for (let i = 0; i < rows.length; ++i)
            labels.push(rows[i].id)
        return labels
    }
    readonly property int profileComboIndex: {
        const rows = window.filteredProfileOptions
        for (let i = 0; i < rows.length; ++i)
            if (rows[i].id === controller.activeControlProfile)
                return i
        return -1
    }
    readonly property var pages: controller.debugTabVisible ? ["Главная", "Файлы игры", "Управление", "Графика", "Звук", "Сохранения", "Модификации", "О проекте", "Debug"] : ["Главная", "Файлы игры", "Управление", "Графика", "Звук", "Сохранения", "Модификации", "О проекте"]
    readonly property string perfOverlayDescriptionText: {
        const options = controller.perfOverlayOptions
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === controller.perfOverlay)
                return options[i].description
        }
        return ""
    }
    function perfOverlayIndex() {
        const options = controller.perfOverlayOptions
        for (let i = 0; i < options.length; ++i) {
            if (options[i].value === controller.perfOverlay)
                return i
        }
        return 0
    }
    function refreshDebugLog() { debugLogText = controller.debugLog() }
    readonly property string serif: Qt.platform.os === "windows" ? "Georgia" : "DejaVu Serif"
    function findVisualByName(item, name) {
        if (!item) return null
        if (item.objectName === name) return item
        const kids = item.children
        if (!kids) return null
        for (let i = 0; i < kids.length; ++i) {
            const found = findVisualByName(kids[i], name)
            if (found) return found
        }
        return null
    }
    function scrollItemIntoView(scrollItem, item, margin) {
        if (!scrollItem || !item) return
        const top = item.mapToItem(scrollItem.contentItem, 0, 0).y
        const bottom = top + item.height
        const maxY = Math.max(0, scrollItem.contentHeight - scrollItem.height)
        let next = scrollItem.contentY
        if (top < next + margin)
            next = Math.max(0, top - margin)
        else if (bottom > next + scrollItem.height - margin)
            next = Math.min(maxY, bottom - scrollItem.height + margin)
        if (next !== scrollItem.contentY)
            scrollItem.contentY = next
    }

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
                {label:"Профиль", kind:"profile", enabled:true},
                {label:"Новый профиль", kind:"profile-new", enabled:true},
                {label:"Удалить профиль", kind:"profile-delete", enabled:controller.controlProfileDeletable},
                {label:"Клавиатура", kind:"filter-keyboard", enabled:true},
                {label:"Геймпад", kind:"filter-gamepad", enabled:true},
                {label:"Сбросить раскладку", kind:"reset", enabled:true},
                {label:"Сохранить", kind:"save", enabled:(controller.controlsDirty || controller.actionBindingsDirty) && controller.controlConflicts.length === 0 && controller.actionBindingConflicts.length === 0 && !controller.gameActive},
                {label:"Назначения", kind:"tab-assignments", enabled:true},
                {label:"Диагностика", kind:"tab-diagnostics", enabled:true}
            ]
            if (controlTab === "Назначения") {
                for (let s = 0; s < controller.actionBindingSections.length; ++s) {
                    const section = controller.actionBindingSections[s]
                    for (let a = 0; a < section.actions.length; ++a) {
                        const action = section.actions[a]
                        list.push({label:action.label, kind:"capture", id:"action:"+action.id, index:action.index, enabled:true})
                    }
                }
                list.push({label:"Чувствительность мыши", kind:"mouse-sensitivity", enabled:true})
                list.push({label:"Центрирование мыши", kind:"mouse-center-rate", enabled:true})
                list.push({label:"Инверсия мыши X", kind:"mouse-invert-x", enabled:true})
                list.push({label:"Инверсия мыши Y", kind:"mouse-invert-y", enabled:true})
            } else {
                list.push({label:"Обновить геймпад", kind:"refresh-gamepad", enabled:true})
                list.push({label:"Сбросить настройки осей", kind:"reset-axes", enabled:true})
                for (let i = 0; i < 4; ++i) {
                    list.push({label:"Мёртвая зона", kind:"axis-deadzone", axis:i, enabled:true})
                    list.push({label:"Чувствительность", kind:"axis-sensitivity", axis:i, enabled:true})
                    list.push({label:"Инверсия", kind:"axis-invert", axis:i, enabled:true})
                }
                list.push({label:"Очистить журнал", kind:"clear-log", enabled:true})
            }
            return list
        }
        if (currentPage === "Звук")
            return [{label:"Громкость", kind:"volume", enabled:!controller.gameActive},
                    {label:controller.muted ? "Включить звук" : "Выключить звук", kind:"mute", enabled:!controller.gameActive}]
        if (currentPage === "Графика" && controller.configValid) {
            const list = []
            const options = controller.perfOverlayOptions
            for (let i = 0; i < options.length; ++i) {
                const option = options[i]
                list.push({
                    label: option.label,
                    kind: "perf-overlay",
                    value: option.value,
                    objectName: "perfOverlayOption-" + i,
                    enabled: !(controller.gameActive || controller.buildActive)
                })
            }
            return list
        }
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
    function activateSidebar() {
        currentPage = pages[navIndex]
        focusZone = 1
        contentIndex = currentPage === "Графика" ? perfOverlayIndex() : 0
        if (currentPage === "Сохранения") controller.refreshSaves()
        if (currentPage === "Графика") {
            lastPerfOverlay = controller.perfOverlay
            scheduleGraphicsReveal()
        }
    }
    function closeProfileComboMenu() {
        if (controlProfileCombo)
            controlProfileCombo.closeMenu()
    }
    function openNewProfileDialog() {
        closeProfileComboMenu()
        newProfileChoiceIndex = 0
        newProfileDialogOpen = true
    }
    function closeNewProfileDialog() { newProfileDialogOpen = false }
    function chooseNewProfile(index) {
        const options = controller.defaultControlProfileOptions
        if (index < 0 || index >= options.length) return
        newProfileDialogOpen = false
        controller.createControlProfile(options[index].id)
        window.lastActiveProfile = controller.activeControlProfile
        window.profileFilter = controller.controlDeviceType
        window.focusZone = 1
        window.contentIndex = 1
    }
    onCurrentPageChanged: {
        const pageIndex = pages.indexOf(currentPage)
        if (pageIndex >= 0) navIndex = pageIndex
        if (currentPage === "Сохранения") controller.refreshSaves()
        if (currentPage === "Debug") refreshDebugLog()
        closeProfileComboMenu()
        if (currentPage === "Графика") {
            contentIndex = perfOverlayIndex()
            lastPerfOverlay = controller.perfOverlay
            scheduleGraphicsReveal()
        }
    }
    onControlTabChanged: {
        closeProfileComboMenu()
        if (controlTabInitialized) controller.cancelCapture()
    }
    onContentIndexChanged: {
        if (currentPage === "Графика") scheduleGraphicsReveal()
    }
    function scheduleGraphicsReveal() {
        let attempts = 6
        function reveal() {
            if (window.currentPage !== "Графика" || !controller.configValid) return
            const item = findVisualByName(graphicsScroll, "perfOverlayOption-" + window.contentIndex)
            if (item) scrollItemIntoView(graphicsScroll, item, 0)
            if (--attempts > 0) Qt.callLater(reveal)
        }
        Qt.callLater(reveal)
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
        if (item.kind === "profile") {
            controlProfileCombo.toggleMenu()
            window.focusZone = 1
            window.contentIndex = 0
        } else if (item.kind === "profile-new") openNewProfileDialog()
        else if (item.kind === "profile-delete") controller.deleteControlProfile(controller.activeControlProfile)
        else if (item.kind === "filter-keyboard") window.profileFilter = "keyboard"
        else if (item.kind === "filter-gamepad") window.profileFilter = "gamepad"
        else if (item.kind === "reset") controller.resetActionBindings()
        else if (item.kind === "save") controller.saveInputSettings()
        else if (item.kind === "tab-assignments") {
            closeProfileComboMenu()
            window.controlTab = "Назначения"
            window.focusZone = 1
            window.contentIndex = 7
        } else if (item.kind === "tab-diagnostics") {
            closeProfileComboMenu()
            window.controlTab = "Диагностика"
            window.focusZone = 1
            window.contentIndex = 8
        } else if (item.kind === "capture") controller.startCapture(item.id, controller.controlCaptureKind)
        else if (item.kind === "refresh-gamepad") controller.refreshGamepad()
        else if (item.kind === "reset-axes") controller.resetControlAxes()
        else if (item.kind === "clear-log") controller.clearGamepadEventLog()
        else if (item.kind === "axis-deadzone") controller.adjustAxisDeadzone(item.axis, true)
        else if (item.kind === "axis-sensitivity") controller.adjustAxisSensitivity(item.axis, true)
        else if (item.kind === "axis-invert") {
            const axis = controller.controlAxes[item.axis]
            controller.setAxisInvert(item.axis, !axis.invert)
        } else if (item.kind === "mouse-invert-x") controller.setMouseSettings(controller.mouseSensitivity, !controller.mouseInvertX, controller.mouseInvertY, controller.mouseCenterRate)
        else if (item.kind === "mouse-invert-y") controller.setMouseSettings(controller.mouseSensitivity, controller.mouseInvertX, !controller.mouseInvertY, controller.mouseCenterRate)
        else if (item.kind === "perf-overlay") controller.setPerfOverlay(item.value)
        else if (item.kind === "test-menu") controller.setTestMenuEnabled(!controller.testMenuEnabled)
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
        if (newProfileDialogOpen) {
            const options = controller.defaultControlProfileOptions
            if (action === 0 && options.length)
                newProfileChoiceIndex = (newProfileChoiceIndex + options.length - 1) % options.length
            else if (action === 1 && options.length)
                newProfileChoiceIndex = (newProfileChoiceIndex + 1) % options.length
            else if (action === 4) chooseNewProfile(newProfileChoiceIndex)
            else if (action === 5) closeNewProfileDialog()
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
        if (controlProfileCombo.menuOpen) {
            if (action === 0) controlProfileCombo.moveHighlight(-1)
            else if (action === 1) controlProfileCombo.moveHighlight(1)
            else if (action === 4) controlProfileCombo.acceptHighlight()
            else if (action === 5) controlProfileCombo.closeMenu()
            return
        }
        if (action === 6) { setBigPicture(!bigPicture); return }
        const controls = pageControls()
        if (focusZone === 1 && currentPage === "Графика" && (action === 2 || action === 3)) {
            const options = controller.perfOverlayOptions
            if (options.length) {
                let current = 0
                for (let i = 0; i < options.length; ++i) {
                    if (options[i].value === controller.perfOverlay) { current = i; break }
                }
                const next = (current + (action === 3 ? 1 : -1) + options.length) % options.length
                contentIndex = next
                controller.setPerfOverlay(options[next].value)
            }
            return
        }
        if (focusZone === 1 && contentIndex >= 0 && contentIndex < controls.length && (action === 2 || action === 3)) {
            const item = controls[contentIndex]
            if (item.kind === "filter-keyboard" || item.kind === "filter-gamepad") {
                window.profileFilter = window.profileFilter === "keyboard" ? "gamepad" : "keyboard"
                window.contentIndex = window.profileFilter === "keyboard" ? 3 : 4
                return
            }
            if (item.kind === "profile") {
                const options = window.filteredProfileOptions
                if (options.length) {
                    let at = -1
                    for (let i = 0; i < options.length; ++i)
                        if (options[i].id === controller.activeControlProfile) { at = i; break }
                    const delta = action === 3 ? 1 : -1
                    const next = at < 0
                        ? (delta > 0 ? 0 : options.length - 1)
                        : (at + delta + options.length) % options.length
                    controller.selectControlProfile(options[next].id)
                }
                return
            }
            if (["volume", "mouse-sensitivity", "mouse-center-rate"].indexOf(item.kind) >= 0) {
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
            if (controlTab === "Диагностика" && item.kind === "axis-deadzone") {
                controller.adjustAxisDeadzone(item.axis, action === 3)
                return
            }
            if (controlTab === "Диагностика" && item.kind === "axis-sensitivity") {
                controller.adjustAxisSensitivity(item.axis, action === 3)
                return
            }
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
            if (currentPage === "Управление" || currentPage === "Графика" || currentPage === "Звук" || currentPage === "Сохранения" || currentPage === "Debug") activateControl(contentIndex)
            else activateMainControl(contentIndex)
        }
    }

    Component.onCompleted: {
        controlTabInitialized = true
        profileFilter = controller.controlDeviceType
        lastActiveProfile = controller.activeControlProfile
        lastPerfOverlay = controller.perfOverlay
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
        function onActionBindingsChanged() {
            const controls = window.pageControls()
            if (window.currentPage === "Управление" && controls.length &&
                    (window.contentIndex < 0 || window.contentIndex >= controls.length || !controls[window.contentIndex].enabled))
                window.contentIndex = window.firstEnabled(controls, window.contentIndex, 1)
        }
        function onControlsChanged() {
            if (controller.activeControlProfile !== window.lastActiveProfile) {
                window.lastActiveProfile = controller.activeControlProfile
                window.profileFilter = controller.controlDeviceType
            }
            const controls = window.pageControls()
            if (window.currentPage === "Управление" && controls.length &&
                    (window.contentIndex < 0 || window.contentIndex >= controls.length || !controls[window.contentIndex].enabled))
                window.contentIndex = window.firstEnabled(controls, window.contentIndex, 1)
        }
        function onGraphicsChanged() {
            const overlayChanged = window.lastPerfOverlay !== controller.perfOverlay
            window.lastPerfOverlay = controller.perfOverlay
            const controls = window.pageControls()
            if (window.currentPage === "Графика" && window.focusZone === 1 && overlayChanged)
                window.contentIndex = window.perfOverlayIndex()
            if (window.currentPage === "Графика" && controls.length &&
                    (window.contentIndex >= controls.length || !controls[window.contentIndex].enabled))
                window.contentIndex = window.firstEnabled(controls, window.contentIndex, 1)
            window.scheduleGraphicsReveal()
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
                    Rectangle {
                        objectName: "pageHeaderSeparator"
                        Layout.fillWidth: true
                        height: 1
                        color: "#94784a"
                    }
                    RowLayout {
                        objectName: "controlsTabsRow"
                        visible: window.controlsTab && controller.configValid
                        enabled: !(controller.gameActive || controller.buildActive)
                        Layout.fillWidth: true
                        spacing: 6
                        GButton {
                            objectName: "controlAssignmentsTabButton"
                            text: "Назначения"
                            current: window.controlTab === "Назначения"
                            selected: window.focusZone === 1 && window.currentPage === "Управление" && window.contentIndex === 7
                            implicitHeight: 36
                            implicitWidth: 150
                            onClicked: {
                                window.closeProfileComboMenu()
                                window.controlTab = "Назначения"
                                window.focusZone = 1
                                window.contentIndex = 7
                            }
                        }
                        GButton {
                            objectName: "controlDiagnosticsTabButton"
                            text: "Диагностика"
                            current: window.controlTab === "Диагностика"
                            selected: window.focusZone === 1 && window.currentPage === "Управление" && window.contentIndex === 8
                            implicitHeight: 36
                            implicitWidth: 150
                            onClicked: {
                                window.closeProfileComboMenu()
                                window.controlTab = "Диагностика"
                                window.focusZone = 1
                                window.contentIndex = 8
                            }
                        }
                        Item { Layout.fillWidth: true }
                    }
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
                            objectName: "controlsPage"
                            anchors.fill: parent
                            enabled: !(controller.gameActive || controller.buildActive)
                            visible: controller.configValid && window.currentPage === "Управление"
                            spacing: 8
                            Text {
                                text: "Профиль " + controller.activeControlProfile + " · устройство " + controller.controlDeviceLabel
                                color: "#e0c47e"; font.pixelSize: 16
                            }
                            RowLayout {
                                Layout.fillWidth: true; spacing: 5
                                GComboBox {
                                    id: controlProfileCombo
                                    objectName: "controlProfileCombo"
                                    options: window.profileComboOptions
                                    currentIndex: window.profileComboIndex
                                    placeholderText: "Выберите профиль"
                                    selected: window.focusZone === 1 && window.currentPage === "Управление" && window.contentIndex === 0
                                    implicitWidth: 220
                                    implicitHeight: 38
                                    onClicked: { window.focusZone = 1; window.contentIndex = 0 }
                                    onActivated: function(index) {
                                        window.focusZone = 1
                                        window.contentIndex = 0
                                        const rows = window.filteredProfileOptions
                                        if (index >= 0 && index < rows.length)
                                            controller.selectControlProfile(rows[index].id)
                                    }
                                }
                                GButton {
                                    objectName: "profileNewButton"
                                    text: "Новый"
                                    selected: window.focusZone === 1 && window.currentPage === "Управление" && window.contentIndex === 1
                                    implicitWidth: 88
                                    implicitHeight: 38
                                    onClicked: { window.focusZone = 1; window.contentIndex = 1; window.activateControl(1) }
                                }
                                GButton {
                                    objectName: "profileDeleteButton"
                                    text: "Удалить"
                                    enabled: controller.controlProfileDeletable
                                    selected: window.focusZone === 1 && window.currentPage === "Управление" && window.contentIndex === 2
                                    implicitWidth: 88
                                    implicitHeight: 38
                                    onClicked: { window.focusZone = 1; window.contentIndex = 2; window.activateControl(2) }
                                }
                                GRadioButton {
                                    objectName: "deviceTypeKeyboardRadio"
                                    text: "Клавиатура"
                                    checked: window.profileFilter === "keyboard"
                                    selected: window.focusZone === 1 && window.currentPage === "Управление" && window.contentIndex === 3
                                    onClicked: {
                                        window.focusZone = 1
                                        window.contentIndex = 3
                                        window.profileFilter = "keyboard"
                                    }
                                }
                                GRadioButton {
                                    objectName: "deviceTypeGamepadRadio"
                                    text: "Геймпад"
                                    checked: window.profileFilter === "gamepad"
                                    selected: window.focusZone === 1 && window.currentPage === "Управление" && window.contentIndex === 4
                                    onClicked: {
                                        window.focusZone = 1
                                        window.contentIndex = 4
                                        window.profileFilter = "gamepad"
                                    }
                                }
                            }
                            RowLayout {
                                Layout.fillWidth: true; spacing: 5
                                GButton {
                                    text: "Сбросить раскладку"
                                    selected: window.focusZone === 1 && window.currentPage === "Управление" && window.contentIndex === 5
                                    implicitWidth: 190
                                    implicitHeight: 38
                                    onClicked: { window.focusZone = 1; window.contentIndex = 5; controller.resetActionBindings() }
                                }
                                GButton {
                                    text: "Сохранить"
                                    enabled: (controller.controlsDirty || controller.actionBindingsDirty) && controller.controlConflicts.length === 0 && controller.actionBindingConflicts.length === 0 && !controller.gameActive
                                    selected: window.focusZone === 1 && window.currentPage === "Управление" && window.contentIndex === 6
                                    implicitWidth: 120
                                    implicitHeight: 38
                                    onClicked: { window.focusZone = 1; window.contentIndex = 6; controller.saveInputSettings() }
                                }
                                Item { Layout.fillWidth: true }
                            }
                            Text {
                                objectName: "controlsErrorText"
                                visible: controller.controlsError.length > 0 || controller.controlConflicts.length > 0
                                text: controller.controlsError.length ? controller.controlsError : "Конфликты: " + controller.controlConflicts.join("; ")
                                color: "#d58a81"; wrapMode: Text.WordWrap; Layout.fillWidth: true
                            }
                            Text {
                                objectName: "actionBindingsErrorText"
                                visible: window.controlTab === "Назначения" && controller.actionBindingsError.length > 0
                                text: controller.actionBindingsError
                                color: "#d58a81"; wrapMode: Text.WordWrap; Layout.fillWidth: true
                            }
                            Text {
                                objectName: "actionBindingConflictsText"
                                visible: window.controlTab === "Назначения" && controller.actionBindingConflicts.length > 0
                                text: "Конфликты: " + controller.actionBindingConflicts.join("; ")
                                color: "#d58a81"; wrapMode: Text.WordWrap; Layout.fillWidth: true
                            }
                            Text {
                                objectName: "actionBindingsMessageText"
                                visible: window.controlTab === "Назначения" && controller.actionBindingsMessage.length > 0
                                text: controller.actionBindingsMessage
                                color: "#b9c982"; wrapMode: Text.WordWrap; Layout.fillWidth: true
                            }
                            ListView {
                                id: controlBindingsList
                                objectName: "controlBindingsList"
                                visible: window.controlTab === "Назначения"
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                spacing: 10
                                model: controller.actionBindingSections
                                ScrollBar.vertical: ScrollBar {
                                    id: bindingsScrollBar
                                    objectName: "controlBindingsScrollBar"
                                    policy: ScrollBar.AsNeeded
                                    width: 8
                                    background: Rectangle {
                                        implicitWidth: 8
                                        radius: 3
                                        color: "#100a0b"
                                        border.color: "#392326"
                                    }
                                    contentItem: Rectangle {
                                        implicitWidth: 6
                                        radius: 3
                                        color: bindingsScrollBar.pressed ? "#ffe2a0" : "#c9a45c"
                                    }
                                }
                                property real keepContentY: 0
                                property bool restoringScroll: false
                                onContentYChanged: {
                                    if (!restoringScroll && contentY > 0)
                                        keepContentY = contentY
                                }
                                onMovementEnded: {
                                    if (!restoringScroll)
                                        keepContentY = contentY
                                }
                                onModelChanged: {
                                    const target = keepContentY
                                    if (target > 0) {
                                        restoringScroll = true
                                        Qt.callLater(function() {
                                            if (controlBindingsList.contentY === 0 && target > 0 && controlBindingsList.height > 0)
                                                controlBindingsList.contentY = Math.min(target, Math.max(0, controlBindingsList.contentHeight - controlBindingsList.height))
                                            controlBindingsList.restoringScroll = false
                                        })
                                    }
                                }
                                Connections {
                                    target: window
                                    function onContentIndexChanged() {
                                        if (window.currentPage !== "Управление" || window.focusZone !== 1 ||
                                                window.controlTab !== "Назначения" || window.contentIndex < 9)
                                            return
                                        if (window.contentIndex >= window.mouseControlBase &&
                                                window.contentIndex < window.mouseControlBase + 4) {
                                            const bottom = Math.max(0, controlBindingsList.contentHeight - controlBindingsList.height)
                                            controlBindingsList.keepContentY = bottom
                                            controlBindingsList.positionViewAtEnd()
                                            controlBindingsList.contentY = bottom
                                            return
                                        }
                                        const actionIndex = window.contentIndex - 9
                                        let offset = 0
                                        for (let i = 0; i < controller.actionBindingSections.length; ++i) {
                                            const actions = controller.actionBindingSections[i].actions
                                            if (actionIndex < offset + actions.length) {
                                                const sectionIndex = i
                                                controlBindingsList.keepContentY = 0
                                                controlBindingsList.positionViewAtIndex(sectionIndex, ListView.Beginning)
                                                const tryScroll = function(retries) {
                                                    if (window.currentPage !== "Управление" || window.focusZone !== 1 ||
                                                            window.controlTab !== "Назначения" ||
                                                            window.contentIndex !== 9 + actionIndex)
                                                        return
                                                    const item = window.findVisualByName(controlBindingsList.contentItem,
                                                                                          "binding-" + actionIndex)
                                                    if (!item && retries > 0) {
                                                        Qt.callLater(function() { tryScroll(retries - 1) })
                                                        return
                                                    }
                                                    if (!item) return
                                                    window.scrollItemIntoView(controlBindingsList, item, 12)
                                                    controlBindingsList.keepContentY = controlBindingsList.contentY
                                                }
                                                Qt.callLater(function() { tryScroll(3) })
                                                break
                                            }
                                            offset += actions.length
                                        }
                                    }
                                }
                                delegate: GPanel {
                                    required property var modelData
                                    width: ListView.view.width
                                    height: 76 + modelData.actions.length * 38
                                    ColumnLayout {
                                        anchors.fill: parent
                                        anchors.margins: 10
                                        spacing: 4
                                        Text {
                                            text: modelData.label
                                            color: "#e0c47e"
                                            font.pixelSize: 16
                                        }
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 8
                                            Text { text: "Действие"; color: "#a99e8e"; font.pixelSize: 11; Layout.fillWidth: true }
                                            Text { text: "Ввод"; color: "#a99e8e"; font.pixelSize: 11; Layout.alignment: Qt.AlignRight }
                                        }
                                        Repeater {
                                            model: modelData.actions
                                            delegate: RowLayout {
                                                required property var modelData
                                                required property int index
                                                Layout.fillWidth: true
                                                height: 32
                                                spacing: 7
                                                Text {
                                                    text: modelData.label
                                                    color: "#d8cfc0"
                                                    font.pixelSize: 13
                                                    Layout.fillWidth: true
                                                    elide: Text.ElideRight
                                                }
                                                GButton {
                                                    objectName: "binding-" + modelData.index
                                                    text: modelData.tokenLabel
                                                    implicitWidth: 263
                                                    implicitHeight: 32
                                                    selected: window.focusZone === 1 && window.currentPage === "Управление" &&
                                                              window.controlTab === "Назначения" && window.contentIndex === 9 + modelData.index
                                                    onClicked: {
                                                        window.focusZone = 1
                                                        window.contentIndex = 9 + modelData.index
                                                        controller.startCapture("action:" + modelData.id, controller.controlCaptureKind)
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                                footer: GPanel {
                                    objectName: "mouseSettingsPanel"
                                    visible: window.controlTab === "Назначения"
                                    width: controlBindingsList.width
                                    height: mousePanelContent.implicitHeight + 16
                                    ColumnLayout {
                                        id: mousePanelContent
                                        anchors.fill: parent
                                        anchors.margins: 8
                                        spacing: 3
                                        Text { text: "МЫШЬ · ОБЗОР КАМЕРОЙ"; color: "#e0c47e"; font.pixelSize: 13 }
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 8
                                            Text {
                                                text: "Чувствительность · " + Number(controller.mouseSensitivity).toFixed(4)
                                                color: "#d8cfc0"
                                                Layout.preferredWidth: 210
                                            }
                                            GSlider {
                                                objectName: "mouseSensitivitySlider"
                                                Layout.fillWidth: true
                                                from: 0.0001; to: 1.0; stepSize: 0.0001
                                                modelValue: controller.mouseSensitivity
                                                selectedIndex: window.mouseControlBase
                                                selected: window.focusZone === 1 && window.currentPage === "Управление" &&
                                                          window.controlTab === "Назначения" && window.contentIndex === window.mouseControlBase
                                                onCommitRequested: function(value) {
                                                    window.focusZone = 1
                                                    window.contentIndex = window.mouseControlBase
                                                    controller.setMouseSettings(Math.round(value * 10000) / 10000, controller.mouseInvertX, controller.mouseInvertY, controller.mouseCenterRate)
                                                }
                                            }
                                        }
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 8
                                            Text {
                                                text: "Центрирование · " + Number(controller.mouseCenterRate).toFixed(2)
                                                color: "#d8cfc0"
                                                Layout.preferredWidth: 210
                                            }
                                            GSlider {
                                                objectName: "mouseCenterRateSlider"
                                                Layout.fillWidth: true
                                                from: 0; to: 1; stepSize: 0.01
                                                modelValue: controller.mouseCenterRate
                                                selectedIndex: window.mouseControlBase + 1
                                                selected: window.focusZone === 1 && window.currentPage === "Управление" &&
                                                          window.controlTab === "Назначения" && window.contentIndex === window.mouseControlBase + 1
                                                onCommitRequested: function(value) {
                                                    window.focusZone = 1
                                                    window.contentIndex = window.mouseControlBase + 1
                                                    controller.setMouseSettings(controller.mouseSensitivity, controller.mouseInvertX, controller.mouseInvertY, Math.round(value * 100) / 100)
                                                }
                                            }
                                        }
                                        RowLayout {
                                            spacing: 6
                                            GButton {
                                                objectName: "mouseInvertXButton"
                                                text: "Инверсия X: " + (controller.mouseInvertX ? "вкл" : "выкл")
                                                implicitHeight: 28
                                                selected: window.focusZone === 1 && window.currentPage === "Управление" &&
                                                          window.controlTab === "Назначения" && window.contentIndex === window.mouseControlBase + 2
                                                onClicked: {
                                                    window.focusZone = 1
                                                    window.contentIndex = window.mouseControlBase + 2
                                                    controller.setMouseSettings(controller.mouseSensitivity, !controller.mouseInvertX, controller.mouseInvertY, controller.mouseCenterRate)
                                                }
                                            }
                                            GButton {
                                                objectName: "mouseInvertYButton"
                                                text: "Инверсия Y: " + (controller.mouseInvertY ? "вкл" : "выкл")
                                                implicitHeight: 28
                                                selected: window.focusZone === 1 && window.currentPage === "Управление" &&
                                                          window.controlTab === "Назначения" && window.contentIndex === window.mouseControlBase + 3
                                                onClicked: {
                                                    window.focusZone = 1
                                                    window.contentIndex = window.mouseControlBase + 3
                                                    controller.setMouseSettings(controller.mouseSensitivity, controller.mouseInvertX, !controller.mouseInvertY, controller.mouseCenterRate)
                                                }
                                            }
                                        }
                                        Text {
                                            objectName: "mouseErrorText"
                                            text: controller.mouseError
                                            visible: text.length > 0
                                            color: "#d58a81"
                                            wrapMode: Text.WordWrap
                                            Layout.fillWidth: true
                                        }
                                    }
                                }
                            }
                            Flickable {
                                id: controlDiagnosticsScroll
                                objectName: "controlDiagnosticsScroll"
                                visible: window.controlTab === "Диагностика"
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                contentWidth: width
                                contentHeight: diagnosticsContent.implicitHeight
                                boundsBehavior: Flickable.StopAtBounds
                                Connections {
                                    target: window
                                    function onContentIndexChanged() {
                                        if (window.currentPage !== "Управление" || window.focusZone !== 1 ||
                                                window.controlTab !== "Диагностика" ||
                                                window.contentIndex < 9 || window.contentIndex > 23)
                                            return
                                        let targetName = ""
                                        if (window.contentIndex === 9) targetName = "refreshGamepadButton"
                                        else if (window.contentIndex === 10) targetName = "resetAxesButton"
                                        else if (window.contentIndex === 23) targetName = "clearInputLogButton"
                                        else {
                                            const rel = window.contentIndex - 11
                                            const axis = Math.floor(rel / 3)
                                            const part = rel % 3
                                            targetName = (part === 0 ? "axis-deadzone-" :
                                                          part === 1 ? "axis-sensitivity-" : "axis-invert-") + axis
                                        }
                                        const tryScroll = function(retries) {
                                            if (window.currentPage !== "Управление" || window.focusZone !== 1 ||
                                                    window.controlTab !== "Диагностика" ||
                                                    window.contentIndex < 9 || window.contentIndex > 23)
                                                return
                                            const item = window.findVisualByName(controlDiagnosticsScroll.contentItem,
                                                                                  targetName)
                                            if (!item && retries > 0) {
                                                Qt.callLater(function() { tryScroll(retries - 1) })
                                                return
                                            }
                                            if (!item) return
                                            window.scrollItemIntoView(controlDiagnosticsScroll, item, 12)
                                        }
                                        Qt.callLater(function() { tryScroll(3) })
                                    }
                                }
                                ColumnLayout {
                                    id: diagnosticsContent
                                    width: controlDiagnosticsScroll.width
                                    spacing: 8
                                    GPanel {
                                        objectName: "inputDevicePanel"
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 58
                                        ColumnLayout {
                                            id: inputDeviceContent
                                            anchors.fill: parent
                                            anchors.margins: 8
                                            spacing: 3
                                            Text { text: "Устройство ввода"; color: "#e0c47e"; font.pixelSize: 12 }
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 8
                                                Rectangle {
                                                    implicitWidth: 132
                                                    implicitHeight: 22
                                                    Layout.preferredWidth: 132
                                                    Layout.preferredHeight: 22
                                                    color: "#2a181b"
                                                    border.color: "#806343"
                                                    radius: 3
                                                    Text {
                                                        anchors.verticalCenter: parent.verticalCenter
                                                        anchors.left: parent.left
                                                        anchors.leftMargin: 7
                                                        text: controller.gamepadSourceLabel
                                                        color: "#e8decd"
                                                        font.pixelSize: 11
                                                    }
                                                }
                                                Text {
                                                    text: "Статус: " + (controller.gamepadConnected ? "подключено" : "не подключено")
                                                    color: controller.gamepadConnected ? "#b9c982" : "#a99e8e"
                                                    font.pixelSize: 11
                                                }
                                                Text {
                                                    text: "Тип: " + (controller.gamepadConnected ? "Gamepad" : "—")
                                                    color: "#d8cfc0"
                                                    font.pixelSize: 11
                                                }
                                                Item { Layout.fillWidth: true }
                                                GButton {
                                                    objectName: "refreshGamepadButton"
                                                    text: "Обновить"
                                                    implicitWidth: 104
                                                    implicitHeight: 22
                                                    Layout.preferredWidth: 104
                                                    Layout.preferredHeight: 22
                                                    selected: window.focusZone === 1 && window.currentPage === "Управление" &&
                                                              window.controlTab === "Диагностика" && window.contentIndex === 9
                                                    onClicked: { window.focusZone = 1; window.contentIndex = 9; controller.refreshGamepad() }
                                                }
                                            }
                                        }
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 210
                                        spacing: 8
                                        GPanel {
                                            objectName: "inputTestPanel"
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            Layout.preferredHeight: 210
                                            ColumnLayout {
                                                id: inputTestContent
                                                anchors.fill: parent
                                                anchors.margins: 8
                                                spacing: 4
                                                Text { text: "Проверка ввода"; color: "#e0c47e"; font.pixelSize: 13 }
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    Layout.fillHeight: true
                                                    spacing: 5
                                                    ColumnLayout {
                                                        spacing: 4
                                                        GridLayout {
                                                            columns: 4
                                                            columnSpacing: 4
                                                            rowSpacing: 4
                                                            Repeater {
                                                                model: [
                                                                    {token:"L2",label:"L2"}, {token:"L1",label:"L1"}, {token:"R1",label:"R1"}, {token:"R2",label:"R2"},
                                                                    {token:"SELECT",label:"SELECT"}, {token:"START",label:"START"}, {token:"L3",label:"L3"}, {token:"R3",label:"R3"},
                                                                    {token:"TRIANGLE",label:"Triangle/Y"}, {token:"SQUARE",label:"Square/X"}, {token:"CROSS",label:"Cross/A"}, {token:"CIRCLE",label:"Circle/B"},
                                                                    {token:"DPAD_UP",label:"↑"}, {token:"DPAD_LEFT",label:"←"}, {token:"DPAD_DOWN",label:"↓"}, {token:"DPAD_RIGHT",label:"→"}
                                                                ]
                                                                delegate: Rectangle {
                                                                    required property var modelData
                                                                    objectName: "inputTest-" + modelData.token
                                                                    readonly property bool active: controller.gamepadPressedTokens.indexOf(modelData.token) >= 0
                                                                     width: 64; height: 30
                                                                     Layout.preferredWidth: 64
                                                                    Layout.preferredHeight: 30
                                                                    radius: 3
                                                                    color: active ? "#6a1f2b" : "#2a181b"
                                                                    border.color: active ? "#c9a45c" : "#806343"
                                                                    Text {
                                                                        anchors.centerIn: parent
                                                                        text: parent.modelData.label
                                                                        color: "#e8d6ae"
                                                                        font.pixelSize: 9
                                                                    }
                                                                }
                                                            }
                                                        }
                                                        Repeater {
                                                            model: [
                                                                {label:"L2", value: controller.gamepadLeftTrigger},
                                                                {label:"R2", value: controller.gamepadRightTrigger}
                                                            ]
                                                            delegate: RowLayout {
                                                                required property var modelData
                                                                spacing: 3
                                                                Text { text: modelData.label; color: "#d8cfc0"; font.pixelSize: 9; Layout.preferredWidth: 16 }
                                                                Text { text: Number(modelData.value).toFixed(2); color: "#a99e8e"; font.pixelSize: 9; Layout.preferredWidth: 25 }
                                                                Rectangle {
                                                                    Layout.preferredWidth: 173
                                                                    Layout.preferredHeight: 6
                                                                    radius: 3
                                                                    color: "#100a0b"
                                                                    border.color: "#806343"
                                                                    Rectangle {
                                                                        width: parent.width * Math.max(0, Math.min(1, modelData.value))
                                                                        height: parent.height
                                                                        radius: parent.radius
                                                                        color: "#c9a45c"
                                                                    }
                                                                }
                                                            }
                                                        }
                                                    }
                                                    RowLayout {
                                                        spacing: 3
                                                        Repeater {
                                                            model: [
                                                                {label:"Левый стик", x: controller.gamepadLeftX, y: controller.gamepadLeftY},
                                                                {label:"Правый стик", x: controller.gamepadRightX, y: controller.gamepadRightY}
                                                            ]
                                                            delegate: ColumnLayout {
                                                                required property var modelData
                                                                spacing: 1
                                                                Text {
                                                                    text: modelData.label
                                                                    color: "#a99e8e"
                                                                    font.pixelSize: 9
                                                                    Layout.alignment: Qt.AlignHCenter
                                                                }
                                                                Rectangle {
                                                                    width: 52; height: 52
                                                                    Layout.preferredWidth: 52
                                                                    Layout.preferredHeight: 52
                                                                    radius: 26
                                                                    color: "#100a0b"
                                                                    border.color: "#806343"
                                                                    Layout.alignment: Qt.AlignHCenter
                                                                    Rectangle {
                                                                        width: 8; height: 8; radius: 4
                                                                        color: "#e0c47e"
                                                                        x: Math.max(1, Math.min(parent.width - width - 1,
                                                                              (parent.width - width) / 2 + Math.max(-1, Math.min(1, modelData.x)) * (parent.width - width) / 2))
                                                                        y: Math.max(1, Math.min(parent.height - height - 1,
                                                                              (parent.height - height) / 2 + Math.max(-1, Math.min(1, modelData.y)) * (parent.height - height) / 2))
                                                                    }
                                                                }
                                                                Text {
                                                                    text: "X: " + Number(modelData.x).toFixed(2) + "\nY: " + Number(modelData.y).toFixed(2)
                                                                    color: "#d8cfc0"
                                                                    font.pixelSize: 9
                                                                    horizontalAlignment: Text.AlignHCenter
                                                                    Layout.alignment: Qt.AlignHCenter
                                                                }
                                                            }
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                        GPanel {
                                            objectName: "axisCalibrationPanel"
                                            Layout.fillWidth: true
                                            Layout.fillHeight: true
                                            Layout.preferredHeight: 210
                                            ColumnLayout {
                                                id: axisCalibrationContent
                                                anchors.fill: parent
                                                anchors.margins: 8
                                                spacing: 3
                                                Text { text: "Калибровка осей"; color: "#e0c47e"; font.pixelSize: 13 }
                                                RowLayout {
                                                    Layout.fillWidth: true
                                                    spacing: 3
                                                    Text { text: "Ось"; color: "#a99e8e"; font.pixelSize: 10; Layout.preferredWidth: 70 }
                                                    Text { text: "Мёртвая зона"; color: "#a99e8e"; font.pixelSize: 10; Layout.preferredWidth: 90 }
                                                    Text { text: "Чувств."; color: "#a99e8e"; font.pixelSize: 10; Layout.preferredWidth: 90 }
                                                    Text { text: "Инверсия"; color: "#a99e8e"; font.pixelSize: 10; Layout.preferredWidth: 56 }
                                                }
                                                Repeater {
                                                    model: controller.controlAxes
                                                    delegate: RowLayout {
                                                        required property var modelData
                                                        required property int index
                                                        spacing: 3
                                                        readonly property string axisLabel: ["Левый X", "Левый Y", "Правый X", "Правый Y"][index] || modelData.label
                                                        Text {
                                                            text: axisLabel
                                                            color: "#d8cfc0"
                                                            font.pixelSize: 10
                                                            Layout.preferredWidth: 70
                                                            elide: Text.ElideRight
                                                        }
                                                        Rectangle {
                                                            objectName: "axis-deadzone-" + index
                                                            readonly property bool isSelected: window.focusZone === 1 && window.currentPage === "Управление" &&
                                                                                               window.controlTab === "Диагностика" && window.contentIndex === 11 + index * 3
                                                            Layout.preferredWidth: 90
                                                            Layout.preferredHeight: 28
                                                            color: "#2a181b"
                                                            border.color: isSelected ? "#ffe2a0" : "#806343"
                                                            border.width: isSelected ? 2 : 1
                                                            radius: 3
                                                            Text {
                                                                anchors.centerIn: parent
                                                                text: "− " + Number(modelData.deadzone).toFixed(2) + " +"
                                                                color: "#e8decd"
                                                                font.pixelSize: 10
                                                            }
                                                            MouseArea {
                                                                anchors.left: parent.left
                                                                width: parent.width / 2
                                                                height: parent.height
                                                                onClicked: {
                                                                    window.focusZone = 1
                                                                    window.contentIndex = 11 + index * 3
                                                                    controller.adjustAxisDeadzone(index, false)
                                                                }
                                                            }
                                                            MouseArea {
                                                                anchors.right: parent.right
                                                                width: parent.width / 2
                                                                height: parent.height
                                                                onClicked: {
                                                                    window.focusZone = 1
                                                                    window.contentIndex = 11 + index * 3
                                                                    controller.adjustAxisDeadzone(index, true)
                                                                }
                                                            }
                                                        }
                                                        Rectangle {
                                                            objectName: "axis-sensitivity-" + index
                                                            readonly property bool isSelected: window.focusZone === 1 && window.currentPage === "Управление" &&
                                                                                               window.controlTab === "Диагностика" && window.contentIndex === 12 + index * 3
                                                            Layout.preferredWidth: 90
                                                            Layout.preferredHeight: 28
                                                            color: "#2a181b"
                                                            border.color: isSelected ? "#ffe2a0" : "#806343"
                                                            border.width: isSelected ? 2 : 1
                                                            radius: 3
                                                            Text {
                                                                anchors.centerIn: parent
                                                                text: "− " + Number(modelData.sensitivity).toFixed(1) + " +"
                                                                color: "#e8decd"
                                                                font.pixelSize: 10
                                                            }
                                                            MouseArea {
                                                                anchors.left: parent.left
                                                                width: parent.width / 2
                                                                height: parent.height
                                                                onClicked: {
                                                                    window.focusZone = 1
                                                                    window.contentIndex = 12 + index * 3
                                                                    controller.adjustAxisSensitivity(index, false)
                                                                }
                                                            }
                                                            MouseArea {
                                                                anchors.right: parent.right
                                                                width: parent.width / 2
                                                                height: parent.height
                                                                onClicked: {
                                                                    window.focusZone = 1
                                                                    window.contentIndex = 12 + index * 3
                                                                    controller.adjustAxisSensitivity(index, true)
                                                                }
                                                            }
                                                        }
                                                        GButton {
                                                            objectName: "axis-invert-" + index
                                                            text: modelData.invert ? "Да" : "Нет"
                                                            implicitWidth: 56
                                                            implicitHeight: 28
                                                            Layout.preferredWidth: 56
                                                            Layout.preferredHeight: 28
                                                            selected: window.focusZone === 1 && window.currentPage === "Управление" &&
                                                                      window.controlTab === "Диагностика" && window.contentIndex === 13 + index * 3
                                                            onClicked: {
                                                                window.focusZone = 1
                                                                window.contentIndex = 13 + index * 3
                                                                controller.setAxisInvert(index, !modelData.invert)
                                                            }
                                                        }
                                                    }
                                                }
                                                GButton {
                                                    objectName: "resetAxesButton"
                                                    text: "Сбросить настройки осей"
                                                    implicitWidth: 190
                                                    implicitHeight: 30
                                                    Layout.preferredWidth: 190
                                                    Layout.preferredHeight: 30
                                                    selected: window.focusZone === 1 && window.currentPage === "Управление" &&
                                                              window.controlTab === "Диагностика" && window.contentIndex === 10
                                                    onClicked: { window.focusZone = 1; window.contentIndex = 10; controller.resetControlAxes() }
                                                }
                                            }
                                        }
                                    }
                                    GPanel {
                                        objectName: "inputEventLogPanel"
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: 118
                                        ColumnLayout {
                                            id: inputEventLogContent
                                            anchors.fill: parent
                                            anchors.margins: 8
                                            spacing: 3
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 6
                                                Text { text: "Журнал событий ввода"; color: "#e0c47e"; font.pixelSize: 13; Layout.fillWidth: true }
                                                GButton {
                                                    objectName: "clearInputLogButton"
                                                    text: "Очистить"
                                                    implicitWidth: 100
                                                    implicitHeight: 24
                                                    Layout.preferredWidth: 100
                                                    Layout.preferredHeight: 24
                                                    selected: window.focusZone === 1 && window.currentPage === "Управление" &&
                                                              window.controlTab === "Диагностика" && window.contentIndex === 23
                                                    onClicked: { window.focusZone = 1; window.contentIndex = 23; controller.clearGamepadEventLog() }
                                                }
                                            }
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 6
                                                Text { text: "Время"; color: "#a99e8e"; font.pixelSize: 11; Layout.preferredWidth: 90 }
                                                Text { text: "Устройство"; color: "#a99e8e"; font.pixelSize: 11; Layout.preferredWidth: 130 }
                                                Text { text: "Событие"; color: "#a99e8e"; font.pixelSize: 11; Layout.fillWidth: true }
                                                Text { text: "Значение"; color: "#a99e8e"; font.pixelSize: 11; Layout.preferredWidth: 100 }
                                            }
                                            ListView {
                                                id: inputEventLogList
                                                objectName: "inputEventLogList"
                                                visible: controller.gamepadEventLog.length > 0
                                                Layout.fillWidth: true
                                                Layout.preferredHeight: 54
                                                clip: true
                                                model: controller.gamepadEventLog
                                                spacing: 3
                                                onCountChanged: positionViewAtEnd()
                                                delegate: RowLayout {
                                                    required property var modelData
                                                    required property int index
                                                    width: ListView.view.width
                                                    height: 20
                                                    spacing: 6
                                                    Text { text: modelData.time; color: "#d8cfc0"; font.pixelSize: 12; Layout.preferredWidth: 90; elide: Text.ElideRight }
                                                    Text { text: modelData.device; color: "#d8cfc0"; font.pixelSize: 12; Layout.preferredWidth: 130; elide: Text.ElideRight }
                                                    Text { text: modelData.event; color: "#d8cfc0"; font.pixelSize: 12; Layout.fillWidth: true; elide: Text.ElideRight }
                                                    Text { text: modelData.value; color: "#d8cfc0"; font.pixelSize: 12; Layout.preferredWidth: 100; elide: Text.ElideRight }
                                                }
                                            }
                                            Text {
                                                text: "Событий пока нет"
                                                visible: controller.gamepadEventLog.length === 0
                                                color: "#a99e8e"
                                                font.pixelSize: 12
                                                horizontalAlignment: Text.AlignHCenter
                                                verticalAlignment: Text.AlignVCenter
                                                Layout.fillWidth: true
                                                Layout.fillHeight: true
                                            }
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
                                Text { text: "Оверлей производительности"; color: "#e0c47e"; font.pixelSize: 18 }
                                Text {
                                    objectName: "perfOverlayHint"
                                    text: "Применяется при следующем запуске игры. F9 в игре циклически переключает уровни без записи в конфиг; профайлер включает дорогие счётчики и добавляет накладные расходы."
                                    color: "#a99e8e"
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }
                                Text {
                                    objectName: "perfOverlayDescription"
                                    text: window.perfOverlayDescriptionText
                                    visible: text.length > 0
                                    color: "#d8cfc0"
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }
                                Repeater {
                                    objectName: "perfOverlayOptions"
                                    model: controller.perfOverlayOptions
                                    delegate: GButton {
                                        required property var modelData
                                        required property int index
                                        objectName: "perfOverlayOption-" + index
                                        text: (modelData.value === controller.perfOverlay ? "✓  " : "") + modelData.label
                                        Layout.fillWidth: true
                                        implicitHeight: 38
                                        enabled: !(controller.gameActive || controller.buildActive)
                                        current: modelData.value === controller.perfOverlay
                                        selected: window.focusZone === 1 && window.currentPage === "Графика" && window.contentIndex === index
                                        onClicked: {
                                            window.focusZone = 1
                                            window.contentIndex = index
                                            controller.setPerfOverlay(modelData.value)
                                        }
                                    }
                                }
                                Text {
                                    objectName: "graphicsErrorText"
                                    text: controller.graphicsError
                                    visible: text.length > 0
                                    color: "#d58a81"
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }
                                Text {
                                    text: "Пункты станут доступны после поддержки движком."
                                    color: "#a99e8e"
                                    wrapMode: Text.WordWrap
                                    Layout.fillWidth: true
                                }
                                Repeater {
                                    objectName: "graphicsOptions"
                                    model: ["Режим окна","Монитор","Разрешение","Пропорции","Внутренний масштаб","Вертикальная синхронизация","Фильтрация текстур"]
                                    delegate: GButton {
                                        required property string modelData
                                        required property int index
                                        objectName: "graphicsOption-" + index
                                        text: modelData + " — Пока не поддерживается движком"
                                        enabled: false
                                        selected: false
                                        Layout.fillWidth: true
                                        implicitHeight: 38
                                    }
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

    Rectangle {
        objectName: "newProfileDialogOverlay"
        anchors.fill: parent
        visible: window.newProfileDialogOpen
        z: 35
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
            height: Math.min(parent.height - 60, 360)
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 24
                spacing: 12
                Text {
                    text: "Из какого профиля по умолчанию создать?"
                    color: "#e0c47e"
                    font.family: window.serif
                    font.pixelSize: 22
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                Text {
                    text: "Новый профиль получит выбранное устройство, назначения и настройки осей."
                    color: "#d8cfc0"
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                Repeater {
                    model: controller.defaultControlProfileOptions
                    delegate: GButton {
                        required property var modelData
                        required property int index
                        objectName: "newProfileChoice-" + index
                        Layout.fillWidth: true
                        text: modelData.label
                        selected: window.newProfileChoiceIndex === index
                        onClicked: window.chooseNewProfile(index)
                    }
                }
                Item { Layout.fillHeight: true }
                GButton {
                    objectName: "newProfileCancelButton"
                    text: "Отмена"
                    selected: false
                    Layout.alignment: Qt.AlignRight
                    onClicked: window.closeNewProfileDialog()
                }
            }
        }
    }

}
