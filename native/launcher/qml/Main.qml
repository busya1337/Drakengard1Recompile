import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: window
    objectName: "launcherWindow"
    width: 1280
    height: 800
    minimumWidth: 960
    minimumHeight: 640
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
    property bool suppressNextKey: false
    property bool committingInlinePath: false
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
    }
    function openSetupWizard() {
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
        mainColumn.forceActiveFocus()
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
        if (pathEditing) {
            restoreKeyboardFocus()
        }
        if (controller.browserOpen) {
            if (action === 0) browserList.currentIndex = browserList.currentIndex <= 0 ? 0 : browserList.currentIndex - 1
            else if (action === 1) browserList.currentIndex = Math.min(controller.browserEntries.length - 1, browserList.currentIndex + 1)
            else if (action === 2) controller.browserUp()
            else if (action === 4) controller.browserEnter(browserList.currentIndex)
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
        else if (action === 4 && controls.length) activateMainControl(contentIndex)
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
        controller.saveUiGeometry(width, height)
    }
    Connections {
        target: controller
        function onGamepadAction(action) { window.handleGamepadAction(action) }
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
            window.showNormal()
            window.requestActivate()
        }
        function onGameFailed(message) { window.showNormal() }
    }

    ColumnLayout {
        id: mainColumn
        objectName: "mainColumn"
        focus: true
        Keys.priority: Keys.AfterItem
        Keys.onPressed: function(event) {
            if (window.suppressNextKey) { window.suppressNextKey = false; event.accepted = true; return }
            if (window.pathEditing) { event.accepted = true; return }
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
            enabled: !(window.wizardOpen || controller.browserOpen)
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            GPanel {
                Layout.preferredWidth: 260
                Layout.fillHeight: true
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 20
                    spacing: 9
                    Text {
                        text: "DRAKENGARD"
                        color: "#c9a45c"
                        font.family: window.serif
                        font.pixelSize: 24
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
                        font.pixelSize: 29
                    }
                    Rectangle { Layout.fillWidth: true; height: 1; color: "#94784a" }
                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        ColumnLayout {
                            anchors.fill: parent
                            spacing: 13
                            visible: !controller.configValid
                            Text {
                                objectName: "configErrorText"
                                text: "Установка неполная\n\n" + controller.configError + "\n\nПроверьте Drakengard.ini рядом с файлами игры."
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
                            visible: controller.configValid && ["Управление", "Графика", "Звук", "Сохранения", "Модификации", "О проекте"].indexOf(window.currentPage) >= 0
                            Text {
                                text: window.currentPage === "Управление"
                                    ? "Настройка управления появится на следующем этапе.\nУправление камерой мышью — отдельная будущая функция."
                                    : window.currentPage === "Модификации"
                                      ? "Поддержка модификаций будет отдельным обновлением."
                                      : window.currentPage === "О проекте"
                                        ? "Версия " + controller.appVersion + "\nПрофиль PAL RU SLES-52322 1.01\nЭкспериментальная сборка.\nДругие языки — в будущих обновлениях."
                                        : "Настройки появятся в следующих этапах."
                                color: "#d8cfc0"
                                font.family: window.serif
                                font.pixelSize: 18
                                wrapMode: Text.WordWrap
                            }
                        }
                    }
                }
            }
        }
        GPanel {
            objectName: "bottomBar"
            enabled: !(window.wizardOpen || controller.browserOpen)
            Layout.fillWidth: true
            Layout.preferredHeight: 72
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 20
                anchors.rightMargin: 20
                spacing: 16
                Text {
                    text: "v" + controller.appVersion + "  ·  " + controller.gamepadStatus
                    color: "#aaa08f"
                    font.pixelSize: 12
                    Layout.preferredWidth: 260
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
                    implicitWidth: 180
                    implicitHeight: 52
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
                Text { text: "Выбор файла · " + controller.browserMode.toUpperCase(); color: "#e0c47e"; font.family: window.serif; font.pixelSize: 23 }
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
                Text { text: "Введите папку вручную или выберите её из списка."; color: "#a99e8e"; font.pixelSize: 12 }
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
                    GButton { text: "Отмена"; selected: false; onClicked: controller.browserCancel() }
                }
            }
        }
    }

}
