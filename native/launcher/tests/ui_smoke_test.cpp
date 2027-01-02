#include "LauncherController.h"
#include "../saves/tests/save_fixture.h"
#include "../saves/Ps2MemoryCard.h"
#include <QtTest>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickItem>
#include <QQuickStyle>
#include <QFileInfo>
#include <QRegularExpression>
#include <utility>
#include <limits>
#ifndef Q_OS_WIN
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {
QStringList qmlProblems;
struct ScopedEnvironment {
    QByteArray key, oldValue;
    bool existed;
    ScopedEnvironment(const char* name, const char* value)
        : key(name), oldValue(qgetenv(name)), existed(qEnvironmentVariableIsSet(name)) { qputenv(key, value); }
    ~ScopedEnvironment() { if (existed) qputenv(key, oldValue); else qunsetenv(key); }
};
void messageHandler(QtMsgType type, const QMessageLogContext&, const QString& message) {
    // QtQuick.Dialogs' offscreen FolderListModel warning is internal to Qt, not launcher QML.
    if (type == QtWarningMsg &&
        (message.contains("QFontDatabase: Cannot find font directory") ||
         message.contains("Note that Qt no longer ships fonts") ||
         message.contains("endResetModel called on QQuickFolderListModel") &&
             message.contains("without calling beginResetModel first")))
        return;
    if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)
        qmlProblems.push_back(message);
}
bool writeFile(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
QString hash(const QString& path) {
    QString error;
    return launcher::sha256File(path, &error);
}
struct Fixture {
    QTemporaryDir temp;
    QString root, iso, badIso, elf, subDir;
    launcher::ExpectedHashes expected;
    QByteArray original;
    bool create() {
        if (!temp.isValid()) return false;
        root = temp.path();
        iso = root + "/Образ игры/Диск PAL.iso";
        badIso = root + "/Образ игры/неверный.iso";
        elf = root + "/data/boot.elf";
        subDir = root + "/browse";
        if (!writeFile(iso, QByteArray(32 * 1024 * 1024, 'x')) ||
            !writeFile(badIso, "wrong ISO") ||
            !writeFile(elf, "boot elf fixture") ||
            !writeFile(root + "/Образ игры/Альфа.iso", "another ISO fixture") ||
            !writeFile(subDir + "/выбор.iso", "browser ISO fixture")) return false;
        expected = {hash(elf), hash(iso)};
        return expected.complete();
    }
    QByteArray config(const QString& isoPath, const QString&, const QString&) const {
        return QString("[Config]\nversion=1\n\n[Firmware]\nboot_elf=%1\niso=%2\n"
            "\n[Input]\nversion=1\nactive=default_keyboard\n"
            "\n[Input.profile.default_keyboard]\ndevice=keyboard\n"
            "\n[Input.profile.default_gamepad]\ndevice=gamepad0\n"
            "\n[Audio]\nvolume=5\nlast_volume=5\n\n[Graphics]\nlive_scale=1\n"
            "\n[Launcher]\nwindow_width=1280\nwindow_height=800\n"
            "\n[Saves]\nactive_card=saves/Slot1.ps2\n\n[Debug]\nEXTRA=preserve\n")
            .arg(QDir(root).relativeFilePath(elf), QDir(root).relativeFilePath(isoPath)).toUtf8();
    }
    bool install(const QString& isoPath, const QString&, const QString&) {
        original = config(isoPath, {}, {});
        return writeFile(launcher::GameConfig::configPath(root), original);
    }
};
QObject* loadUi(QQmlApplicationEngine& engine, launcher::LauncherController& controller) {
    engine.rootContext()->setContextProperty("controller", &controller);
    engine.load(QUrl::fromLocalFile(QStringLiteral(QML_SOURCE_DIR "/Main.qml")));
    return engine.rootObjects().isEmpty() ? nullptr : engine.rootObjects().front();
}
void action(launcher::LauncherController& controller, int a) { controller.triggerGamepadAction(a); }
QVariantMap row(const launcher::LauncherController& c, int i) { return c.files().value(i).toMap(); }
QVariantMap actionRow(const launcher::LauncherController& c, const QString& id) {
    for (const auto& value : c.actionBindings()) {
        const auto map = value.toMap();
        if (map.value("id").toString() == id) return map;
    }
    return {};
}
bool captureActionKey(launcher::LauncherController& c, const QString& context,
                      const QString& id, int key) {
    if (!c.selectActionContext(context)) return false;
    c.startCapture("action:" + id, "key");
    if (!c.capturing()) return false;
    c.captureKey(key);
    return !c.capturing();
}
bool captureActionPad(launcher::LauncherController& c, const QString& context,
                      const QString& id, const QString& token) {
    if (!c.selectActionContext(context)) return false;
    c.startCapture("action:" + id, "pad");
    if (!c.capturing()) return false;
    c.capturePadToken(token);
    return !c.capturing();
}
QByteArray readBytes(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}
QString screenshotPath(const QString& name) { return QDir(QCoreApplication::applicationDirPath()).filePath(name); }
}

class UiSmokeTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QQuickStyle::setStyle("Basic"); qInstallMessageHandler(messageHandler); }
    void cleanupTestCase() { qInstallMessageHandler(nullptr); }
    void ps2PickerAndInvalidResponseClose() {
        QTemporaryDir temp; QVERIFY(temp.isValid());
        launcher::LauncherController controller(temp.path(), {});
        QSignalSpy picker(&controller, &launcher::LauncherController::pickerRequested);
        controller.openBrowser("importPs2", temp.path());
        const auto request = picker.takeFirst();
        QCOMPARE(request[0].toString(), QString("importPs2"));
        QCOMPARE(request[2].toString(), QString("Импорт сохранения из .ps2"));
        QCOMPARE(request[3].toStringList(), QStringList{"*.ps2 *.PS2"});
        QVERIFY(!request[4].toBool());
        controller.applyPickedPath("importPs2", QUrl("https://example.invalid/card"));
        QVERIFY(!controller.browserOpen());
        controller.openBrowser("exportPs2Folder", temp.path());
        const auto folderRequest = picker.takeLast();
        QCOMPARE(folderRequest[2].toString(), QString("Экспорт .ps2 в папку"));
        QVERIFY(folderRequest[3].toStringList().isEmpty());
        QVERIFY(folderRequest[4].toBool());
    }
    void missingAndMalformedConfigRefuseLaunch() {
        for (bool malformed : {false, true}) {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            const QByteArray malformedBytes = "[Config]\nversion=bad\n";
            if (malformed) QVERIFY(writeFile(launcher::GameConfig::configPath(dir.path()), malformedBytes));
            launcher::LauncherController controller(dir.path(), {});
            QCOMPARE(controller.configValid(), !malformed);
            if (malformed) {
                QFile before(launcher::GameConfig::configPath(dir.path()));
                QVERIFY(before.open(QIODevice::ReadOnly));
                const QByteArray bytes = before.readAll();
                before.close();
                QVERIFY(!controller.setPerfOverlay("detailed"));
                QVERIFY(!controller.graphicsError().isEmpty());
                QFile after(launcher::GameConfig::configPath(dir.path()));
                QVERIFY(after.open(QIODevice::ReadOnly));
                QCOMPARE(after.readAll(), bytes);
            }
            if (!malformed) QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
            QVERIFY(!controller.ready());
            QQmlApplicationEngine engine;
            qmlProblems.clear();
            auto* root = loadUi(engine, controller);
            QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
            QVERIFY(root->findChild<QObject*>("playButton"));
            QVERIFY(!root->findChild<QObject*>("playButton")->property("enabled").toBool());
            if (malformed) QVERIFY(root->findChild<QObject*>("configErrorText"));
            else QVERIFY(root->property("wizardOpen").toBool());
            controller.launchGame();
            QVERIFY(!controller.launchError().isEmpty());
            QVERIFY(!controller.gameRunning());
            QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
            engine.rootObjects().clear();
        }
    }
    void fixtureVerificationNavigationBrowserAndRapidChanges() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QSignalSpy changed(&controller, &launcher::LauncherController::verificationChanged);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QCOMPARE(row(controller,0)["state"].toString(), "ok");
        QCOMPARE(controller.files().size(), 2);
        QCOMPARE(controller.cachedIsoPath, QDir::cleanPath(QFileInfo(f.iso).absoluteFilePath()));
        QCOMPARE(controller.cachedIsoHash, f.expected.iso);
        controller.setIsoPath("Образ игры/неверный.iso");
        QCOMPARE(controller.isoPath(), f.badIso);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QCOMPARE(row(controller,0)["state"].toString(), "mismatch");
        QVERIFY(row(controller,0)["message"].toString().contains("не соответствует"));
        controller.setIsoPath("Образ игры/Диск PAL.iso");
        QCOMPARE(controller.isoPath(), f.iso);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        QCoreApplication::processEvents();
        if (auto* window = qobject_cast<QQuickWindow*>(root)) {
            root->setProperty("width", 1280);
            root->setProperty("height", 800);
            window->showNormal();
            QCoreApplication::processEvents();
            window->grabWindow().save(screenshotPath("launcher-ui-smoke.png"));
        }
        auto* play = root->findChild<QObject*>("playButton");
        QVERIFY(play && play->property("enabled").toBool());
        action(controller,1);
        QCOMPARE(root->property("navIndex").toInt(), 1);
        action(controller,4);
        QCOMPARE(root->property("currentPage").toString(), QString("Файлы игры"));
        QCOMPARE(root->property("focusZone").toInt(), 1);
        auto* repeater = root->findChild<QObject*>("filePathsRepeater");
        QVERIFY(repeater);
        QQuickItem* isoRow = nullptr;
        QVERIFY(QMetaObject::invokeMethod(repeater, "itemAt", Q_RETURN_ARG(QQuickItem*, isoRow), Q_ARG(int, 0)));
        QVERIFY(isoRow);
        QObject* isoInput = isoRow->property("input").value<QObject*>();
        QVERIFY(isoInput);
        QVERIFY(QMetaObject::invokeMethod(isoInput, "forceActiveFocus"));
        QTRY_VERIFY_WITH_TIMEOUT(isoInput->property("activeFocus").toBool(), 2000);
        isoInput->setProperty("text", "Образ игры/неверный.iso");
        QTRY_VERIFY_WITH_TIMEOUT(root->property("pathEditing").toBool(), 2000);
        auto* verifyButton = root->findChild<QObject*>("verifyButton");
        QVERIFY(verifyButton);
        QSignalSpy editVerification(&controller, &launcher::LauncherController::verificationChanged);
        QVERIFY(QMetaObject::invokeMethod(root, "restoreKeyboardFocus"));
        QCOMPARE(controller.isoPath(), f.badIso);
        QVERIFY(!root->property("pathEditing").toBool());
        QVERIFY(root->findChild<QObject*>("mainColumn")->property("activeFocus").toBool());
        QVERIFY(!controller.browserOpen());
        QCOMPARE(editVerification.count(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QCOMPARE(row(controller,0)["state"].toString(), "mismatch");
        QVERIFY(QMetaObject::invokeMethod(repeater, "itemAt", Q_RETURN_ARG(QQuickItem*, isoRow), Q_ARG(int, 0)));
        QVERIFY(isoRow);
        isoInput = isoRow->property("input").value<QObject*>();
        QVERIFY(isoInput);
        isoInput->setProperty("text", "Образ игры/Диск PAL.iso");
        QVERIFY(QMetaObject::invokeMethod(isoInput, "cancelEdit"));
        QVERIFY(!root->property("pathEditing").toBool());
        QCOMPARE(isoInput->property("text").toString(), f.badIso);
        QCOMPARE(controller.isoPath(), f.badIso);
        isoInput->setProperty("text", f.iso);
        controller.setIsoPath(isoInput->property("text").toString());
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QCOMPARE(controller.isoPath(), f.iso);
        controller.openBrowser("iso", f.iso);
        action(controller,4);
        QVERIFY(controller.browserOpen());
        QVERIFY(!root->findChild<QObject*>("mainInteractive")->property("enabled").toBool());
        controller.browserCancel();
        QVERIFY(!controller.browserOpen());
        QCOMPARE(root->property("focusZone").toInt(), 1);
        QVERIFY(root->findChild<QObject*>("mainInteractive")->property("enabled").toBool());
        QVERIFY(root->findChild<QObject*>("bottomBar")->property("enabled").toBool());
        action(controller,5);
        QCOMPARE(root->property("focusZone").toInt(), 0);

        QSignalSpy picker(&controller, &launcher::LauncherController::pickerRequested);
        controller.openBrowser("iso", f.iso);
        QCOMPARE(picker.count(), 1);
        const auto request = picker.takeFirst();
        QCOMPARE(request[0].toString(), QString("iso"));
        QCOMPARE(request[1].toUrl(), QUrl::fromLocalFile(QFileInfo(f.iso).absolutePath()));
        QCOMPARE(request[2].toString(), QString("Выбор ISO"));
        QCOMPARE(request[3].toStringList(), QStringList{"*.iso *.ISO"});
        QCOMPARE(request[4].toBool(), false);
        auto* fileDialog = root->findChild<QObject*>("fileDialog");
        auto* folderDialog = root->findChild<QObject*>("folderDialog");
        QVERIFY(fileDialog);
        QVERIFY(folderDialog);
        QCOMPARE(fileDialog->property("title").toString(), request[2].toString());
        QCOMPARE(fileDialog->property("currentFolder").toUrl(), request[1].toUrl());
        QCOMPARE(fileDialog->property("nameFilters").toStringList(), request[3].toStringList());
        QCOMPARE(fileDialog->property("fileMode").toInt(), 0); // FileDialog.OpenFile
        QVERIFY(controller.browserOpen());
        QCOMPARE(picker.count(), 0);
        QVERIFY(controller.browserOpen()); // A stale dialog response cannot consume the active request.
        controller.applyPickedPath("iso", QUrl::fromLocalFile(f.iso));
        QVERIFY(!controller.browserOpen());
        QCOMPARE(controller.isoPath(), f.iso);
        controller.openBrowser("exportPs2Folder", f.root);
        QCOMPARE(folderDialog->property("title").toString(), QString("Экспорт .ps2 в папку"));
        QCOMPARE(folderDialog->property("currentFolder").toUrl(), QUrl::fromLocalFile(f.root));
        QVERIFY(folderDialog->property("visible").toBool());
        QVERIFY(fileDialog->property("nameFilters").toStringList().isEmpty());
        controller.browserCancel();
        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));

        controller.setIsoPath(f.badIso);
        QVERIFY(controller.busy());
        QVERIFY(QMetaObject::invokeMethod(root, "openSetupWizard"));
        auto* wizardBusyText = root->findChild<QObject*>("wizardBusyText");
        QVERIFY(wizardBusyText);
        QVERIFY(wizardBusyText->property("visible").toBool());
        QCOMPARE(wizardBusyText->property("text").toString(), QString("Проверка файлов…"));
        QSignalSpy launchFailed(&controller, &launcher::LauncherController::gameFailed);
        controller.launchGame();
        QCOMPARE(launchFailed.count(), 1);
        QVERIFY(controller.launchError().contains("Проверка"));
        controller.setIsoPath(f.iso);
        controller.setIsoPath(f.badIso);
        controller.setIsoPath(f.iso);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QCOMPARE(controller.isoPath(), f.iso);
        QCOMPARE(row(controller,0)["path"].toString(), f.iso);
        QCOMPARE(row(controller,0)["state"].toString(), "ok");
        QVERIFY(controller.ready());
        controller.saveUiGeometry(1111, 777);
        QVERIFY(changed.count() > 0);
        engine.rootObjects().clear();
        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
    }
    void controllerExtractsMissingBootElfAndRepairsItOnReverification() {
        Fixture f;
        QVERIFY(f.create());
        QByteArray elf(4873284, 's');
        elf.replace(0, 7, QByteArray("\x7f" "ELF\x01\x01\x01", 7));
        QByteArray iso(287 * 2048, 'i');
        iso += elf;
        QVERIFY(writeFile(f.iso, iso));
        f.expected.iso = hash(f.iso);
        f.expected.elf = QString::fromLatin1(
            QCryptographicHash::hash(elf, QCryptographicHash::Sha256).toHex());
        QVERIFY(QFile::remove(f.elf));
        QVERIFY(f.install(f.iso, {}, {}));

        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QVERIFY(QFileInfo::exists(f.elf));
        QVERIFY(controller.verificationMessage().isEmpty());
        QFile extracted(f.elf);
        QVERIFY(extracted.open(QIODevice::ReadOnly));
        QCOMPARE(extracted.readAll(), elf);

        extracted.close();
        QVERIFY(QFile::remove(f.elf));
        controller.verifyNow();
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QVERIFY(extracted.open(QIODevice::ReadOnly));
        QCOMPARE(extracted.readAll(), elf);
    }
    void isoWizardHasTwoStepsAndSavesSelection() {
        Fixture f; QVERIFY(f.create()); QVERIFY(f.install(f.badIso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QQmlApplicationEngine engine; qmlProblems.clear(); auto* root=loadUi(engine,controller);
        QVERIFY2(root,qPrintable(qmlProblems.join("\n")));
        QVERIFY(root->property("wizardOpen").toBool());
        action(controller,4); QVERIFY(controller.browserOpen());
        controller.applyPickedPath("iso",QUrl::fromLocalFile(f.iso));
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(),5000);
        QCOMPARE(controller.files().size(),2);
        action(controller,1); action(controller,4);
        QCOMPARE(root->property("wizardStep").toInt(),1);
        QVERIFY(root->findChild<QObject*>("wizardStepText")->property("text").toString().contains("Проверьте"));
        action(controller,1); action(controller,4);
        QVERIFY(!root->property("wizardOpen").toBool());
        QVERIFY(controller.ready());
        engine.rootObjects().clear(); QVERIFY(qmlProblems.isEmpty());
    }
    void isoOnlyConfigStartsClean() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QVERIFY(!controller.dirty());
        QCOMPARE(row(controller,1)["state"].toString(), "ok");
        QCOMPARE(controller.files().size(), 2);
        const QString sameIso = f.root + "/Образ игры/Повторная копия.iso";
        QVERIFY(writeFile(sameIso, QByteArray(32 * 1024 * 1024, 'x')));
        controller.setIsoPath(sameIso);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QSignalSpy verificationChanged(&controller, &launcher::LauncherController::verificationChanged);
        QVERIFY(controller.saveConfig());
        QVERIFY(controller.ready());
        QVERIFY(!controller.busy());
        QCOMPARE(verificationChanged.count(), 1);
        QFile savedFile(launcher::GameConfig::configPath(f.root));
        QVERIFY(savedFile.open(QIODevice::ReadOnly));
        const auto saved = savedFile.readAll();
        QVERIFY(saved.contains(QDir(f.root).relativeFilePath(sameIso).toUtf8()));
        launcher::LauncherController restarted(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(restarted.ready(), 5000);
        QVERIFY(!restarted.dirty());
    }
    void controlsProfilesCapturesConflictsAxesAndAtomicSave() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QFile saved(launcher::GameConfig::configPath(f.root));
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QCOMPARE(controller.controlProfiles(), (QStringList{"default_gamepad", "default_keyboard"}));
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        QCOMPARE(controller.controlDevice(), QString("keyboard"));
        QCOMPARE(controller.controlDeviceLabel(), QString("Клавиатура"));
        QCOMPARE(controller.controlDeviceType(), QString("keyboard"));
        QCOMPARE(controller.controlCaptureKind(), QString("key"));
        const auto profileRows = controller.controlProfileOptions();
        QCOMPARE(profileRows.size(), 2);
        QCOMPARE(profileRows.at(0).toMap()["id"].toString(), QString("default_gamepad"));
        QCOMPARE(profileRows.at(0).toMap()["type"].toString(), QString("gamepad"));
        QCOMPARE(profileRows.at(0).toMap()["deviceLabel"].toString(), QString("Геймпад 1"));
        QCOMPARE(profileRows.at(1).toMap()["id"].toString(), QString("default_keyboard"));
        QCOMPARE(profileRows.at(1).toMap()["type"].toString(), QString("keyboard"));
        QCOMPARE(profileRows.at(1).toMap()["deviceLabel"].toString(), QString("Клавиатура"));
        QVERIFY(!controller.controlProfileDeletable());
        QCOMPARE(controller.controlBindings().size(), 24);
        QCOMPARE(controller.controlAxes().size(), 4);
        const auto profileDefaults = controller.defaultControlProfileOptions();
        QCOMPARE(profileDefaults.size(), 2);
        QCOMPARE(profileDefaults.at(0).toMap()["id"].toString(), "default_keyboard");
        QCOMPARE(profileDefaults.at(1).toMap()["id"].toString(), "default_gamepad");
        QCOMPARE(profileDefaults.at(1).toMap()["device"].toString(), "gamepad0");

        controller.deleteControlProfile("default_keyboard");
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        QVERIFY(!controller.controlsError().isEmpty());
        controller.deleteControlProfile("default_gamepad");
        QVERIFY(!controller.controlsError().isEmpty());
        controller.createControlProfile("not_a_default");
        QVERIFY(!controller.controlsError().isEmpty());
        QCOMPARE(controller.controlProfiles().size(), 2);

        controller.createControlProfile("default_keyboard");
        QCOMPARE(controller.activeControlProfile(), QString("profile1"));
        QCOMPARE(controller.controlDevice(), QString("keyboard"));
        QVERIFY(controller.controlProfileDeletable());
        QVERIFY(controller.actionBindingsDirty());
        QVERIFY(controller.saveActionBindings());
        QVERIFY(!controller.actionBindingsDirty());
        controller.createControlProfile("default_gamepad");
        QCOMPARE(controller.activeControlProfile(), QString("profile2"));
        QCOMPARE(controller.controlDevice(), QString("gamepad0"));
        QCOMPARE(controller.controlCaptureKind(), QString("pad"));
        QVERIFY(captureActionPad(controller, "Menu", "menu_confirm", "CROSS"));
        QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("CROSS"));
        QCOMPARE(actionRow(controller, "menu_confirm").value("tokenLabel").toString(), QString("Cross/A"));
        QCOMPARE(actionRow(controller, "menu_confirm").value("outputLabel").toString(), QString("Cross/A"));
        QVERIFY(controller.saveActionBindings());
        QVERIFY(!controller.actionBindingsDirty());
        controller.deleteControlProfile("profile2");
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        controller.selectControlProfile("profile1");
        QCOMPARE(controller.activeControlProfile(), QString("profile1"));

        controller.setControlDevice("bogus");
        QCOMPARE(controller.controlDevice(), QString("keyboard"));
        QVERIFY(!controller.controlsError().isEmpty());
        controller.adjustAxisDeadzone(0, true);
        controller.adjustAxisSensitivity(1, true);
        controller.setAxisInvert(2, true);
        QCOMPARE(controller.controlAxes()[0].toMap()["deadzone"].toDouble(), 0.20);
        QCOMPARE(controller.controlAxes()[1].toMap()["sensitivity"].toDouble(), 1.1);
        QVERIFY(controller.controlAxes()[2].toMap()["invert"].toBool());
        controller.setControlDevice("gamepad7");
        QCOMPARE(controller.controlDevice(), QString("gamepad7"));
        QCOMPARE(controller.controlDeviceLabel(), QString("Геймпад 8"));
        QCOMPARE(controller.controlDeviceType(), QString("gamepad"));
        QCOMPARE(controller.controlCaptureKind(), QString("pad"));
        QVERIFY(controller.actionBindingsDirty());
        QVERIFY(controller.controlsDirty());
        QCOMPARE(controller.controlAxes()[0].toMap()["deadzone"].toDouble(), 0.20);
        QCOMPARE(controller.controlAxes()[1].toMap()["sensitivity"].toDouble(), 1.1);
        QVERIFY(controller.controlAxes()[2].toMap()["invert"].toBool());
        QCOMPARE(controller.controlBindings()[0].toMap()["token"].toString(), "SELECT");
        const auto deviceOptions = controller.inputDeviceOptions();
        QStringList deviceIds;
        for (const auto& value : deviceOptions) deviceIds.push_back(value.toMap()["id"].toString());
        QCOMPARE(deviceIds, (QStringList{"keyboard", "gamepad0", "gamepad7"}));

        controller.startCapture("button:0", "key");
        QVERIFY(!controller.capturing());
        QVERIFY(controller.controlsError().contains("не соответствует"));
        controller.startCapture("button:0", "pad");
        QVERIFY(controller.capturing());
        controller.capturePadToken("CIRCLE");
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["token"].toString(), "CIRCLE");
        QCOMPARE(controller.controlBindings()[0].toMap()["tokenLabel"].toString(), "Circle/B");
        QSignalSpy padActions(&controller, &launcher::LauncherController::gamepadAction);
        controller.startCapture("button:0", "pad");
        action(controller, 5);
        QVERIFY(controller.capturing());
        QCOMPARE(padActions.count(), 0);
        controller.capturePadToken("CIRCLE");
        QVERIFY(!controller.capturing());
        const QString bindingBeforeCombo = controller.controlBindings()[0].toMap()["token"].toString();
        controller.startCapture("button:0", "pad");
        controller.handlePadRawButton("START", {"START"});
        controller.handlePadRawState({"START"});
        QVERIFY(controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["token"].toString(), bindingBeforeCombo);
        controller.handlePadRawButton("SELECT", {"START", "SELECT"});
        QVERIFY(controller.capturing());
        controller.handlePadRawState({"START", "SELECT"});
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["token"].toString(), bindingBeforeCombo);
        action(controller, 5);
        controller.handlePadRawState({"START", "SELECT"});
        controller.handlePadRawState({"START"});
        action(controller, 5);
        QCOMPARE(padActions.count(), 0);
        controller.handlePadRawState({});
        action(controller, 5);
        QCOMPARE(padActions.count(), 1);
        padActions.clear();

        controller.startCapture("button:0", "pad");
        controller.handlePadRawButton("START", {"START"});
        controller.handlePadRawState({"START"});
        QVERIFY(controller.capturing());
        controller.handlePadRawState({});
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["token"].toString(), "START");

        controller.startCapture("button:0", "pad");
        controller.handlePadRawButton("SELECT", {"SELECT"});
        controller.handlePadRawState({"SELECT"});
        QVERIFY(controller.capturing());
        controller.handlePadRawState({});
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["token"].toString(), "SELECT");

        controller.startCapture("button:0", "pad");
        controller.handlePadRawButton("START", {"START"});
        controller.handlePadRawButton("CROSS", {"START", "CROSS"});
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["token"].toString(), "CROSS");
        controller.handlePadRawState({});
        controller.startCapture("button:0", "pad");
        controller.capturePadToken("CROSS");
        QVERIFY(!controller.capturing());
        QVERIFY(!controller.controlConflicts().isEmpty());
        QVERIFY(!controller.saveControls());
        controller.resetControlProfile();
        QVERIFY(controller.controlConflicts().isEmpty());
        QCOMPARE(controller.controlBindings()[0].toMap()["token"].toString(), "SELECT");
        QCOMPARE(controller.controlAxes()[0].toMap()["deadzone"].toDouble(), 0.20);
        QCOMPARE(controller.controlAxes()[1].toMap()["sensitivity"].toDouble(), 1.1);
        QVERIFY(controller.controlAxes()[2].toMap()["invert"].toBool());
        QVERIFY(controller.controlsDirty());
        QVERIFY(controller.actionBindingsDirty());
        QVERIFY(controller.saveInputSettings());
        QVERIFY(!controller.controlsDirty());
        QVERIFY(!controller.actionBindingsDirty());
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const auto text = saved.readAll();
        QVERIFY(text.contains("[Input]\nversion=1\nactive=profile1"));
        QVERIFY(text.contains("device=gamepad7"));
        saved.close();
        const QString bindingsPath = f.root + "/config/Bindings.profile1.ini";
        QVERIFY(QFileInfo::exists(bindingsPath));
        const QByteArray bindingsText = readBytes(bindingsPath);
        QVERIFY(bindingsText.contains("[Bindings]\nversion=2\nprofile=profile1\ndevice=gamepad7"));
        QVERIFY(bindingsText.contains("menu_confirm=CROSS"));

        controller.stepControlDevice(1);
        QCOMPARE(controller.controlDevice(), QString("keyboard"));
        QCOMPARE(controller.controlCaptureKind(), QString("key"));
        QVERIFY(controller.actionBindingsDirty());
        QCOMPARE(controller.controlBindings()[0].toMap()["token"].toString(), "Backspace");

        launcher::LauncherController restarted(f.root, f.expected);
        QCOMPARE(restarted.activeControlProfile(), QString("profile1"));
        QCOMPARE(restarted.controlDevice(), QString("gamepad7"));
        QCOMPARE(restarted.controlBindings()[0].toMap()["token"].toString(), "SELECT");
        QCOMPARE(restarted.controlAxes()[2].toMap()["invert"].toBool(), true);
    }
    void controlsFileSafetyExternalChangesAndCyrillicPaths() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString root = dir.path() + "/Папка настроек";
        Fixture fixture;
        QVERIFY(fixture.create());
        QVERIFY(fixture.install(fixture.iso, {}, {}));
        const QString path = launcher::GameConfig::configPath(root);
        QVERIFY(writeFile(path, fixture.original));
        launcher::LauncherController loaded(root, {});
        loaded.adjustAxisDeadzone(0, true);
        const QByteArray external = "[external]\nvalue=keep\n";
        QVERIFY(writeFile(path, external));
        QVERIFY(!loaded.saveControls());
        QVERIFY(loaded.controlsError().contains("изменён на диске"));
        QFile externalFile(path);
        QVERIFY(externalFile.open(QIODevice::ReadOnly));
        QCOMPARE(externalFile.readAll(), external);

        QTemporaryDir appearedDir;
        QVERIFY(appearedDir.isValid());
        const QString appearedPath = launcher::GameConfig::configPath(appearedDir.path());
        launcher::LauncherController appeared(appearedDir.path(), {});
        appeared.adjustAxisDeadzone(0, true);
        QVERIFY(writeFile(appearedPath, external));
        QVERIFY(!appeared.saveControls());
        QFile appearedFile(appearedPath);
        QVERIFY(appearedFile.open(QIODevice::ReadOnly));
        QCOMPARE(appearedFile.readAll(), external);

        QTemporaryDir missingDir;
        QVERIFY(missingDir.isValid());
        const QString cyrillicRoot = missingDir.path() + "/Папка настроек";
        launcher::LauncherController missing(cyrillicRoot, {});
        missing.adjustAxisDeadzone(0, true);
        QVERIFY(missing.saveControls());
        launcher::LauncherController reread(cyrillicRoot, {});
        QCOMPARE(reread.controlAxes()[0].toMap()["deadzone"].toDouble(), 0.20);

        QTemporaryDir unreadableDir;
        QVERIFY(unreadableDir.isValid());
        const QString unreadablePath = launcher::GameConfig::configPath(unreadableDir.path());
        QVERIFY(QDir().mkpath(unreadablePath));
        QVERIFY(writeFile(unreadablePath + "/keep", "preserve"));
        launcher::LauncherController unreadable(unreadableDir.path(), {});
        QVERIFY(unreadable.controlsError().contains("Не удалось прочитать"));
        QVERIFY(!unreadable.saveControls());
        QFile protectedEntry(unreadablePath + "/keep");
        QVERIFY(protectedEntry.open(QIODevice::ReadOnly));
        QCOMPARE(protectedEntry.readAll(), QByteArray("preserve"));

#if !defined(Q_OS_WIN)
        if (geteuid() != 0) {
            QTemporaryDir unreadableDir;
            QVERIFY(unreadableDir.isValid());
            const QByteArray protectedBytes = fixture.original;
            const QString protectedPath = launcher::GameConfig::configPath(unreadableDir.path());
            QVERIFY(writeFile(protectedPath, protectedBytes));
            QVERIFY(QFile::setPermissions(protectedPath, QFileDevice::Permissions{}));
            launcher::LauncherController unreadable(unreadableDir.path(), {});
            QVERIFY(unreadable.controlsError().contains("Не удалось прочитать"));
            QVERIFY(!unreadable.saveControls());
            QVERIFY(QFile::setPermissions(protectedPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
            QFile protectedFile(protectedPath);
            QVERIFY(protectedFile.open(QIODevice::ReadOnly));
            QCOMPARE(protectedFile.readAll(), protectedBytes);
        }
#endif
    }
    void actionBindingsCaptureConflictsAtomicSaveAndReload() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        const QString path = f.root + "/config/Bindings.default_keyboard.ini";
        QVERIFY(!QFileInfo::exists(path));

        QStringList contextIds;
        for (const auto& value : controller.actionContexts())
            contextIds.push_back(value.toMap().value("id").toString());
        for (const char* expected : {"Menu", "Ground", "Strafe", "Aerial",
                                     "WeaponWheel", "Special.Rings", "Cutscene", "Pause", "Common"})
            QVERIFY2(contextIds.contains(expected), expected);
        QCOMPARE(controller.activeActionContext(), QString("Menu"));
        QCOMPARE(controller.activeActionContextLabel(), QString("Меню"));
        const auto first = actionRow(controller, "menu_confirm");
        QCOMPARE(first.value("label").toString(), QString("Подтвердить / выбрать"));
        QCOMPARE(first.value("token").toString(), QString("X"));
        QCOMPARE(first.value("tokenLabel").toString(), QString("X"));
        QVERIFY(controller.actionBindingsError().isEmpty());
        QVERIFY(controller.actionBindingConflicts().isEmpty());

        QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F6));
        QVERIFY(controller.actionBindingsDirty());
        QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("F6"));
        QCOMPARE(actionRow(controller, "menu_confirm").value("tokenLabel").toString(), QString("F6"));
        QVERIFY(controller.actionBindingConflicts().isEmpty());

        QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_V));
        QVERIFY(!controller.actionBindingConflicts().isEmpty());
        QVERIFY(!controller.saveActionBindings());
        QVERIFY(controller.actionBindingsError().contains("конфликт"));
        QVERIFY(!QFileInfo::exists(path));

        QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F6));
        QVERIFY(controller.actionBindingConflicts().isEmpty());
        QVERIFY(controller.saveActionBindings());
        QVERIFY(QFileInfo::exists(path));
        QVERIFY(!controller.actionBindingsDirty());
        QVERIFY(controller.actionBindingsError().isEmpty());
        QVERIFY(controller.actionBindingsMessage().contains("Bindings.default_keyboard.ini"));
        const QByteArray saved = readBytes(path);
        QVERIFY(saved.contains("[Bindings]\nversion=2\nprofile=default_keyboard\ndevice=keyboard"));
        QVERIFY(saved.contains("[Menu]"));
        QVERIFY(saved.contains("menu_confirm=F6"));
        controller.selectActionContext("Ground");
        QCOMPARE(actionRow(controller, "ground_jump_talk").value("token").toString(), QString("F6"));

        launcher::LauncherController reloaded(f.root, f.expected);
        QCOMPARE(reloaded.activeActionContext(), QString("Menu"));
        QCOMPARE(actionRow(reloaded, "menu_confirm").value("token").toString(), QString("F6"));
        QVERIFY(reloaded.selectActionContext("Ground"));
        QCOMPARE(actionRow(reloaded, "ground_jump_talk").value("token").toString(), QString("F6"));
        QVERIFY(reloaded.actionBindingConflicts().isEmpty());

        controller.selectActionContext("Menu");
        controller.startCapture("action:menu_confirm", "key");
        controller.captureKey(Qt::Key_Shift);
        QVERIFY(controller.capturing());
        QVERIFY(!controller.actionBindingsError().isEmpty());
        controller.captureKey(Qt::Key_F12);
        QVERIFY(!controller.capturing());
        QVERIFY(controller.actionBindingsError().isEmpty());
        QVERIFY(controller.actionBindingsDirty());
        controller.startCapture("action:menu_confirm", "pad");
        QVERIFY(!controller.capturing());
        QVERIFY(controller.actionBindingsError().contains("не соответствует"));

        const QByteArray external = saved + "\n; external edit\n";
        QVERIFY(writeFile(path, external));
        QVERIFY(!controller.saveActionBindings());
        QVERIFY(controller.actionBindingsError().contains("изменён на диске"));
        QCOMPARE(readBytes(path), external);
    }

    void reservedHotkeysCannotBeCapturedAndReservedBindingsAreRejected() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        auto config = readBytes(launcher::GameConfig::configPath(f.root));
        config.replace(config.indexOf("device=keyboard"), sizeof("device=keyboard") - 1,
                       "device=keyboard\ncross=F11\nlx.negative=F9");
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), config));
        const QString bindingsPath = f.root + "/config/Bindings.default_keyboard.ini";
        auto bindings = drakengard::ActionBindings::defaults().serialize();
        bindings.replace(bindings.find("menu_confirm=X"), std::string("menu_confirm=X").size(), "menu_confirm=F10");
        bindings.replace(bindings.find("menu_up=Up"), std::string("menu_up=Up").size(), "menu_up=F12");
        QVERIFY(writeFile(bindingsPath, QByteArray::fromStdString(bindings)));

        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("X"));
        QCOMPARE(actionRow(controller, "menu_up").value("token").toString(), QString("Up"));
        QCOMPARE(controller.controlBindings().at(14).toMap().value("token").toString(), QString("X"));
        QCOMPARE(controller.controlBindings().at(16).toMap().value("token").toString(), QString("A"));

        controller.startCapture("action:menu_confirm", "key");
        for (const auto key : {Qt::Key_F8, Qt::Key_F9, Qt::Key_F10, Qt::Key_F11}) {
            controller.captureKey(key);
            QVERIFY(controller.capturing());
            QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("X"));
        }
        controller.captureKey(Qt::Key_F12);
        QVERIFY(!controller.capturing());
        QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("F12"));

        controller.startCapture("button:14", "key");
        for (const auto key : {Qt::Key_F8, Qt::Key_F9, Qt::Key_F10, Qt::Key_F11}) {
            controller.captureKey(key);
            QVERIFY(controller.capturing());
            QCOMPARE(controller.controlBindings().at(14).toMap().value("token").toString(), QString("X"));
        }
        controller.captureKey(Qt::Key_F12);
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings().at(14).toMap().value("token").toString(), QString("F12"));
    }

    void actionBindingsProfilesFollowActiveProfileAndDeleteFiles() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        const QString defaultPath = f.root + "/config/Bindings.default_keyboard.ini";
        const QString profile1Path = f.root + "/config/Bindings.profile1.ini";
        const QString profile2Path = f.root + "/config/Bindings.profile2.ini";

        QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F6));
        QVERIFY(controller.saveActionBindings());
        QVERIFY(QFileInfo::exists(defaultPath));
        QVERIFY(readBytes(defaultPath).contains("[Bindings]\nversion=2\nprofile=default_keyboard\ndevice=keyboard"));
        QVERIFY(readBytes(defaultPath).contains("menu_confirm=F6"));

        controller.createControlProfile("default_keyboard");
        QCOMPARE(controller.activeControlProfile(), QString("profile1"));
        QVERIFY(!QFileInfo::exists(profile1Path));
        QVERIFY(controller.actionBindingsDirty());
        controller.selectActionContext("Menu");
        QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("F6"));
        QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F7));
        QVERIFY(controller.saveActionBindings());
        QVERIFY(QFileInfo::exists(profile1Path));
        QVERIFY(!controller.actionBindingsDirty());
        QVERIFY(readBytes(profile1Path).contains("[Bindings]\nversion=2\nprofile=profile1\ndevice=keyboard"));
        QVERIFY(readBytes(profile1Path).contains("menu_confirm=F7"));
        QVERIFY(readBytes(defaultPath).contains("profile=default_keyboard"));
        QVERIFY(readBytes(defaultPath).contains("menu_confirm=F6"));

        controller.selectControlProfile("default_keyboard");
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        controller.selectActionContext("Menu");
        QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("F6"));
        QVERIFY(!controller.actionBindingsDirty());

        QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F12));
        QVERIFY(controller.actionBindingsDirty());
        controller.selectControlProfile("profile1");
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        QVERIFY(controller.actionBindingsError().contains("Сохраните изменения"));
        controller.setControlDevice("gamepad0");
        QCOMPARE(controller.controlDevice(), QString("keyboard"));
        controller.createControlProfile("default_keyboard");
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F6));
        QVERIFY(!controller.actionBindingsDirty());

        controller.selectControlProfile("profile1");
        QCOMPARE(controller.activeControlProfile(), QString("profile1"));
        controller.selectActionContext("Menu");
        QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("F7"));
        controller.createControlProfile("default_keyboard");
        QCOMPARE(controller.activeControlProfile(), QString("profile2"));
        QVERIFY(!QFileInfo::exists(profile2Path));
        QVERIFY(controller.actionBindingsDirty());
        controller.selectActionContext("Menu");
        QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("F6"));
        QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F12));
        QVERIFY(controller.saveActionBindings());
        QVERIFY(QFileInfo::exists(profile2Path));
        QVERIFY(readBytes(profile2Path).contains("profile=profile2"));
        QVERIFY(readBytes(profile2Path).contains("menu_confirm=F12"));

        controller.selectControlProfile("profile1");
        QCOMPARE(controller.activeControlProfile(), QString("profile1"));
        controller.deleteControlProfile("profile2");
        QVERIFY(QFileInfo::exists(profile2Path));
        QCOMPARE(controller.activeControlProfile(), QString("profile1"));
        QVERIFY(QFileInfo::exists(profile1Path));
        QVERIFY(controller.saveControls());
        QVERIFY(!QFileInfo::exists(profile2Path));

        controller.deleteControlProfile("profile1");
        QVERIFY(QFileInfo::exists(profile1Path));
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        QVERIFY(controller.saveControls());
        QVERIFY(!QFileInfo::exists(profile1Path));
        controller.selectActionContext("Menu");
        QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("F6"));
    }

    void actionBindingsFileSafetyErrorsAndSymlinks() {
        {
            Fixture f;
            QVERIFY(f.create());
            QVERIFY(f.install(f.iso, {}, {}));
            const QString path = f.root + "/config/Bindings.default_keyboard.ini";
            const QByteArray malformed = "[Bindings]\nversion=1\nprofile=default_keyboard\n";
            QVERIFY(writeFile(path, malformed));
            launcher::LauncherController controller(f.root, f.expected);
            QVERIFY(!controller.actionBindingsError().isEmpty());
            QVERIFY(!controller.saveActionBindings());
            QCOMPARE(readBytes(path), malformed);
            controller.resetActionBindings();
            QVERIFY(controller.actionBindingsDirty());
            QVERIFY(controller.saveActionBindings());
            QVERIFY(controller.actionBindingsError().isEmpty());
            QVERIFY(readBytes(path).contains("version=2\nprofile=default_keyboard"));
        }
        {
            Fixture f;
            QVERIFY(f.create());
            QVERIFY(f.install(f.iso, {}, {}));
            const QString path = f.root + "/config/Bindings.default_keyboard.ini";
            QVERIFY(QDir().mkpath(path));
            QVERIFY(writeFile(path + "/keep", "preserve"));
            launcher::LauncherController controller(f.root, f.expected);
            QVERIFY(controller.actionBindingsError().contains("не является обычным файлом"));
            QVERIFY(!controller.saveActionBindings());
            QVERIFY(QFileInfo(path).isDir());
            QCOMPARE(readBytes(path + "/keep"), QByteArray("preserve"));
        }
        {
            Fixture f;
            QVERIFY(f.create());
            QVERIFY(f.install(f.iso, {}, {}));
            const QString path = f.root + "/config/Bindings.default_keyboard.ini";
            launcher::LauncherController controller(f.root, f.expected);
            QVERIFY(!controller.actionBindingsDirty());
            QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F6));
            const std::string appearedText = drakengard::ActionBindings::defaults("default_keyboard", "keyboard").serialize();
            const QByteArray appeared(appearedText.data(), static_cast<qsizetype>(appearedText.size()));
            QVERIFY(writeFile(path, appeared));
            QVERIFY(!controller.saveActionBindings());
            QVERIFY(controller.actionBindingsError().contains("изменён на диске"));
            QCOMPARE(readBytes(path), appeared);
            controller.startCapture("action:no_such_action", "key");
            QVERIFY(!controller.capturing());
            QVERIFY(!controller.actionBindingsError().isEmpty());
        }
#if !defined(Q_OS_WIN)
        {
            Fixture f;
            QVERIFY(f.create());
            QVERIFY(f.install(f.iso, {}, {}));
            const QString path = f.root + "/config/Bindings.default_keyboard.ini";
            const QByteArray victim = "do not touch\n";
            QVERIFY(writeFile(f.root + "/victim.txt", victim));
            QFile victimFile(f.root + "/victim.txt");
            QVERIFY(victimFile.link(path));
            QVERIFY(QFileInfo(path).isSymLink());
            launcher::LauncherController controller(f.root, f.expected);
            QVERIFY(controller.actionBindingsError().contains("символическ"));
            QVERIFY(!controller.saveActionBindings());
            controller.resetActionBindings();
            QVERIFY(!controller.saveActionBindings());
            QVERIFY(QFileInfo(path).isSymLink());
            QCOMPARE(readBytes(f.root + "/victim.txt"), victim);
        }
#endif
    }

    void profileDeletionDefersBindingsUntilConfigSave() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        const QString configPath = launcher::GameConfig::configPath(f.root);
        const QString bindingsPath = f.root + "/config/Bindings.profile1.ini";

        controller.createControlProfile("default_keyboard");
        QCOMPARE(controller.activeControlProfile(), QString("profile1"));
        QVERIFY(controller.saveInputSettings());
        QVERIFY(QFileInfo::exists(bindingsPath));
        const QByteArray configSaved = readBytes(configPath);

        controller.deleteControlProfile("profile1");
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        QVERIFY(QFileInfo::exists(bindingsPath));
        QCOMPARE(readBytes(configPath), configSaved);

        {
            launcher::LauncherController restarted(f.root, f.expected);
            QVERIFY(restarted.controlProfiles().contains("profile1"));
            QCOMPARE(restarted.activeControlProfile(), QString("profile1"));
            QVERIFY(QFileInfo::exists(bindingsPath));
        }

        const QByteArray externalConfig = configSaved + "\n; external edit\n";
        QVERIFY(writeFile(configPath, externalConfig));
        QVERIFY(!controller.saveControls());
        QVERIFY(controller.controlsError().contains("изменён на диске"));
        QVERIFY(QFileInfo::exists(bindingsPath));
        QCOMPARE(readBytes(configPath), externalConfig);

        QVERIFY(writeFile(configPath, configSaved));
        QVERIFY(controller.saveControls());
        QVERIFY(!QFileInfo::exists(bindingsPath));
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        const QByteArray finalConfig = readBytes(configPath);
        QVERIFY(!finalConfig.contains("[Input.profile.profile1]"));
        QVERIFY(finalConfig.contains("active=default_keyboard"));
    }

    void deferredBindingsDeletionDoesNotRemoveLiveProfile() {
        {
            Fixture f;
            QVERIFY(f.create());
            QVERIFY(f.install(f.iso, {}, {}));
            launcher::LauncherController controller(f.root, f.expected);
            QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
            const QString profile1Path = f.root + "/config/Bindings.profile1.ini";
            const QString profile2Path = f.root + "/config/Bindings.profile2.ini";
            controller.createControlProfile("default_keyboard");
            QVERIFY(controller.saveInputSettings());
            QVERIFY(QFileInfo::exists(profile1Path));
            controller.deleteControlProfile("profile1");
            QVERIFY(QFile::remove(profile1Path));
            controller.createControlProfile("default_keyboard");
            QCOMPARE(controller.activeControlProfile(), QString("profile2"));
            QVERIFY(controller.saveInputSettings());
            QVERIFY(QFileInfo::exists(profile2Path));
            QVERIFY(!QFileInfo::exists(profile1Path));
        }
        {
            Fixture f;
            QVERIFY(f.create());
            QVERIFY(f.install(f.iso, {}, {}));
            launcher::LauncherController controller(f.root, f.expected);
            QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
            const QString profile1Path = f.root + "/config/Bindings.profile1.ini";
            controller.createControlProfile("default_keyboard");
            QVERIFY(controller.saveInputSettings());
            QVERIFY(QFileInfo::exists(profile1Path));
            controller.deleteControlProfile("profile1");
            controller.controls.profiles.emplace("profile1", drakengard::ControlSettings::defaultProfile("keyboard"));
            QVERIFY(controller.flushPendingBindingsRemovals());
            QVERIFY(QFileInfo::exists(profile1Path));
        }
    }

    void pendingBindingsRemovalRetryAfterFlushFailure() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        const QString bindingsPath = f.root + "/config/Bindings.profile1.ini";
        controller.createControlProfile("default_keyboard");
        QVERIFY(controller.saveInputSettings());
        QVERIFY(QFileInfo::exists(bindingsPath));
        controller.deleteControlProfile("profile1");
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        QVERIFY(QFile::remove(bindingsPath));
        QVERIFY(QDir().mkpath(bindingsPath));
        QVERIFY(writeFile(bindingsPath + "/keep", "preserve"));
        QVERIFY(!controller.saveInputSettings());
        QVERIFY(controller.controlsError().contains("Не удалось удалить файл привязок действий"));
        QVERIFY(controller.controlsDirty());
        QVERIFY(QDir(bindingsPath).removeRecursively());
        QVERIFY(writeFile(bindingsPath, "stale binding\n"));
        controller.selectControlProfile("default_gamepad");
        controller.selectControlProfile("default_keyboard");
        QVERIFY(!controller.controlsDirtyState);
        QVERIFY(controller.controlsDirty());
        QVERIFY(controller.saveInputSettings());
        QVERIFY(!QFileInfo::exists(bindingsPath));
        QVERIFY(controller.controlsError().isEmpty());
        QVERIFY(!controller.controlsDirty());
    }

    void inputSettingsPreflightKeepsFilesAtomic() {
        {
            Fixture f;
            QVERIFY(f.create());
            QVERIFY(f.install(f.iso, {}, {}));
            launcher::LauncherController controller(f.root, f.expected);
            QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
            const QString configPath = launcher::GameConfig::configPath(f.root);
            const QString bindingsPath = f.root + "/config/Bindings.default_keyboard.ini";
            const QByteArray configBefore = readBytes(configPath);
            QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F6));
            controller.adjustAxisDeadzone(0, true);
            QVERIFY(controller.actionBindingsDirty());
            QVERIFY(controller.controlsDirty());
            const QByteArray externalBindings =
                "[Bindings]\nversion=2\nprofile=default_keyboard\ndevice=keyboard\n";
            QVERIFY(writeFile(bindingsPath, externalBindings));
            QVERIFY(!controller.saveInputSettings());
            QVERIFY(controller.actionBindingsError().contains("изменён на диске"));
            QCOMPARE(readBytes(configPath), configBefore);
            QCOMPARE(readBytes(bindingsPath), externalBindings);
            QVERIFY(controller.controlsDirty());
            QVERIFY(controller.actionBindingsDirty());
        }
        {
            Fixture f;
            QVERIFY(f.create());
            QVERIFY(f.install(f.iso, {}, {}));
            launcher::LauncherController controller(f.root, f.expected);
            QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
            const QString configPath = launcher::GameConfig::configPath(f.root);
            const QString bindingsPath = f.root + "/config/Bindings.default_keyboard.ini";
            const QByteArray configBefore = readBytes(configPath);
            QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F6));
            controller.adjustAxisDeadzone(0, true);
            QVERIFY(!QFileInfo::exists(bindingsPath));
            const QByteArray externalConfig = configBefore + "\n; external edit\n";
            QVERIFY(writeFile(configPath, externalConfig));
            QVERIFY(!controller.saveInputSettings());
            QVERIFY(controller.controlsError().contains("изменён на диске"));
            QVERIFY(!QFileInfo::exists(bindingsPath));
            QCOMPARE(readBytes(configPath), externalConfig);
            QVERIFY(controller.controlsDirty());
            QVERIFY(controller.actionBindingsDirty());

            QVERIFY(writeFile(configPath, configBefore));
            QVERIFY(controller.saveInputSettings());
            QVERIFY(QFileInfo::exists(bindingsPath));
            QVERIFY(!controller.controlsDirty());
            QVERIFY(!controller.actionBindingsDirty());
        }
        {
            Fixture f;
            QVERIFY(f.create());
            QVERIFY(f.install(f.iso, {}, {}));
            launcher::LauncherController controller(f.root, f.expected);
            QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
            const QString configPath = launcher::GameConfig::configPath(f.root);
            const QString bindingsPath = f.root + "/config/Bindings.default_keyboard.ini";
            const QByteArray configBefore = readBytes(configPath);
            QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F6));
            controller.adjustAxisDeadzone(0, true);
            const QString lockPath = bindingsPath + ".lock";
            QVERIFY(QDir().mkpath(lockPath));
            QVERIFY(writeFile(lockPath + "/keep", "preserve"));
            QVERIFY(!controller.saveInputSettings());
            QVERIFY(controller.actionBindingsError().contains("Не удалось сохранить"));
            QCOMPARE(readBytes(configPath), configBefore);
            QVERIFY(!QFileInfo::exists(bindingsPath));
            QVERIFY(QDir(lockPath).exists());
            QVERIFY(controller.controlsDirty());
            QVERIFY(controller.actionBindingsDirty());
            QVERIFY(QDir(lockPath).removeRecursively());
            QVERIFY(controller.saveInputSettings());
            QVERIFY(QFileInfo::exists(bindingsPath));
            QVERIFY(!controller.controlsDirty());
            QVERIFY(!controller.actionBindingsDirty());
        }
    }

    void missingBindingsSeedFromControlProfile() {
        auto customConfig = [](Fixture& f) {
            QByteArray config = f.config(f.iso, {}, {});
            config.replace("[Input.profile.default_keyboard]\ndevice=keyboard\n",
                           "[Input.profile.default_keyboard]\ndevice=keyboard\ncross=F\ncircle=R\n");
            return config;
        };
        {
            Fixture f;
            QVERIFY(f.create());
            const QByteArray config = customConfig(f);
            QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), config));
            launcher::LauncherController controller(f.root, f.expected);
            QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
            const QString bindingsPath = f.root + "/config/Bindings.default_keyboard.ini";
            QVERIFY(!QFileInfo::exists(bindingsPath));
            QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("F"));
            QCOMPARE(actionRow(controller, "menu_confirm").value("tokenLabel").toString(), QString("F"));
            QVERIFY(controller.selectActionContext("Ground"));
            QCOMPARE(actionRow(controller, "ground_ally").value("token").toString(), QString("R"));
            QVERIFY(controller.selectActionContext("Menu"));
            QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F6));
            QVERIFY(controller.saveActionBindings());
            const QByteArray saved = readBytes(bindingsPath);
            QVERIFY(saved.contains("menu_confirm=F6"));
            QVERIFY(saved.contains("ground_jump_talk=F6"));
            QVERIFY(saved.contains("ground_ally=R"));
            QVERIFY(saved.contains("ground_attack=Z"));
        }
        {
            Fixture f;
            QVERIFY(f.create());
            const QByteArray config = customConfig(f);
            QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), config));
            launcher::LauncherController controller(f.root, f.expected);
            QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
            const QString bindingsPath = f.root + "/config/Bindings.default_keyboard.ini";
            QVERIFY(!QFileInfo::exists(bindingsPath));
            controller.createControlProfile("default_keyboard");
            QCOMPARE(controller.activeControlProfile(), QString("profile1"));
            QVERIFY(controller.actionBindingsDirty());
            QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("F"));
            QVERIFY(controller.selectActionContext("Ground"));
            QCOMPARE(actionRow(controller, "ground_ally").value("token").toString(), QString("R"));
        }
    }

    void minimumWindowNavigationKeepsSelectionVisible() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        root->setProperty("wizardOpen", false);
        auto* window = qobject_cast<QQuickWindow*>(root);
        QVERIFY(window);
        root->setProperty("width", 1120);
        root->setProperty("height", 700);
        window->showNormal();
        QCoreApplication::processEvents();
        const QStringList pages = root->property("pages").toStringList();
        root->setProperty("navIndex", pages.indexOf("Управление"));
        root->setProperty("focusZone", 0);
        action(controller, 4);
        QCoreApplication::processEvents();
        auto findVisualItem = [](auto&& self, QQuickItem* item, const QString& name) -> QObject* {
            if (!item) return nullptr;
            if (item->objectName() == name) return item;
            for (QQuickItem* child : item->childItems()) {
                if (QObject* found = self(self, child, name)) return found;
            }
            return nullptr;
        };
        auto findItem = [&](const QString& name) -> QObject* {
            if (auto* found = root->findChild<QObject*>(name)) return found;
            return findVisualItem(findVisualItem, window->contentItem(), name);
        };
        auto* list = qobject_cast<QQuickItem*>(findItem("controlBindingsList"));
        QVERIFY(list);
        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 27);
        QCoreApplication::processEvents();
        const auto bindingVisible = [&]() {
            auto* item = qobject_cast<QQuickItem*>(findItem("binding-18"));
            if (!item) return false;
            const QPointF pos = item->mapToItem(list, QPointF(0, 0));
            return pos.y() >= -0.5 && pos.y() + item->height() <= list->height() + 0.5;
        };
        QTRY_VERIFY_WITH_TIMEOUT(bindingVisible(), 3000);

        root->setProperty("contentIndex", 8);
        action(controller, 4);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("controlTab").toString(), QString("Диагностика"));
        auto* flick = qobject_cast<QQuickItem*>(findItem("controlDiagnosticsScroll"));
        QVERIFY(flick);
        const auto diagnosticsVisible = [&](const char* name) {
            auto* item = qobject_cast<QQuickItem*>(findItem(name));
            if (!item) return false;
            const QPointF pos = item->mapToItem(flick, QPointF(0, 0));
            return pos.y() >= -0.5 && pos.y() + item->height() <= flick->height() + 0.5;
        };
        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 22);
        QCoreApplication::processEvents();
        QTRY_VERIFY_WITH_TIMEOUT(diagnosticsVisible("axis-invert-3"), 3000);
        root->setProperty("contentIndex", 23);
        QCoreApplication::processEvents();
        QTRY_VERIFY_WITH_TIMEOUT(diagnosticsVisible("clearInputLogButton"), 3000);
        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
        engine.rootObjects().clear();
    }

    void inputSettingsDiagnosticsAndCombinedSave() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);

        auto text = [](std::string_view value) {
            return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
        };
        const auto& catalog = drakengard::actionCatalog();
        const auto sections = controller.actionBindingSections();
        QStringList expectedContexts;
        for (const auto& descriptor : catalog) {
            const QString context = text(descriptor.context);
            if (!expectedContexts.contains(context)) expectedContexts.push_back(context);
        }
        QCOMPARE(sections.size(), expectedContexts.size());
        QVERIFY(!sections.isEmpty());
        const auto firstSection = sections.first().toMap();
        QCOMPARE(firstSection.value("id").toString(), QString("Menu"));
        QCOMPARE(firstSection.value("label").toString(), QString("Меню"));
        int expectedIndex = 0;
        for (int s = 0; s < sections.size(); ++s) {
            const auto section = sections.at(s).toMap();
            const QString sectionId = section.value("id").toString();
            QCOMPARE(sectionId, expectedContexts.at(s));
            QVERIFY(!section.value("label").toString().isEmpty());
            const auto actions = section.value("actions").toList();
            QVERIFY(!actions.isEmpty());
            for (const auto& value : actions) {
                QVERIFY(expectedIndex < static_cast<int>(catalog.size()));
                const auto action = value.toMap();
                const auto& descriptor = catalog[static_cast<std::size_t>(expectedIndex)];
                QCOMPARE(action.value("index").toInt(), expectedIndex);
                QCOMPARE(action.value("id").toString(), text(descriptor.id));
                QCOMPARE(action.value("context").toString(), sectionId);
                QCOMPARE(action.value("contextLabel").toString(), text(descriptor.contextLabel));
                QCOMPARE(action.value("label").toString(), text(descriptor.label));
                QCOMPARE(action.value("outputToken").toString(),
                         text(drakengard::padTokenName(descriptor.output)));
                const std::string device = controller.controlDevice().toStdString();
                const auto defaultBinding = descriptor.defaultBinding(device);
                QCOMPARE(action.value("token").toString(), text(drakengard::bindingName(defaultBinding)));
                QVERIFY(!action.value("tokenLabel").toString().isEmpty());
                for (const char* field : {"outputLabel", "tokenLabel"})
                    QVERIFY(!action.value(field).toString().isEmpty());
                QVERIFY(!action.contains("keyToken"));
                QVERIFY(!action.contains("padToken"));
                ++expectedIndex;
            }
        }
        QCOMPARE(expectedIndex, static_cast<int>(catalog.size()));
        const auto firstActions = firstSection.value("actions").toList();
        QVERIFY(!firstActions.isEmpty());
        const auto firstAction = firstActions.first().toMap();
        QCOMPARE(firstAction.value("id").toString(), QString("menu_confirm"));
        QCOMPARE(firstAction.value("label").toString(), QString("Подтвердить / выбрать"));
        QCOMPARE(firstAction.value("token").toString(), QString("X"));
        QCOMPARE(firstAction.value("tokenLabel").toString(), QString("X"));
        QCOMPARE(firstAction.value("outputToken").toString(), QString("CROSS"));
        QCOMPARE(firstAction.value("outputLabel").toString(), QString("Cross/A"));

        QVERIFY(controller.selectActionContext("Menu"));
        const auto activeRows = controller.actionBindings();
        QCOMPARE(activeRows.size(), firstActions.size());
        for (int i = 0; i < activeRows.size(); ++i) {
            const auto active = activeRows.at(i).toMap();
            const auto sectionAction = firstActions.at(i).toMap();
            for (const char* field : {"id", "context", "contextLabel", "label", "outputToken",
                                      "outputLabel", "token", "tokenLabel"})
                QCOMPARE(active.value(field).toString(), sectionAction.value(field).toString());
        }

        const QString bindingsPath = f.root + "/config/Bindings.default_keyboard.ini";
        const QString configPath = launcher::GameConfig::configPath(f.root);
        QVERIFY(!QFileInfo::exists(bindingsPath));
        QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F6));
        controller.adjustAxisDeadzone(0, true);
        controller.setAxisInvert(1, true);
        QVERIFY(controller.actionBindingsDirty());
        QVERIFY(controller.controlsDirty());
        QVERIFY(controller.saveInputSettings());
        QVERIFY(!controller.actionBindingsDirty());
        QVERIFY(!controller.controlsDirty());
        QVERIFY(controller.actionBindingsError().isEmpty());
        QVERIFY(controller.controlsError().isEmpty());
        QVERIFY(QFileInfo::exists(bindingsPath));
        const QByteArray savedBindings = readBytes(bindingsPath);
        QVERIFY(savedBindings.contains("[Bindings]\nversion=2\nprofile=default_keyboard\ndevice=keyboard"));
        QVERIFY(savedBindings.contains("menu_confirm=F6"));
        const QByteArray savedConfig = readBytes(configPath);
        QVERIFY(savedConfig.contains("lx.deadzone=0.2"));
        QVERIFY(savedConfig.contains("ly.invert=true"));

        controller.resetControlAxes();
        QVERIFY(controller.controlsDirty());
        const auto resetAxes = controller.controlAxes();
        QCOMPARE(resetAxes.size(), 4);
        for (const auto& value : resetAxes) {
            const auto axis = value.toMap();
            QCOMPARE(axis.value("deadzone").toDouble(), 0.15);
            QCOMPARE(axis.value("sensitivity").toDouble(), 1.0);
            QVERIFY(!axis.value("invert").toBool());
        }

        controller.selectActionContext("Menu");
        controller.startCapture("action:menu_confirm", "key");
        QVERIFY(controller.capturing());
        controller.captureKey(Qt::Key_V);
        QVERIFY(!controller.capturing());
        QVERIFY(!controller.actionBindingConflicts().isEmpty());
        QVERIFY(controller.actionBindingsDirty());
        QVERIFY(!controller.saveInputSettings());
        QVERIFY(controller.actionBindingsError().contains("конфликт"));
        QCOMPARE(readBytes(bindingsPath), savedBindings);
        QCOMPARE(readBytes(configPath), savedConfig);
        QVERIFY(controller.actionBindingsDirty());
        QVERIFY(controller.controlsDirty());

        controller.resetActionBindings();
        QVERIFY(captureActionKey(controller, "Menu", "menu_confirm", Qt::Key_F6));
        QVERIFY(!controller.actionBindingsDirty());

        QVERIFY(controller.gamepadEventLog().isEmpty());
        const bool connected = controller.gamepadConnected();
        QVERIFY(connected == true || connected == false);
        QVERIFY(controller.gamepadLeftTrigger() >= 0.0 && controller.gamepadLeftTrigger() <= 1.0);
        QVERIFY(controller.gamepadRightTrigger() >= 0.0 && controller.gamepadRightTrigger() <= 1.0);
        controller.refreshGamepad();
        controller.handlePadRawState({"CROSS"});
        auto log = controller.gamepadEventLog();
        QCOMPARE(log.size(), 1);
        auto event = log.at(0).toMap();
        const QString eventTime = event.value("time").toString();
        QCOMPARE(eventTime.size(), 9);
        QCOMPARE(eventTime.at(2), QChar(':'));
        QCOMPARE(eventTime.at(5), QChar('.'));
        for (int i : {0, 1, 3, 4, 6, 7, 8}) QVERIFY(eventTime.at(i).isDigit());
        QCOMPARE(controller.gamepadSourceLabel(), QString("Геймпад 1"));
        QCOMPARE(event.value("device").toString(), QString("Геймпад 1"));
        QCOMPARE(event.value("event").toString(), QString("Cross/A"));
        QCOMPARE(event.value("value").toString(), QString("Pressed"));

        controller.handlePadRawState({"CROSS", "START"});
        log = controller.gamepadEventLog();
        QCOMPARE(log.size(), 2);
        event = log.at(1).toMap();
        QCOMPARE(event.value("event").toString(), QString("Start"));
        QCOMPARE(event.value("value").toString(), QString("Pressed"));
        QCOMPARE(event.value("device").toString(), QString("Геймпад 1"));

        controller.handlePadRawState({"START"});
        log = controller.gamepadEventLog();
        QCOMPARE(log.size(), 3);
        event = log.at(2).toMap();
        QCOMPARE(event.value("event").toString(), QString("Cross/A"));
        QCOMPARE(event.value("value").toString(), QString("Released"));
        QCOMPARE(event.value("device").toString(), QString("Геймпад 1"));

        controller.setControlDevice("gamepad2");
        QCOMPARE(controller.controlDevice(), QString("gamepad2"));
        QCOMPARE(controller.controlDeviceLabel(), QString("Геймпад 3"));
        QCOMPARE(controller.gamepadSourceLabel(), QString("Геймпад 3"));
        controller.handlePadRawState({});
        log = controller.gamepadEventLog();
        QCOMPARE(log.size(), 4);
        event = log.at(3).toMap();
        QCOMPARE(event.value("event").toString(), QString("Start"));
        QCOMPARE(event.value("value").toString(), QString("Released"));
        QCOMPARE(event.value("device").toString(), QString("Геймпад 3"));
        controller.clearGamepadEventLog();
        QVERIFY(controller.gamepadEventLog().isEmpty());

#if defined(Q_OS_WIN)
        QVERIFY(writeFile(f.root + "/Drakengard.exe", "stub"));
#else
        const QString stub = f.root + "/Drakengard";
        QVERIFY(writeFile(stub, "#!/bin/sh\nexit 0\n"));
        QVERIFY(QFile::setPermissions(stub, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
#endif
        controller.launchGame();
        QVERIFY(controller.gameActive());
        QVERIFY(!controller.saveInputSettings());
        QVERIFY(controller.controlsError().contains("во время игры"));
        QVERIFY(controller.actionBindingsError().contains("во время игры"));
        QCOMPARE(readBytes(bindingsPath), savedBindings);
        QCOMPARE(readBytes(configPath), savedConfig);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(), 5000);
    }

    void actionBindingsUiNavigationAndCapture() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        root->setProperty("wizardOpen", false);
        auto* window = qobject_cast<QQuickWindow*>(root);
        QVERIFY(window);
        window->showNormal();
        QCoreApplication::processEvents();
        const QStringList pages = root->property("pages").toStringList();
        QVERIFY(!pages.contains("Действия"));
        QVERIFY(pages.contains("Управление"));
        root->setProperty("navIndex", pages.indexOf("Управление"));
        root->setProperty("focusZone", 0);
        action(controller, 4);
        QCOMPARE(root->property("currentPage").toString(), QString("Управление"));
        QCOMPARE(root->property("controlTab").toString(), QString("Назначения"));
        QCoreApplication::processEvents();

        QVERIFY(root->findChild<QObject*>("controlAssignmentsTabButton"));
        QVERIFY(root->findChild<QObject*>("controlDiagnosticsTabButton"));
        auto* list = root->findChild<QObject*>("controlBindingsList");
        QVERIFY(list);
        const auto sections = controller.actionBindingSections();
        QVERIFY(!sections.isEmpty());
        QCOMPARE(list->property("count").toInt(), static_cast<int>(sections.size()));
        QVERIFY(root->findChild<QObject*>("controlsErrorText"));
        QVERIFY(root->findChild<QObject*>("actionBindingsErrorText"));
        QVERIFY(root->findChild<QObject*>("actionBindingConflictsText"));
        QVERIFY(root->findChild<QObject*>("actionBindingsMessageText"));

        const auto firstActions = sections.first().toMap().value("actions").toList();
        QVERIFY(!firstActions.isEmpty());
        const QString firstId = firstActions.first().toMap().value("id").toString();
        QCOMPARE(firstId, QString("menu_confirm"));
        QCoreApplication::processEvents();
        auto findVisualItem = [](auto&& self, QQuickItem* item, const QString& name) -> QObject* {
            if (!item) return nullptr;
            if (item->objectName() == name) return item;
            for (QQuickItem* child : item->childItems()) {
                if (QObject* found = self(self, child, name)) return found;
            }
            return nullptr;
        };
        auto findItem = [&](const QString& name) -> QObject* {
            if (auto* found = root->findChild<QObject*>(name)) return found;
            return findVisualItem(findVisualItem, window->contentItem(), name);
        };
        auto bindingButton = [&](const QString& name) -> QObject* {
            return findItem(name);
        };
        QTRY_VERIFY_WITH_TIMEOUT(bindingButton("binding-0") != nullptr, 2000);
        auto* firstBindingButton = bindingButton("binding-0");
        QVERIFY(firstBindingButton);
        QVERIFY(!bindingButton("binding-key-0"));
        QVERIFY(!bindingButton("binding-pad-0"));
        const auto firstAction = firstActions.first().toMap();
        QCOMPARE(firstBindingButton->property("text").toString(), firstAction.value("tokenLabel").toString());
        QVERIFY(!firstBindingButton->property("text").toString().contains("/"));

        auto* separator = qobject_cast<QQuickItem*>(findItem("pageHeaderSeparator"));
        auto* tabsRow = qobject_cast<QQuickItem*>(findItem("controlsTabsRow"));
        auto* controlsPage = qobject_cast<QQuickItem*>(findItem("controlsPage"));
        QVERIFY(separator);
        QVERIFY(tabsRow);
        QVERIFY(controlsPage);
        auto sceneY = [](QQuickItem* item) { return item->mapToScene(QPointF(0, 0)).y(); };
        QVERIFY(sceneY(separator) < sceneY(tabsRow));
        QVERIFY(sceneY(tabsRow) < sceneY(controlsPage));

        auto* combo = findItem("controlProfileCombo");
        QVERIFY(combo);
        QCOMPARE(combo->property("placeholderText").toString(), QString("Выберите профиль"));
        QCOMPARE(root->property("profileFilter").toString(), QString("keyboard"));
        QCOMPARE(combo->property("options").toStringList(), (QStringList{"default_keyboard"}));
        QCOMPARE(combo->property("currentIndex").toInt(), 0);
        auto* keyboardRadio = findItem("deviceTypeKeyboardRadio");
        auto* gamepadRadio = findItem("deviceTypeGamepadRadio");
        QVERIFY(keyboardRadio);
        QVERIFY(gamepadRadio);
        QVERIFY(keyboardRadio->property("checked").toBool());
        QVERIFY(!gamepadRadio->property("checked").toBool());
        QCOMPARE(controller.controlDevice(), QString("keyboard"));

        auto* scrollBar = findItem("controlBindingsScrollBar");
        QVERIFY(scrollBar);
        QTRY_VERIFY_WITH_TIMEOUT(scrollBar->property("size").toDouble() < 1.0, 2000);

        QTRY_VERIFY_WITH_TIMEOUT(findItem("mouseSettingsPanel") != nullptr, 2000);
        auto* mousePanel = findItem("mouseSettingsPanel");
        QVERIFY(mousePanel->property("visible").toBool());
        for (const char* mouseObject : {"mouseSensitivitySlider", "mouseCenterRateSlider",
                                        "mouseInvertXButton", "mouseInvertYButton", "mouseErrorText"}) {
            QVERIFY2(findItem(mouseObject), mouseObject);
        }

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 4);
        QCoreApplication::processEvents();
        action(controller, 4);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("profileFilter").toString(), QString("gamepad"));
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        QCOMPARE(controller.controlDevice(), QString("keyboard"));
        QVERIFY(gamepadRadio->property("checked").toBool());
        QVERIFY(!keyboardRadio->property("checked").toBool());
        QCOMPARE(combo->property("options").toStringList(), (QStringList{"default_gamepad"}));
        QCOMPARE(combo->property("currentIndex").toInt(), -1);
        root->setProperty("contentIndex", 0);
        action(controller, 4);
        QVERIFY(combo->property("menuOpen").toBool());
        QCOMPARE(combo->property("highlightedIndex").toInt(), 0);
        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(!combo->property("menuOpen").toBool());
        QCOMPARE(controller.activeControlProfile(), QString("default_gamepad"));
        QCOMPARE(controller.controlDevice(), QString("gamepad0"));
        QCOMPARE(root->property("profileFilter").toString(), QString("gamepad"));
        QCOMPARE(combo->property("currentIndex").toInt(), 0);
        QCOMPARE(combo->property("options").toStringList(), (QStringList{"default_gamepad"}));
        QVERIFY(gamepadRadio->property("checked").toBool());

        root->setProperty("contentIndex", 3);
        action(controller, 4);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("profileFilter").toString(), QString("keyboard"));
        QCOMPARE(controller.activeControlProfile(), QString("default_gamepad"));
        QCOMPARE(controller.controlDevice(), QString("gamepad0"));
        QVERIFY(keyboardRadio->property("checked").toBool());
        QVERIFY(!gamepadRadio->property("checked").toBool());
        QCOMPARE(combo->property("options").toStringList(), (QStringList{"default_keyboard"}));
        QCOMPARE(combo->property("currentIndex").toInt(), -1);
        root->setProperty("contentIndex", 0);
        action(controller, 4);
        QVERIFY(combo->property("menuOpen").toBool());
        QCOMPARE(combo->property("highlightedIndex").toInt(), 0);
        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(!combo->property("menuOpen").toBool());
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        QCOMPARE(controller.controlDevice(), QString("keyboard"));
        QCOMPARE(root->property("profileFilter").toString(), QString("keyboard"));
        QCOMPARE(combo->property("currentIndex").toInt(), 0);

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 3);
        action(controller, 3);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("profileFilter").toString(), QString("gamepad"));
        QCOMPARE(root->property("contentIndex").toInt(), 4);
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        action(controller, 2);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("profileFilter").toString(), QString("keyboard"));
        QCOMPARE(root->property("contentIndex").toInt(), 3);
        root->setProperty("contentIndex", 0);
        action(controller, 4);
        QVERIFY(combo->property("menuOpen").toBool());
        action(controller, 5);
        QVERIFY(!combo->property("menuOpen").toBool());
        root->setProperty("contentIndex", 0);
        action(controller, 4);
        QVERIFY(combo->property("menuOpen").toBool());
        QVERIFY(QMetaObject::invokeMethod(root, "activateControl", Q_ARG(QVariant, 8)));
        QVERIFY(!combo->property("menuOpen").toBool());
        QCOMPARE(root->property("controlTab").toString(), QString("Диагностика"));
        QCOMPARE(root->property("contentIndex").toInt(), 8);
        QVERIFY(QMetaObject::invokeMethod(root, "activateControl", Q_ARG(QVariant, 7)));
        QCOMPARE(root->property("controlTab").toString(), QString("Назначения"));
        QCOMPARE(root->property("contentIndex").toInt(), 7);

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 9);
        auto* overlay = root->findChild<QObject*>("captureOverlay");
        QVERIFY(overlay);
        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(controller.capturing());
        QCOMPARE(controller.captureKind(), QString("key"));
        QVERIFY(overlay->property("visible").toBool());
        controller.captureKey(Qt::Key_F6);
        QCoreApplication::processEvents();
        QVERIFY(!controller.capturing());
        QVERIFY(!overlay->property("visible").toBool());
        QVERIFY(controller.actionBindingsDirty());
        QVERIFY(controller.actionBindingsError().isEmpty());
        QVERIFY(controller.actionBindingConflicts().isEmpty());

        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(controller.capturing());
        QCOMPARE(controller.captureKind(), QString("key"));
        QVERIFY(overlay->property("visible").toBool());
        controller.capturePadToken("L3");
        QVERIFY(controller.capturing());
        controller.cancelCapture();
        QCoreApplication::processEvents();
        QVERIFY(!controller.capturing());
        QVERIFY(!overlay->property("visible").toBool());

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 6);
        action(controller, 4);
        QCoreApplication::processEvents();
        const QString bindingsPath = f.root + "/config/Bindings.default_keyboard.ini";
        QVERIFY(QFileInfo::exists(bindingsPath));
        QVERIFY(!controller.actionBindingsDirty());
        QVERIFY(!controller.controlsDirty());
        QVERIFY(readBytes(bindingsPath).contains("[Bindings]\nversion=2\nprofile=default_keyboard\ndevice=keyboard"));
        QVERIFY(readBytes(bindingsPath).contains("menu_confirm=F6"));

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 8);
        action(controller, 4);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("controlTab").toString(), QString("Диагностика"));
        QVERIFY(findItem("inputDevicePanel"));
        QVERIFY(findItem("inputTestPanel"));
        QVERIFY(findItem("axisCalibrationPanel"));
        QVERIFY(findItem("inputEventLogPanel"));
        auto* diagnosticsMousePanel = findItem("mouseSettingsPanel");
        QVERIFY(diagnosticsMousePanel);
        QVERIFY(!diagnosticsMousePanel->property("visible").toBool());
        QVERIFY(findItem("refreshGamepadButton"));
        QVERIFY(findItem("resetAxesButton"));
        QVERIFY(findItem("clearInputLogButton"));
        auto* logList = findItem("inputEventLogList");
        QVERIFY(logList);
        QTRY_VERIFY_WITH_TIMEOUT(findItem("axis-deadzone-0") != nullptr, 2000);
        for (int i = 0; i < 4; ++i) {
            const QString suffix = QString::number(i);
            QVERIFY(findItem("axis-deadzone-" + suffix));
            QVERIFY(findItem("axis-sensitivity-" + suffix));
            QVERIFY(findItem("axis-invert-" + suffix));
        }

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 11);
        action(controller, 3);
        QCOMPARE(controller.controlAxes().at(0).toMap().value("deadzone").toDouble(), 0.20);
        root->setProperty("contentIndex", 11);
        action(controller, 2);
        QCOMPARE(controller.controlAxes().at(0).toMap().value("deadzone").toDouble(), 0.15);
        root->setProperty("contentIndex", 12);
        action(controller, 3);
        QCOMPARE(controller.controlAxes().at(0).toMap().value("sensitivity").toDouble(), 1.1);
        root->setProperty("contentIndex", 12);
        action(controller, 2);
        QCOMPARE(controller.controlAxes().at(0).toMap().value("sensitivity").toDouble(), 1.0);
        root->setProperty("contentIndex", 13);
        action(controller, 4);
        QVERIFY(controller.controlAxes().at(0).toMap().value("invert").toBool());
        root->setProperty("contentIndex", 11);
        action(controller, 3);
        QCOMPARE(controller.controlAxes().at(0).toMap().value("deadzone").toDouble(), 0.20);
        root->setProperty("contentIndex", 12);
        action(controller, 3);
        QCOMPARE(controller.controlAxes().at(0).toMap().value("sensitivity").toDouble(), 1.1);
        root->setProperty("contentIndex", 10);
        action(controller, 4);
        QCOMPARE(controller.controlAxes().at(0).toMap().value("deadzone").toDouble(), 0.15);
        QCOMPARE(controller.controlAxes().at(0).toMap().value("sensitivity").toDouble(), 1.0);
        QVERIFY(!controller.controlAxes().at(0).toMap().value("invert").toBool());

        controller.handlePadRawState({"CROSS"});
        QCoreApplication::processEvents();
        QCOMPARE(logList->property("count").toInt(), 1);
        controller.handlePadRawState({"CROSS", "START"});
        QCoreApplication::processEvents();
        QCOMPARE(logList->property("count").toInt(), 2);
        controller.handlePadRawState({"START"});
        QCoreApplication::processEvents();
        QCOMPARE(logList->property("count").toInt(), 3);
        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 23);
        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(controller.gamepadEventLog().isEmpty());
        QCOMPARE(logList->property("count").toInt(), 0);

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 7);
        action(controller, 4);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("controlTab").toString(), QString("Назначения"));
        auto* restoredList = root->findChild<QObject*>("controlBindingsList");
        QVERIFY(restoredList);
        QCOMPARE(restoredList->property("count").toInt(), static_cast<int>(sections.size()));
        QVERIFY(mousePanel->property("visible").toBool());
        const int mouseBase = root->property("mouseControlBase").toInt();
        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", mouseBase);
        QCoreApplication::processEvents();
        QVERIFY(findItem("mouseSensitivitySlider"));
        QTRY_VERIFY_WITH_TIMEOUT(restoredList->property("contentY").toDouble() > 0, 2000);
        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
        engine.rootObjects().clear();
    }

    void profileAndDeviceDialogsUi() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        root->setProperty("wizardOpen", false);
        auto* window = qobject_cast<QQuickWindow*>(root);
        QVERIFY(window);
        window->showNormal();
        QCoreApplication::processEvents();
        const QStringList pages = root->property("pages").toStringList();
        root->setProperty("navIndex", pages.indexOf("Управление"));
        root->setProperty("focusZone", 0);
        action(controller, 4);
        QCoreApplication::processEvents();

        auto findVisualItem = [](auto&& self, QQuickItem* item, const QString& name) -> QObject* {
            if (!item) return nullptr;
            if (item->objectName() == name) return item;
            for (QQuickItem* child : item->childItems()) {
                if (QObject* found = self(self, child, name)) return found;
            }
            return nullptr;
        };
        auto findItem = [&](const QString& name) -> QObject* {
            if (auto* found = root->findChild<QObject*>(name)) return found;
            return findVisualItem(findVisualItem, window->contentItem(), name);
        };
        auto* profileCombo = findItem("controlProfileCombo");
        QVERIFY(profileCombo);
        auto* deleteButton = findItem("profileDeleteButton");
        QVERIFY(deleteButton);
        QVERIFY(!deleteButton->property("enabled").toBool());
        QCOMPARE(root->property("profileFilter").toString(), QString("keyboard"));
        QCOMPARE(profileCombo->property("options").toStringList(), (QStringList{"default_keyboard"}));
        QCOMPARE(profileCombo->property("currentIndex").toInt(), 0);

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 1);
        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(root->property("newProfileDialogOpen").toBool());
        auto* newProfileOverlay = findItem("newProfileDialogOverlay");
        QVERIFY(newProfileOverlay);
        QVERIFY(newProfileOverlay->property("visible").toBool());
        auto* choice0 = findItem("newProfileChoice-0");
        auto* choice1 = findItem("newProfileChoice-1");
        QVERIFY(choice0);
        QVERIFY(choice1);
        QCOMPARE(choice0->property("text").toString(), QString("default keyboard"));
        QCOMPARE(choice1->property("text").toString(), QString("default gamepad"));
        QVERIFY(findItem("newProfileCancelButton"));
        action(controller, 5);
        QCoreApplication::processEvents();
        QVERIFY(!root->property("newProfileDialogOpen").toBool());
        QVERIFY(!newProfileOverlay->property("visible").toBool());

        action(controller, 4);
        QCoreApplication::processEvents();
        action(controller, 1);
        QCOMPARE(root->property("newProfileChoiceIndex").toInt(), 1);
        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(!root->property("newProfileDialogOpen").toBool());
        QCOMPARE(controller.activeControlProfile(), QString("profile1"));
        QCOMPARE(controller.controlDevice(), QString("gamepad0"));
        QCOMPARE(controller.controlDeviceLabel(), QString("Геймпад 1"));
        QCOMPARE(controller.controlCaptureKind(), QString("pad"));
        QVERIFY(controller.controlProfileDeletable());
        QVERIFY(controller.actionBindingsDirty());
        QCOMPARE(root->property("focusZone").toInt(), 1);
        QCOMPARE(root->property("contentIndex").toInt(), 1);
        QCOMPARE(root->property("profileFilter").toString(), QString("gamepad"));
        QCOMPARE(profileCombo->property("options").toStringList(), (QStringList{"default_gamepad", "profile1"}));
        QCOMPARE(profileCombo->property("currentIndex").toInt(), 1);
        QVERIFY(deleteButton->property("enabled").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(findItem("binding-0") && findItem("binding-0")->property("text").toString() == QString("Cross/A"), 2000);

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 9);
        auto* overlay = root->findChild<QObject*>("captureOverlay");
        QVERIFY(overlay);
        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(controller.capturing());
        QCOMPARE(controller.captureKind(), QString("pad"));
        QVERIFY(overlay->property("visible").toBool());
        QVERIFY(root->findChild<QObject*>("capturePrompt")->property("text").toString().contains("START + SELECT"));
        controller.captureKey(Qt::Key_F6);
        QVERIFY(controller.capturing());
        controller.capturePadToken("CROSS");
        QCoreApplication::processEvents();
        QVERIFY(!controller.capturing());
        QVERIFY(!overlay->property("visible").toBool());
        QVERIFY(controller.actionBindingsDirty());
        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(controller.capturing());
        QCOMPARE(controller.captureKind(), QString("pad"));
        controller.cancelCapture();
        QCoreApplication::processEvents();
        QVERIFY(!controller.capturing());
        QVERIFY(controller.saveActionBindings());
        QVERIFY(!controller.actionBindingsDirty());

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 0);
        action(controller, 2);
        QCoreApplication::processEvents();
        QCOMPARE(controller.activeControlProfile(), QString("default_gamepad"));
        QCOMPARE(root->property("profileFilter").toString(), QString("gamepad"));
        QCOMPARE(profileCombo->property("currentIndex").toInt(), 0);
        action(controller, 3);
        QCoreApplication::processEvents();
        QCOMPARE(controller.activeControlProfile(), QString("profile1"));
        QCOMPARE(root->property("profileFilter").toString(), QString("gamepad"));
        QCOMPARE(profileCombo->property("currentIndex").toInt(), 1);

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 1);
        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(root->property("newProfileDialogOpen").toBool());
        QCOMPARE(root->property("newProfileChoiceIndex").toInt(), 0);
        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(!root->property("newProfileDialogOpen").toBool());
        QCOMPARE(controller.activeControlProfile(), QString("profile2"));
        QCOMPARE(controller.controlDevice(), QString("keyboard"));
        QCOMPARE(controller.controlCaptureKind(), QString("key"));
        QVERIFY(controller.actionBindingsDirty());
        QCOMPARE(root->property("profileFilter").toString(), QString("keyboard"));
        QCOMPARE(root->property("contentIndex").toInt(), 1);
        QCOMPARE(profileCombo->property("options").toStringList(), (QStringList{"default_keyboard", "profile2"}));
        QCOMPARE(profileCombo->property("currentIndex").toInt(), 1);
        QVERIFY(controller.saveActionBindings());

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 4);
        action(controller, 4);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("profileFilter").toString(), QString("gamepad"));
        QCOMPARE(controller.activeControlProfile(), QString("profile2"));
        QCOMPARE(controller.controlDevice(), QString("keyboard"));
        QCOMPARE(profileCombo->property("options").toStringList(), (QStringList{"default_gamepad", "profile1"}));
        QCOMPARE(profileCombo->property("currentIndex").toInt(), -1);
        root->setProperty("contentIndex", 0);
        action(controller, 4);
        QVERIFY(profileCombo->property("menuOpen").toBool());
        QCOMPARE(profileCombo->property("highlightedIndex").toInt(), 0);
        action(controller, 1);
        QCOMPARE(profileCombo->property("highlightedIndex").toInt(), 1);
        action(controller, 4);
        QCoreApplication::processEvents();
        QVERIFY(!profileCombo->property("menuOpen").toBool());
        QCOMPARE(controller.activeControlProfile(), QString("profile1"));
        QCOMPARE(controller.controlDevice(), QString("gamepad0"));
        QCOMPARE(root->property("profileFilter").toString(), QString("gamepad"));
        QCOMPARE(profileCombo->property("currentIndex").toInt(), 1);

        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 2);
        action(controller, 4);
        QCoreApplication::processEvents();
        QCOMPARE(controller.activeControlProfile(), QString("default_keyboard"));
        QCOMPARE(controller.controlDevice(), QString("keyboard"));
        QCOMPARE(root->property("profileFilter").toString(), QString("keyboard"));
        QCOMPARE(profileCombo->property("options").toStringList(), (QStringList{"default_keyboard", "profile2"}));
        QCOMPARE(profileCombo->property("currentIndex").toInt(), 0);
        QVERIFY(!deleteButton->property("enabled").toBool());
        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
        engine.rootObjects().clear();
    }

    void soundGraphicsCaptureAndBigPictureUi() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QFile unified(launcher::GameConfig::configPath(f.root));
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QCOMPARE(controller.volume(), 5);
        controller.setVolume(42);
        QCOMPARE(controller.volume(), 42);
        controller.setMuted(true);
        QVERIFY(controller.muted());
        controller.setMuted(false);
        QCOMPARE(controller.volume(), 42);
        controller.saveUiGeometry(1190, 730);
        controller.setVolume(0);
        QVERIFY(unified.open(QIODevice::ReadOnly));
        const auto unifiedText = unified.readAll();
        QVERIFY(unifiedText.contains("last_volume=42"));
        QVERIFY(unifiedText.contains("window_width=1190"));
        QVERIFY(unifiedText.contains("window_height=730"));
        unified.close();
        launcher::LauncherController mutedRestart(f.root, f.expected);
        QVERIFY(mutedRestart.muted());
        controller.setVolume(42);

        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        auto* window = qobject_cast<QQuickWindow*>(root);
        QVERIFY(window);
        root->setProperty("width", 1280);
        root->setProperty("height", 800);
        window->showNormal();
        QCoreApplication::processEvents();
        root->setProperty("currentPage", "Звук");
        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 0);
        auto* volumeSlider = root->findChild<QObject*>("volumeSlider");
        QVERIFY(volumeSlider);
        QCOMPARE(volumeSlider->property("from").toDouble(), 0.0);
        QCOMPARE(volumeSlider->property("to").toDouble(), 100.0);
        QCOMPARE(volumeSlider->property("stepSize").toDouble(), 1.0);
        QCOMPARE(volumeSlider->property("value").toDouble(), 42.0);
        action(controller, 4);
        QCOMPARE(controller.volume(), 42);
        action(controller, 2);
        QCOMPARE(controller.volume(), 37);
        action(controller, 3);
        QCOMPARE(controller.volume(), 42);
        root->setProperty("contentIndex", 1);
        auto* muteButton = root->findChild<QObject*>("muteButton");
        QVERIFY(muteButton);
        const bool wasMuted = controller.muted();
        action(controller, 4);
        QCOMPARE(controller.muted(), !wasMuted);
        controller.setMuted(wasMuted);
        root->setProperty("currentPage", "Графика");
        auto* options = root->findChild<QObject*>("graphicsOptions");
        QVERIFY(options);
        QCOMPARE(options->property("count").toInt(), 7);
        for (int i=0; i<7; ++i) {
            QQuickItem* option = nullptr;
            QVERIFY(QMetaObject::invokeMethod(options, "itemAt", Q_RETURN_ARG(QQuickItem*, option), Q_ARG(int, i)));
            QVERIFY(option);
            QVERIFY(!option->property("enabled").toBool());
            QVERIFY(option->property("text").toString().contains("Пока не поддерживается движком"));
        }
        auto* perfOptions = root->findChild<QObject*>("perfOverlayOptions");
        QVERIFY(perfOptions);
        QCOMPARE(perfOptions->property("count").toInt(), 4);
        root->setProperty("currentPage", "Управление");
        QCoreApplication::processEvents();
        controller.startCapture("button:0", "key");
        QVERIFY(root->findChild<QObject*>("captureOverlay")->property("visible").toBool());
        QVERIFY(root->findChild<QObject*>("capturePrompt")->property("text").toString().contains("Back"));
        action(controller, 1);
        QVERIFY(controller.capturing());
        action(controller, 5);
        QVERIFY(!controller.capturing());
        QVERIFY(!root->findChild<QObject*>("captureOverlay")->property("visible").toBool());
        controller.selectControlProfile("default_gamepad");
        QCOMPARE(controller.controlCaptureKind(), QString("pad"));
        controller.startCapture("button:0", "pad");
        QVERIFY(root->findChild<QObject*>("capturePrompt")->property("text").toString().contains("START + SELECT"));
        action(controller, 5);
        QVERIFY(controller.capturing());
        controller.cancelCapture();
        controller.selectControlProfile("default_keyboard");
        controller.startCapture("button:0", "key");
        auto* mainColumn = root->findChild<QObject*>("mainColumn");
        QVERIFY(QMetaObject::invokeMethod(mainColumn, "forceActiveFocus"));
        QTest::keyClick(window, Qt::Key_R);
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["token"].toString(), "R");
        QCOMPARE(controller.controlBindings()[0].toMap()["tokenLabel"].toString(), "R");
        root->setProperty("contentIndex", 6);
        action(controller, 4);
        root->setProperty("navIndex", 2);
        root->setProperty("contentIndex", 35);
        QCoreApplication::processEvents();
        auto* bindingsList = root->findChild<QObject*>("controlBindingsList");
        QVERIFY(bindingsList);
        QVERIFY(bindingsList->property("contentY").toDouble() > 0);
        root->setProperty("contentIndex", 45);
        QCOMPARE(root->property("contentIndex").toInt(), 45);
        QCOMPARE(controller.controlAxes().size(), 4);
        root->setProperty("contentIndex", 7);
        QCoreApplication::processEvents();
        window->grabWindow().save(screenshotPath("launcher-ui-controls.png"));
        root->setProperty("navIndex", 0);
        root->setProperty("focusZone", 0);
        action(controller, 6);
        QVERIFY(root->property("bigPicture").toBool());
        QCOMPARE(root->property("navIndex").toInt(), 0);
        emit controller.gameFailed("test launch failure");
        QVERIFY(root->property("bigPicture").toBool());
        QTRY_COMPARE(window->visibility(), QWindow::FullScreen);
        QVERIFY(QMetaObject::invokeMethod(root, "saveUiState"));
        QVERIFY(unified.open(QIODevice::ReadOnly));
        QVERIFY(unified.readAll().contains("window_width=1280"));
        action(controller, 1);
        QCOMPARE(root->property("navIndex").toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(mainColumn, "forceActiveFocus"));
        QTest::keyClick(window, Qt::Key_F11);
        QVERIFY(!root->property("bigPicture").toBool());
        root->setProperty("bigPicture", true);
        root->setProperty("navIndex", 2);
        root->setProperty("focusZone", 0);
        root->setProperty("contentIndex", 7);
        QCoreApplication::processEvents();
        window->grabWindow().save(screenshotPath("launcher-ui-bigpicture.png"));
        root->setProperty("bigPicture", false);
        action(controller, 6);
        QVERIFY(root->property("bigPicture").toBool());
        action(controller, 6);
        QVERIFY(!root->property("bigPicture").toBool());
        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
        engine.rootObjects().clear();
    }
    void perfOverlaySelectionPersistsAndRejectsInvalid() {
        Fixture f;
        QVERIFY(f.create());
        QByteArray custom = f.config(f.iso, {}, {});
        const QByteArray oldGraphics = "[Graphics]\nlive_scale=1\n";
        QVERIFY(custom.contains(oldGraphics));
        custom.replace(oldGraphics,
            "[Graphics]\n; keep graphics comment\nlive_scale=2\nperf_overlay=detailed\nunknown_graphics=preserve\n");
        const QByteArray oldWindow = "window_width=1280\nwindow_height=800";
        QVERIFY(custom.contains(oldWindow));
        custom.replace(oldWindow, "window_width=1111\nwindow_height=777");
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), custom));

        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QCOMPARE(controller.perfOverlay(), QString("detailed"));
        QCOMPARE(controller.loadUiGeometry().value(0).toInt(), 1111);
        QCOMPARE(controller.loadUiGeometry().value(1).toInt(), 777);

        const QStringList values{"off", "simple", "detailed", "profiler"};
        const QStringList labelWords{"Выкл", "Простой", "Подробный", "Профайлер"};
        const QVariantList options = controller.perfOverlayOptions();
        QCOMPARE(options.size(), 4);
        const QRegularExpression cyrillic("[А-Яа-я]");
        for (int i = 0; i < 4; ++i) {
            const QVariantMap option = options[i].toMap();
            QCOMPARE(option["value"].toString(), values[i]);
            const QString label = option["label"].toString();
            const QString description = option["description"].toString();
            QVERIFY(!label.isEmpty());
            QVERIFY(!description.isEmpty());
            QVERIFY(label.contains(labelWords[i]));
            QVERIFY(cyrillic.match(label).hasMatch());
            QVERIFY(cyrillic.match(description).hasMatch());
            QCOMPARE(option["current"].toBool(), values[i] == "detailed");
        }
        QVERIFY(options[1].toMap()["label"].toString().contains("FPS"));
        QVERIFY(options[2].toMap()["label"].toString().contains("график"));
        QVERIFY(options[3].toMap()["label"].toString().contains("CPU/GPU/native/latch"));

        auto readConfig = [&]() {
            QFile file(launcher::GameConfig::configPath(f.root));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };

        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        auto* window = qobject_cast<QQuickWindow*>(root);
        QVERIFY(window);
        root->setProperty("width", 1280);
        root->setProperty("height", 800);
        window->showNormal();
        QCoreApplication::processEvents();
        root->setProperty("currentPage", "Графика");
        root->setProperty("focusZone", 1);
        QCoreApplication::processEvents();

        auto* perfOptions = root->findChild<QObject*>("perfOverlayOptions");
        QVERIFY(perfOptions);
        QCOMPARE(perfOptions->property("count").toInt(), 4);
        for (int i = 0; i < 4; ++i) {
            QQuickItem* item = nullptr;
            QVERIFY(QMetaObject::invokeMethod(perfOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, i)));
            QVERIFY(item);
            const QString expectedText = (values[i] == "detailed" ? QString("✓  ") : QString())
                + options[i].toMap()["label"].toString();
            QCOMPARE(item->property("text").toString(), expectedText);
            QCOMPARE(item->property("current").toBool(), values[i] == "detailed");
        }
        auto* hint = root->findChild<QObject*>("perfOverlayHint");
        QVERIFY(hint);
        QVERIFY(hint->property("text").toString().contains("F9"));
        QVERIFY(hint->property("text").toString().contains("накладные расходы"));
        auto* description = root->findChild<QObject*>("perfOverlayDescription");
        QVERIFY(description);
        QVERIFY(description->property("visible").toBool());
        QCOMPARE(description->property("text").toString(), options[2].toMap()["description"].toString());
        auto* disabledOptions = root->findChild<QObject*>("graphicsOptions");
        QVERIFY(disabledOptions);
        QCOMPARE(disabledOptions->property("count").toInt(), 7);
        const QStringList graphicsNames{
            "Режим окна", "Монитор", "Разрешение", "Пропорции",
            "Внутренний масштаб", "Вертикальная синхронизация", "Фильтрация текстур"
        };
        for (int i = 0; i < 7; ++i) {
            QQuickItem* item = nullptr;
            QVERIFY(QMetaObject::invokeMethod(disabledOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, i)));
            QVERIFY(item);
            QVERIFY(!item->property("enabled").toBool());
            const QString text = item->property("text").toString();
            QVERIFY(text.contains(graphicsNames[i]));
            QVERIFY(text.contains("Пока не поддерживается движком"));
            QVERIFY(!text.contains("Счётчик FPS"));
        }

        root->setProperty("width", 1120);
        root->setProperty("height", 700);
        root->setProperty("currentPage", "Графика");
        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 3);
        QCoreApplication::processEvents();
        auto* scrollObject = root->findChild<QObject*>("graphicsScroll");
        QVERIFY(scrollObject);
        auto* scroll = qobject_cast<QQuickItem*>(scrollObject);
        QVERIFY(scroll);
        auto selectedOptionVisible = [&]() {
            QQuickItem* option = nullptr;
            if (!QMetaObject::invokeMethod(perfOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, option), Q_ARG(int, 3)) ||
                    !option)
                return false;
            const QPointF pos = option->mapToItem(scroll, QPointF(0, 0));
            const qreal epsilon = 0.5;
            return option->property("selected").toBool()
                && pos.y() >= -epsilon
                && pos.y() + option->height() <= scroll->height() + epsilon;
        };
        QTRY_VERIFY_WITH_TIMEOUT(selectedOptionVisible(), 3000);
        root->setProperty("width", 1280);
        root->setProperty("height", 800);
        QCoreApplication::processEvents();

        controller.setVolume(42);
        controller.saveUiGeometry(1190, 730);
        QByteArray saved = readConfig();
        QVERIFY(saved.contains("perf_overlay=detailed"));
        QVERIFY(saved.contains("live_scale=2"));
        QVERIFY(saved.contains("; keep graphics comment"));
        QVERIFY(saved.contains("unknown_graphics=preserve"));
        QVERIFY(saved.contains("window_width=1190"));
        QVERIFY(saved.contains("window_height=730"));
        QVERIFY(saved.contains("EXTRA=preserve"));

        for (int i = 0; i < 4; ++i) {
            root->setProperty("focusZone", 1);
            root->setProperty("contentIndex", i);
            action(controller, 4);
            QCOMPARE(controller.perfOverlay(), values[i]);
            QCoreApplication::processEvents();
            saved = readConfig();
            QVERIFY(saved.contains(("perf_overlay=" + values[i]).toUtf8()));
            QVERIFY(saved.contains("live_scale=2"));
            QVERIFY(saved.contains("; keep graphics comment"));
            QVERIFY(saved.contains("unknown_graphics=preserve"));
            QVERIFY(saved.contains("EXTRA=preserve"));
            QCOMPARE(description->property("text").toString(), options[i].toMap()["description"].toString());
            QVERIFY(description->property("visible").toBool());
            for (int j = 0; j < 4; ++j) {
                QQuickItem* item = nullptr;
                QVERIFY(QMetaObject::invokeMethod(perfOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, j)));
                QVERIFY(item);
                QCOMPARE(item->property("current").toBool(), j == i);
                QCOMPARE(item->property("selected").toBool(), j == i);
                const QString expectedText = (j == i ? QString("✓  ") : QString())
                    + options[j].toMap()["label"].toString();
                QCOMPARE(item->property("text").toString(), expectedText);
            }
        }

        QVERIFY(controller.setPerfOverlay("off"));
        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 0);
        action(controller, 3);
        QCOMPARE(controller.perfOverlay(), QString("simple"));
        QCOMPARE(root->property("contentIndex").toInt(), 1);
        action(controller, 2);
        QCOMPARE(controller.perfOverlay(), QString("off"));
        QCOMPARE(root->property("contentIndex").toInt(), 0);
        QVERIFY(controller.setPerfOverlay("profiler"));
        root->setProperty("contentIndex", 3);
        action(controller, 3);
        QCOMPARE(controller.perfOverlay(), QString("off"));
        QCOMPARE(root->property("contentIndex").toInt(), 0);
        action(controller, 2);
        QCOMPARE(controller.perfOverlay(), QString("profiler"));
        QCOMPARE(root->property("contentIndex").toInt(), 3);

        QCOMPARE(description->property("text").toString(), options[3].toMap()["description"].toString());
        QVERIFY(description->property("text").toString().contains("накладные расходы"));
        QVERIFY(controller.setPerfOverlay("off"));
        QCoreApplication::processEvents();
        QCOMPARE(description->property("text").toString(), options[0].toMap()["description"].toString());
        QVERIFY(description->property("text").toString().contains("Без оверлея"));

        auto* mainColumn = root->findChild<QObject*>("mainColumn");
        QVERIFY(mainColumn);
        QVERIFY(QMetaObject::invokeMethod(mainColumn, "forceActiveFocus"));
        QTRY_VERIFY_WITH_TIMEOUT(mainColumn->property("activeFocus").toBool(), 2000);
        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 1);
        QCoreApplication::processEvents();
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(root->property("contentIndex").toInt(), 2);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(controller.perfOverlay(), QString("detailed"));
        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(controller.perfOverlay(), QString("profiler"));
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(controller.perfOverlay(), QString("detailed"));

        const QByteArray beforeInvalid = readConfig();
        for (const QString& invalid : {QString("turbo"), QString("Simple"), QString("")}) {
            QVERIFY(!controller.setPerfOverlay(invalid));
            QVERIFY(!controller.graphicsError().isEmpty());
            QCOMPARE(readConfig(), beforeInvalid);
        }
        QCoreApplication::processEvents();
        auto* graphicsError = root->findChild<QObject*>("graphicsErrorText");
        QVERIFY(graphicsError);
        QVERIFY(graphicsError->property("visible").toBool());
        QVERIFY(!graphicsError->property("text").toString().isEmpty());
        QVERIFY(controller.setPerfOverlay("simple"));
        QVERIFY(controller.graphicsError().isEmpty());
        QCoreApplication::processEvents();
        QVERIFY(!graphicsError->property("visible").toBool());
        saved = readConfig();
        QVERIFY(saved.contains("perf_overlay=simple"));
        QVERIFY(saved.contains("live_scale=2"));
        QVERIFY(saved.contains("; keep graphics comment"));
        QVERIFY(saved.contains("unknown_graphics=preserve"));
        QVERIFY(saved.contains("EXTRA=preserve"));

        const QByteArray beforeBlocked = readConfig();
        controller.launching = true;
        QVERIFY(!controller.setPerfOverlay("detailed"));
        QVERIFY(controller.graphicsError().contains("во время игры"));
        QCOMPARE(readConfig(), beforeBlocked);
        controller.launching = false;
        controller.kitBuildActive = true;
        QVERIFY(!controller.setPerfOverlay("detailed"));
        QVERIFY(controller.graphicsError().contains("во время сборки"));
        QCOMPARE(readConfig(), beforeBlocked);
        controller.kitBuildActive = false;
        QVERIFY(controller.setPerfOverlay("simple"));
        QVERIFY(controller.graphicsError().isEmpty());

        QVERIFY(controller.setPerfOverlay("profiler"));
        root->setProperty("focusZone", 0);
        root->setProperty("navIndex", 0);
        action(controller, 4);
        QCOMPARE(root->property("currentPage").toString(), QString("Главная"));
        root->setProperty("focusZone", 0);
        root->setProperty("navIndex", 3);
        action(controller, 4);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("currentPage").toString(), QString("Графика"));
        QCOMPARE(root->property("contentIndex").toInt(), 3);
        {
            QQuickItem* currentOption = nullptr;
            QQuickItem* firstOption = nullptr;
            QVERIFY(QMetaObject::invokeMethod(perfOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, currentOption), Q_ARG(int, 3)));
            QVERIFY(QMetaObject::invokeMethod(perfOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, firstOption), Q_ARG(int, 0)));
            QVERIFY(currentOption);
            QVERIFY(firstOption);
            QVERIFY(currentOption->property("selected").toBool());
            QVERIFY(currentOption->property("current").toBool());
            QVERIFY(currentOption->property("text").toString().startsWith("✓"));
            QVERIFY(!firstOption->property("selected").toBool());
            QCOMPARE(firstOption->property("text").toString(), options[0].toMap()["label"].toString());
            QCOMPARE(description->property("text").toString(), options[3].toMap()["description"].toString());
        }

        QVERIFY(controller.setPerfOverlay("detailed"));
        QCoreApplication::processEvents();
        QCOMPARE(root->property("contentIndex").toInt(), 2);
        root->setProperty("focusZone", 0);
        root->setProperty("navIndex", 0);
        action(controller, 4);
        QCOMPARE(root->property("currentPage").toString(), QString("Главная"));
        root->setProperty("focusZone", 0);
        root->setProperty("navIndex", 3);
        action(controller, 4);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("currentPage").toString(), QString("Графика"));
        QCOMPARE(root->property("contentIndex").toInt(), 2);
        {
            QQuickItem* detailedOption = nullptr;
            QQuickItem* profilerOption = nullptr;
            QVERIFY(QMetaObject::invokeMethod(perfOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, detailedOption), Q_ARG(int, 2)));
            QVERIFY(QMetaObject::invokeMethod(perfOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, profilerOption), Q_ARG(int, 3)));
            QVERIFY(detailedOption);
            QVERIFY(profilerOption);
            QVERIFY(detailedOption->property("selected").toBool());
            QVERIFY(detailedOption->property("current").toBool());
            QVERIFY(detailedOption->property("text").toString().startsWith("✓"));
            QVERIFY(!profilerOption->property("selected").toBool());
            QVERIFY(!profilerOption->property("current").toBool());
            QCOMPARE(profilerOption->property("text").toString(), options[3].toMap()["label"].toString());
            QCOMPARE(description->property("text").toString(), options[2].toMap()["description"].toString());
        }

        QVERIFY(!controller.setPerfOverlay("invalid"));
        QVERIFY(!controller.graphicsError().isEmpty());
        QByteArray externallyUpdated = readConfig();
        QVERIFY(externallyUpdated.contains("perf_overlay=detailed"));
        externallyUpdated.replace("perf_overlay=detailed", "perf_overlay=profiler");
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), externallyUpdated));
        QSignalSpy graphicsChanged(&controller, &launcher::LauncherController::graphicsChanged);
        controller.launchGame();
        QCOMPARE(controller.perfOverlay(), QString("profiler"));
        QCOMPARE(graphicsChanged.count(), 1);
        QCoreApplication::processEvents();
        QCOMPARE(description->property("text").toString(), options[3].toMap()["description"].toString());
        QVERIFY(controller.graphicsError().isEmpty());
        QQuickItem* reloadedOption = nullptr;
        QVERIFY(QMetaObject::invokeMethod(perfOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, reloadedOption), Q_ARG(int, 3)));
        QVERIFY(reloadedOption);
        QVERIFY(reloadedOption->property("current").toBool());
        QVERIFY(reloadedOption->property("text").toString().startsWith("✓"));

        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
        engine.rootObjects().clear();
    }
    void mouseSettingsAndDebugMenuUi() {
        ScopedEnvironment debugTab("DRAKENGARD_DEBUG_TAB", "1");
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        root->setProperty("wizardOpen", false);
        root->setProperty("currentPage", "Управление");
        root->setProperty("controlTab", "Назначения");
        root->setProperty("focusZone", 1);
        auto* window = qobject_cast<QQuickWindow*>(root);
        QVERIFY(window);
        window->showNormal();
        const int mouseBase = root->property("mouseControlBase").toInt();
        root->setProperty("contentIndex", mouseBase);
        QCoreApplication::processEvents();
        QCOMPARE(root->property("currentPage").toString(), QString("Управление"));
        QCOMPARE(root->property("controlTab").toString(), QString("Назначения"));
        auto findVisualItem = [](auto&& self, QQuickItem* item, const QString& name) -> QObject* {
            if (!item) return nullptr;
            if (item->objectName() == name) return item;
            for (QQuickItem* child : item->childItems()) {
                if (QObject* found = self(self, child, name)) return found;
            }
            return nullptr;
        };
        auto findItem = [&](const QString& name) -> QObject* {
            if (auto* found = root->findChild<QObject*>(name)) return found;
            return findVisualItem(findVisualItem, window->contentItem(), name);
        };
        QTRY_VERIFY_WITH_TIMEOUT(findItem("mouseSettingsPanel") != nullptr, 2000);
        auto* sensitivitySlider = findItem("mouseSensitivitySlider");
        auto* centerSlider = findItem("mouseCenterRateSlider");
        QVERIFY(sensitivitySlider);
        QVERIFY(centerSlider);
        auto* mousePanel = findItem("mouseSettingsPanel");
        QVERIFY(mousePanel);
        QVERIFY(mousePanel->property("visible").toBool());
        QVERIFY(findItem("mouseInvertXButton"));
        QVERIFY(findItem("mouseInvertYButton"));
        QCOMPARE(sensitivitySlider->property("selectedIndex").toInt(), mouseBase);
        QCOMPARE(centerSlider->property("selectedIndex").toInt(), mouseBase + 1);
        const double initialSensitivity = controller.mouseSensitivity();
        const double initialCenterRate = controller.mouseCenterRate();
        root->setProperty("contentIndex", mouseBase);
        action(controller, 3);
        QVERIFY(qAbs(controller.mouseSensitivity() - qRound((initialSensitivity + 0.0005) * 10000) / 10000.0) < 0.000001);
        action(controller, 2);
        QVERIFY(qAbs(controller.mouseSensitivity() - initialSensitivity) < 0.000001);
        root->setProperty("contentIndex", mouseBase + 1);
        action(controller, 3);
        QVERIFY(qAbs(controller.mouseCenterRate() - qRound((initialCenterRate + 0.01) * 100) / 100.0) < 0.000001);
        root->setProperty("contentIndex", mouseBase + 2);
        const bool initialInvertX = controller.mouseInvertX();
        action(controller, 4);
        QCOMPARE(controller.mouseInvertX(), !initialInvertX);
        root->setProperty("contentIndex", mouseBase + 3);
        const bool initialInvertY = controller.mouseInvertY();
        action(controller, 4);
        QCOMPARE(controller.mouseInvertY(), !initialInvertY);
        const double beforeInvalid = controller.mouseSensitivity();
        QVERIFY(!controller.setMouseSettings(2.0, controller.mouseInvertX(), controller.mouseInvertY(), controller.mouseCenterRate()));
        QVERIFY(!controller.mouseError().isEmpty());
        QCOMPARE(controller.mouseSensitivity(), beforeInvalid);

        const int debugNavIndex = root->property("pages").toStringList().indexOf("Debug");
        QVERIFY(debugNavIndex >= 0);
        root->setProperty("navIndex", debugNavIndex);
        root->setProperty("focusZone", 0);
        action(controller, 4);
        QCOMPARE(root->property("currentPage").toString(), QString("Debug"));
        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 0);
        QVERIFY(root->findChild<QObject*>("testMenuToggle"));
        QVERIFY(root->findChild<QObject*>("debugSettingsErrorText"));
        action(controller, 4);
        QVERIFY(controller.testMenuEnabled());
        QFile saved(launcher::GameConfig::configPath(f.root));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const QByteArray text = saved.readAll();
        auto trimmedDecimal = [](double value, int precision) {
            QString result = QString::number(value, 'f', precision);
            while (result.endsWith('0')) result.chop(1);
            if (result.endsWith('.')) result.chop(1);
            return result.toUtf8();
        };
        QVERIFY(text.contains("sensitivity=" + trimmedDecimal(controller.mouseSensitivity(), 4)));
        QVERIFY(text.contains("invert_x=" + QByteArray(controller.mouseInvertX() ? "1" : "0")));
        QVERIFY(text.contains("invert_y=" + QByteArray(controller.mouseInvertY() ? "1" : "0")));
        QVERIFY(text.contains("center_rate=" + trimmedDecimal(controller.mouseCenterRate(), 2)));
        QVERIFY(text.contains("test_menu=1"));
        saved.close();
        action(controller, 4);
        QVERIFY(!controller.testMenuEnabled());
        launcher::LauncherController restarted(f.root, f.expected);
        QCOMPARE(restarted.mouseSensitivity(), controller.mouseSensitivity());
        QCOMPARE(restarted.mouseInvertX(), controller.mouseInvertX());
        QCOMPARE(restarted.mouseInvertY(), controller.mouseInvertY());
        QCOMPARE(restarted.mouseCenterRate(), controller.mouseCenterRate());
        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
        engine.rootObjects().clear();
    }
    void invalidVolumeFallsBackAndMuteRemembersVolume() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        QByteArray brokenAudio = f.original;
        brokenAudio.replace("volume=5", "volume=not-a-number");
        launcher::LauncherController controller(f.root, f.expected);
        QCOMPARE(controller.volume(), 5);
        controller.setVolume(63);
        controller.setMuted(true);
        controller.setMuted(false);
        QCOMPARE(controller.volume(), 63);
    }
    void nativeSlotsImportExportAndUiNavigation() {
        Fixture f; QVERIFY(f.create()); QVERIFY(f.install(f.iso, {}, {}));
        QVERIFY(launcher_test::writeTestSlotFile(f.root + "/saves/slot01.dat", launcher_test::testGameSaveBlob()));
        QVERIFY(launcher_test::writeTestSlotFile(f.root + "/saves/slot02.dat", launcher_test::testGameSaveBlobLonger()));
        QVERIFY(launcher_test::writeTestSlotFile(f.root + "/saves/slot12.dat", launcher_test::testGameSaveBlob()));
        QVERIFY(writeFile(f.root + "/saves/system.dat", launcher_test::testSystemSaveBlob()));
        launcher::LauncherController controller(f.root, f.expected);
        QCOMPARE(controller.activeSaveSlot(), 1);
        QCOMPARE(controller.activeSaveSlotName(), QString("slot01.dat"));
        QCOMPARE(controller.activeSaveSlotInfo(), QString("1:02:03"));
        QCOMPARE(controller.savePlayTime(), QString("2:02:05"));
        QCOMPARE(controller.saveSlots()[0].toMap()["progressText"].toString(), QString("Глава 2 · Стих XIV"));
        QCOMPARE(controller.saveSlots()[0].toMap()["detailsText"].toString(),
                 QString("Персонаж ур. 7 · Дракон ур. 12 · Оружие: 3"));
        QCOMPARE(controller.saveSlots()[1].toMap()["progressText"].toString(), QString("Глава 3 · Стих XV"));
        QCOMPARE(controller.saveSlots()[1].toMap()["detailsText"].toString(),
                 QString("Персонаж ур. 15 · Дракон ур. 25 · Оружие: 5"));
        QCOMPARE(controller.saveSlots().size(), 3);
        QCOMPARE(controller.saveSlots().last().toMap()["fileName"].toString(), QString("slot12.dat"));
        QVERIFY(controller.setActiveSaveSlot(2));
        QCOMPARE(controller.activeSaveSlotInfo(), QString("2:02:05"));
        QFile cfg(launcher::GameConfig::configPath(f.root));
        QVERIFY(cfg.open(QIODevice::ReadOnly));
        QVERIFY(cfg.readAll().contains("active_slot=2"));
        cfg.close();
        launcher::LauncherController restarted(f.root, f.expected);
        QCOMPARE(restarted.activeSaveSlot(), 2);

        const QString card = f.root + "/input.ps2";
        QVERIFY(launcher_test::writeTestPs2Card(card, launcher_test::testGameSaveBlob(), launcher_test::testSystemSaveBlob()));
        QVERIFY(controller.setActiveSaveSlot(1));
        QSignalSpy picker(&controller, &launcher::LauncherController::pickerRequested);
        controller.openBrowser("importPs2", f.root);
        QCOMPARE(picker.takeFirst()[2].toString(), QString("Импорт сохранения из .ps2"));
        controller.applyPickedPath("importPs2", QUrl::fromLocalFile(card));
        QVERIFY(!controller.browserOpen());
        QVERIFY(controller.importChoiceOpen());
        QCOMPARE(controller.importChoiceNewSlot(), 13);
        QQmlApplicationEngine engine; qmlProblems.clear(); auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        QVERIFY(root->findChild<QObject*>("importChoiceOverlay")->property("visible").toBool());
        QVERIFY(root->findChild<QObject*>("importCurrentSlotButton"));
        QVERIFY(root->findChild<QObject*>("importNewSlotButton"));
        QVERIFY(root->findChild<QObject*>("cancelImportChoiceButton"));
        controller.cancelImportChoice();
        QVERIFY(!controller.importChoiceOpen());
        QFile originalSlot(f.root + "/saves/slot01.dat");
        QVERIFY(originalSlot.open(QIODevice::ReadOnly));
        QCOMPARE(originalSlot.readAll(), launcher_test::testGameSaveBlob());
        originalSlot.close();
        controller.openBrowser("importPs2", f.root);
        controller.applyPickedPath("importPs2", QUrl::fromLocalFile(card));
        QVERIFY(controller.importChoiceOpen());
        root->setProperty("importChoiceIndex", 0);
        action(controller, 3);
        QCOMPARE(root->property("importChoiceIndex").toInt(), 1);
        action(controller, 4);
        QVERIFY(!controller.importChoiceOpen());
        QCOMPARE(controller.activeSaveSlot(), 1);
        QFile newSlot(f.root + "/saves/slot13.dat");
        QVERIFY(newSlot.open(QIODevice::ReadOnly));
        QCOMPARE(newSlot.readAll(), launcher_test::testGameSaveBlob());
        controller.openBrowser("importPs2", f.root);
        controller.applyPickedPath("importPs2", QUrl::fromLocalFile(card));
        QVERIFY(controller.acceptImportChoice(false));
        QFile slot(f.root + "/saves/slot01.dat");
        QVERIFY(slot.open(QIODevice::ReadOnly));
        QCOMPARE(slot.readAll(), launcher_test::testGameSaveBlob());
        QFile sys(f.root + "/saves/system.dat");
        QVERIFY(sys.open(QIODevice::ReadOnly));
        QCOMPARE(sys.readAll(), launcher_test::testSystemSaveBlob());
        controller.openBrowser("importPs2", f.root);
        controller.applyPickedPath("importPs2", QUrl::fromLocalFile(card));
        QVERIFY(controller.importChoiceOpen());
        const QByteArray raceBytes = launcher_test::testGameSaveBlobLonger();
        QVERIFY(launcher_test::writeTestSlotFile(f.root + "/saves/slot14.dat", raceBytes));
        QVERIFY(!controller.acceptImportChoice(true));
        QVERIFY(!controller.importChoiceOpen());
        QFile racedSlot(f.root + "/saves/slot14.dat");
        QVERIFY(racedSlot.open(QIODevice::ReadOnly));
        QCOMPARE(racedSlot.readAll(), raceBytes);

        root->setProperty("wizardOpen", false);
        root->setProperty("currentPage", "Сохранения");
        root->setProperty("focusZone", 1);
        auto* window = qobject_cast<QQuickWindow*>(root);
        QVERIFY(window);
        window->showNormal();
        QCoreApplication::processEvents();
        QVERIFY(root->findChild<QObject*>("savesPage"));
        auto* navRepeater = root->findChild<QObject*>("navRepeater");
        QVERIFY(navRepeater);
        const QStringList pages = root->property("pages").toStringList();
        const int savesIndex = pages.indexOf("Сохранения");
        const int soundIndex = pages.indexOf("Звук");
        QVERIFY(savesIndex >= 0 && soundIndex >= 0);
        QQuickItem* savesNav = nullptr;
        QVERIFY(QMetaObject::invokeMethod(navRepeater, "itemAt",
            Q_RETURN_ARG(QQuickItem*, savesNav), Q_ARG(int, savesIndex)));
        QVERIFY(savesNav);
        QVERIFY(savesNav->property("current").toBool());
        QVERIFY(!savesNav->property("selected").toBool());
        root->setProperty("currentPage", "Звук");
        QCoreApplication::processEvents();
        QQuickItem* soundNav = nullptr;
        QVERIFY(QMetaObject::invokeMethod(navRepeater, "itemAt",
            Q_RETURN_ARG(QQuickItem*, soundNav), Q_ARG(int, soundIndex)));
        QVERIFY(soundNav && soundNav->property("current").toBool());
        QVERIFY(!savesNav->property("current").toBool());
        root->setProperty("currentPage", "Сохранения");
        QCoreApplication::processEvents();
        auto* slotsRepeater = root->findChild<QObject*>("saveSlotsRepeater");
        QVERIFY(slotsRepeater);
        QQuickItem* firstSlot = nullptr;
        QVERIFY(QMetaObject::invokeMethod(slotsRepeater, "itemAt",
            Q_RETURN_ARG(QQuickItem*, firstSlot), Q_ARG(int, 0)));
        QVERIFY(firstSlot);
        auto* slotDetails = firstSlot->findChild<QObject*>("slotDetails-1");
        QVERIFY(slotDetails);
        QCOMPARE(slotDetails->property("text").toString(),
                 QString("Глава 2 · Стих XIV · Персонаж ур. 7 · Дракон ур. 12 · Оружие: 3"));
        QVERIFY(root->findChild<QObject*>("importPs2Button"));
        QVERIFY(root->findChild<QObject*>("exportPs2Button"));
        QVERIFY(QMetaObject::invokeMethod(root, "activateControl", Q_ARG(QVariant, 1)));
        QCOMPARE(controller.activeSaveSlot(), 2);
        QVERIFY(QMetaObject::invokeMethod(root, "activateControl", Q_ARG(QVariant, 0)));
        QCOMPARE(controller.activeSaveSlot(), 1);

        const QString exportDir = f.root + "/exports";
        QVERIFY(QDir().mkpath(exportDir));
        controller.openBrowser("exportPs2Folder", exportDir);
        const auto request = picker.takeLast();
        QCOMPARE(request[2].toString(), QString("Экспорт .ps2 в папку"));
        QVERIFY(request[4].toBool());
        controller.applyPickedPath("exportPs2Folder", QUrl::fromLocalFile(exportDir));
        QVERIFY(!controller.browserOpen());
        const auto files = QDir(exportDir).entryList({"*.ps2"}, QDir::Files);
        QCOMPARE(files.size(), 1);
        const auto parsed = launcher::Ps2MemoryCard::readImage(exportDir + "/" + files.first());
        QVERIFY(parsed.ok);
        QCOMPARE(parsed.gameSave, launcher_test::testGameSaveBlob());
        QCOMPARE(parsed.systemSave, launcher_test::testSystemSaveBlob());
        QVERIFY(controller.exportActiveSlotToPs2(exportDir));
        QCOMPARE(QDir(exportDir).entryList({"*.ps2"}, QDir::Files).size(), 2);
        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
        engine.rootObjects().clear();
    }
    void invalidPs2ImportDoesNotChangeSaveFiles() {
        QTemporaryDir temp; QVERIFY(temp.isValid());
        const QString root = temp.path();
        const QByteArray before = launcher_test::testGameSaveBlob();
        QVERIFY(launcher_test::writeTestSlotFile(root + "/saves/slot01.dat", before));
        QVERIFY(writeFile(root + "/saves/system.dat", launcher_test::testSystemSaveBlob()));
        const QString invalid = root + "/invalid.ps2";
        QVERIFY(writeFile(invalid, "not a card"));
        launcher::LauncherController controller(root, {});
        QVERIFY(controller.importPs2Save(invalid));
        QVERIFY(controller.importChoiceOpen());
        QVERIFY(!controller.acceptImportChoice(false));
        QVERIFY(!controller.importChoiceOpen());
        QVERIFY(!controller.savesError().isEmpty());
        QFile slot(root + "/saves/slot01.dat"); QVERIFY(slot.open(QIODevice::ReadOnly));
        QCOMPARE(slot.readAll(), before);
        QVERIFY(!controller.setActiveSaveSlot(0));
        QCOMPARE(controller.activeSaveSlot(), 1);
    }
    void failedSystemSaveImportReportsErrorAndRollsBackSlot() {
        QTemporaryDir temp; QVERIFY(temp.isValid());
        const QString root = temp.path();
        const QString card = root + "/valid.ps2";
        QVERIFY(launcher_test::writeTestPs2Card(
            card, launcher_test::testGameSaveBlob(), launcher_test::testSystemSaveBlob()));
        QVERIFY(QDir().mkpath(root + "/saves/system.dat"));
        launcher::LauncherController controller(root, {});
        QVERIFY(!controller.importPs2Save(card));
        QVERIFY(controller.savesError().contains("system.dat"));
        QVERIFY(!QFileInfo::exists(root + "/saves/slot01.dat"));

        QVERIFY(QDir(root + "/saves/system.dat").removeRecursively());
        QVERIFY(controller.importPs2Save(card));
        QVERIFY(QFileInfo::exists(root + "/saves/slot01.dat"));
        QVERIFY(QFileInfo(root + "/saves/system.dat").isFile());
    }
    void firstLaunchAndMissingConfiguredSlotAreFriendly() {
        Fixture f; QVERIFY(f.create()); QVERIFY(f.install(f.iso, {}, {}));
        const QString root = f.root;
        launcher::LauncherController controller(root, f.expected);
        QCOMPARE(controller.saveSlots().size(), 1);
        const auto row = controller.saveSlots().first().toMap();
        QCOMPARE(row["fileName"].toString(), QString("slot01.dat"));
        QVERIFY(!row["exists"].toBool());
        QCOMPARE(row["stateText"].toString(), QString("нет сохранения"));
        QCOMPARE(controller.activeSaveSlotInfo(), QString("нет сохранения"));
        QVERIFY(controller.activeSaveSlotProgress().isEmpty());
        QVERIFY(controller.activeSaveSlotDetails().isEmpty());
        QCOMPARE(controller.saveDataMessage(), QString("сохранений пока нет"));
        QQmlApplicationEngine engine; qmlProblems.clear(); auto* rootObject = loadUi(engine, controller);
        QVERIFY2(rootObject, qPrintable(qmlProblems.join("\n")));
        QCOMPARE(rootObject->findChild<QObject*>("homePlayTimeValue")->property("text").toString(),
                 QString("— · сохранений пока нет"));
        QCOMPARE(rootObject->findChild<QObject*>("homeSaveSlotSummary")->property("text").toString(),
                 QString("slot01.dat · нет сохранения"));
        QVERIFY(rootObject->findChild<QObject*>("homeSaveCard"));
        rootObject->setProperty("currentPage", "Сохранения");
        QCoreApplication::processEvents();
        QCOMPARE(rootObject->findChild<QObject*>("noSavesHint")->property("visible").toBool(), true);
        QVERIFY(controller.setActiveSaveSlot(100));
        QCOMPARE(controller.saveSlots().size(), 1);
        QCOMPARE(controller.saveSlots().first().toMap()["fileName"].toString(), QString("slot100.dat"));
        QVERIFY(!controller.saveSlots().first().toMap()["exists"].toBool());
        QCOMPARE(controller.activeSaveSlotName(), QString("slot100.dat"));
        QVERIFY(!controller.activeSaveSlotValid());
        const QString card = root + "/first.ps2";
        QVERIFY(launcher_test::writeTestPs2Card(card, launcher_test::testGameSaveBlob()));
        controller.openBrowser("importPs2", root);
        controller.applyPickedPath("importPs2", QUrl::fromLocalFile(card));
        QVERIFY(!controller.importChoiceOpen());
        QVERIFY(QFileInfo::exists(root + "/saves/slot100.dat"));
        engine.rootObjects().clear();
    }
    void importNewSlotIsDisabledAtIntLimit() {
        QTemporaryDir temp; QVERIFY(temp.isValid());
        const QString root = temp.path();
        const int maxSlot = std::numeric_limits<int>::max();
        QVERIFY(launcher_test::writeTestSlotFile(root + "/saves/slot01.dat", launcher_test::testGameSaveBlob()));
        const QByteArray maxSlotBytes = launcher_test::testGameSaveBlobLonger();
        QVERIFY(launcher_test::writeTestSlotFile(
            root + "/saves/" + launcher::SaveManager::slotFileName(maxSlot), maxSlotBytes));
        const QString card = root + "/input.ps2";
        QVERIFY(launcher_test::writeTestPs2Card(card, launcher_test::testGameSaveBlob()));
        launcher::LauncherController controller(root, {});
        QVERIFY(controller.importPs2Save(card));
        QVERIFY(controller.importChoiceOpen());
        QVERIFY(!controller.importChoiceCanCreateNew());
        QCOMPARE(controller.importChoiceNewSlot(), 0);
        QQmlApplicationEngine engine; qmlProblems.clear(); auto* rootObject = loadUi(engine, controller);
        QVERIFY2(rootObject, qPrintable(qmlProblems.join("\n")));
        auto* newButton = rootObject->findChild<QObject*>("importNewSlotButton");
        QVERIFY(newButton);
        QVERIFY(!newButton->property("enabled").toBool());
        rootObject->setProperty("importChoiceIndex", 0);
        action(controller, 3);
        QCOMPARE(rootObject->property("importChoiceIndex").toInt(), 0);
        QVERIFY(!controller.acceptImportChoice(true));
        QVERIFY(controller.importChoiceOpen());
        action(controller, 4);
        QVERIFY(!controller.importChoiceOpen());
        QFile protectedSlot(root + "/saves/" + launcher::SaveManager::slotFileName(maxSlot));
        QVERIFY(protectedSlot.open(QIODevice::ReadOnly));
        QCOMPARE(protectedSlot.readAll(), maxSlotBytes);
        engine.rootObjects().clear();
        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
    }
    void homeShowsParsedSavePlayTime() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(launcher_test::writeTestSlotFile(f.root + "/saves/slot01.dat",
                                                 launcher_test::testGameSaveBlob()));
        QVERIFY(launcher_test::writeTestSlotFile(f.root + "/saves/slot02.dat",
                                                 launcher_test::testGameSaveBlobLonger()));
        QByteArray corrupt = launcher_test::testGameSaveBlob();
        corrupt[0x30] = static_cast<char>(corrupt[0x30] ^ 1);
        QVERIFY(launcher_test::writeTestSlotFile(f.root + "/saves/slot03.dat", corrupt));
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QCOMPARE(controller.savePlayTime(), QString("2:02:05"));
        QCOMPARE(controller.savePlayTimeSeconds(), 7325u);
        QVERIFY(controller.saveDataMessage().isEmpty());
        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        auto* value = root->findChild<QObject*>("homePlayTimeValue");
        QVERIFY(value);
        QCOMPARE(value->property("text").toString(), QString("2:02:05"));
        QCOMPARE(root->findChild<QObject*>("homeSaveProgress")->property("text").toString(),
                 QString("Глава 2 · Стих XIV"));
        QCOMPARE(root->findChild<QObject*>("homeSaveDetails")->property("text").toString(),
                 QString("Персонаж ур. 7 · Дракон ур. 12 · Оружие: 3"));
        engine.rootObjects().clear();
        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
    }
    void homeReportsCorruptAndMissingSaves() {
        for (bool corrupt : {true, false}) {
            Fixture f;
            QVERIFY(f.create());
            QByteArray blob = corrupt ? launcher_test::testGameSaveBlob() : QByteArray();
            if (corrupt) blob[0x30] = static_cast<char>(blob[0x30] ^ 1);
            if (corrupt)
                QVERIFY(launcher_test::writeTestSlotFile(f.root + "/saves/slot01.dat", blob));
            QVERIFY(f.install(f.iso, {}, {}));
            launcher::LauncherController controller(f.root, f.expected);
            QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
            QVERIFY(controller.savePlayTime().isEmpty());
            QCOMPARE(controller.savePlayTimeSeconds(), 0u);
            const QString message = corrupt ? QStringLiteral("сохранение повреждено")
                                            : QStringLiteral("сохранений пока нет");
            QCOMPARE(controller.saveDataMessage(), message);
            QQmlApplicationEngine engine;
            qmlProblems.clear();
            auto* root = loadUi(engine, controller);
            QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
            auto* value = root->findChild<QObject*>("homePlayTimeValue");
            QVERIFY(value);
            QVERIFY(value->property("text").toString().contains(message));
            engine.rootObjects().clear();
            QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
        }
    }
    void nativeSaveSlotLeaseRejectsLaunch() {
#if defined(Q_OS_WIN)
        QSKIP("POSIX flock lease test");
#else
        Fixture f; QVERIFY(f.create()); QVERIFY(f.install(f.iso, {}, {}));
        const QString slot = f.root + "/saves/slot01.dat";
        QVERIFY(launcher_test::writeTestSlotFile(slot, launcher_test::testGameSaveBlob()));
        const QByteArray lockPath = QFile::encodeName(slot + ".drakengard.lock");
        const int fd = ::open(lockPath.constData(), O_CREAT | O_RDWR, 0600);
        QVERIFY(fd >= 0); QVERIFY(::flock(fd, LOCK_EX | LOCK_NB) == 0);
        launcher::LauncherController controller(f.root, f.expected);
        controller.launchGame();
        QVERIFY(controller.launchError().contains("Слот сохранения используется"));
        QVERIFY(::flock(fd, LOCK_UN) == 0); ::close(fd);
#endif
    }
    void audioPersistenceFailureLeavesVolumeUntouched() {
#if defined(Q_OS_WIN)
        QSKIP("POSIX permission semantics");
#else
        if (geteuid() == 0) QSKIP("root bypasses directory write permissions");
#endif
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        QByteArray audioConfig = f.original;
        audioConfig.replace("volume=5", "volume=42");
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), audioConfig));
        launcher::LauncherController controller(f.root, f.expected);
        const auto originalPermissions = QFileInfo(f.root + "/config").permissions();
        QVERIFY(QFile::setPermissions(f.root + "/config", QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        controller.setVolume(70);
        QVERIFY(!controller.audioError().isEmpty());
        QCOMPARE(controller.volume(), 42);
        controller.setMuted(true);
        QVERIFY(!controller.audioError().isEmpty());
        QCOMPARE(controller.volume(), 42);
        QVERIFY(QFile::setPermissions(f.root + "/config", originalPermissions));
    }
    void isoOnlyVerificationHasTwoRows() {
        Fixture f; QVERIFY(f.create()); QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root,f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(),5000);
        QCOMPARE(controller.files().size(),2);
        QCOMPARE(row(controller,0)["name"].toString(),"Образ игры (ISO)");
        QCOMPARE(row(controller,1)["name"].toString(),"boot.elf");
        QVERIFY(controller.verificationMessage().isEmpty());
    }
    void invalidIsoShowsOnlyIsoDiagnostic() {
        Fixture f; QVERIFY(f.create()); QVERIFY(f.install(f.badIso, {}, {}));
        launcher::LauncherController controller(f.root,f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(),5000);
        QVERIFY(!controller.ready());
        QCOMPARE(controller.files().size(),2);
        QCOMPARE(row(controller,0)["state"].toString(),"mismatch");
        QVERIFY(controller.verificationMessage().contains("ISO"));
        QVERIFY(!controller.verificationMessage().contains("boot.elf"));
    }
    void verifiedFilesHaveNoExtraDiagnostics() {
        Fixture f; QVERIFY(f.create()); QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root,f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(),5000);
        QVERIFY(controller.verificationMessage().isEmpty());
    }
    void kitBuildRunsAutomaticallyLogsAndCanRetry() {
        ScopedEnvironment debugTab("DRAKENGARD_DEBUG_TAB", "1");
        ScopedEnvironment fakeFailure("FAKE_KIT_FAIL", "1");
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        QVERIFY(QDir().mkpath(f.root + "/source/scripts"));
        QVERIFY(QDir().mkpath(f.root + "/toolchain/python"));
        QVERIFY(writeFile(f.root + "/manifest.json", "{}"));
        QVERIFY(writeFile(f.root + "/source/scripts/local_setup.py", "# stub"));
        QString helper = QDir(QCoreApplication::applicationDirPath()).filePath("fake_kit_python"
#ifdef Q_OS_WIN
            ".exe"
#endif
        );
        QVERIFY2(QFileInfo::exists(helper), qPrintable(helper));
        const QString python = f.root + "/toolchain/python/python.exe";
        QVERIFY(QFile::copy(helper, python));
#ifndef Q_OS_WIN
        QVERIFY(QFile::setPermissions(python, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
#endif
        launcher::LauncherController controller(f.root, f.expected);
        QSignalSpy installed(&controller, &launcher::LauncherController::installedLauncherReady);
        QVERIFY(controller.buildRequired());
        QTRY_VERIFY_WITH_TIMEOUT(controller.buildActive(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(controller.buildProgress() > 0, 5000);
        QQmlApplicationEngine engine;
        qmlProblems.clear();
        QObject* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        auto* window = qobject_cast<QQuickWindow*>(root);
        QVERIFY(window);
        QVERIFY(!window->close());
        QVERIFY(window->isVisible());
        QVERIFY(root->findChild<QObject*>("mainInteractive")->property("enabled").toBool());
        QVERIFY(root->findChild<QObject*>("buildStatusText")->property("visible").toBool());
        QVERIFY(root->findChild<QObject*>("buildProgressBar")->property("visible").toBool());
        root->setProperty("focusZone", 0);
        root->setProperty("navIndex", root->property("pages").toStringList().indexOf("Debug") - 1);
        QVERIFY(QMetaObject::invokeMethod(root, "handleGamepadAction", Q_ARG(QVariant, 1)));
        QVERIFY(QMetaObject::invokeMethod(root, "handleGamepadAction", Q_ARG(QVariant, 4)));
        QCOMPARE(root->property("currentPage").toString(), QString("Debug"));
        QVERIFY(root->findChild<QObject*>("debugLogView")->property("enabled").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(controller.buildFailed(), 5000);
        root->setProperty("focusZone", 0);
        root->setProperty("navIndex", 0);
        QVERIFY(QMetaObject::invokeMethod(root, "handleGamepadAction", Q_ARG(QVariant, 4)));
        QVERIFY(root->findChild<QObject*>("retryBuildButton")->property("visible").toBool());
        QVERIFY(controller.debugLog().contains("=== Лог сборки ==="));
        QVERIFY(controller.debugLog().contains("FAKE_KIT_BUILD_MARKER"));
        qunsetenv("FAKE_KIT_FAIL");
        controller.startKitBuild();
        QVERIFY(controller.buildActive());
        QTRY_COMPARE_WITH_TIMEOUT(installed.count(), 1, 5000);
        QVERIFY(!controller.buildFailed());
        QVERIFY(QFileInfo::exists(f.root + "/out/Drakengard/DrakengardLauncher.exe"));
        QCOMPARE(installed.first()[0].toString(), f.root + "/out/Drakengard/DrakengardLauncher.exe");
        controller.reportInstalledLauncherHandoffFailed(installed.first()[0].toString());
        QVERIFY(controller.buildFailed());
        QVERIFY(controller.buildStatus().contains("Не удалось открыть"));
        root->setProperty("focusZone", 0);
        root->setProperty("navIndex", 0);
        QVERIFY(QMetaObject::invokeMethod(root, "handleGamepadAction", Q_ARG(QVariant, 4)));
        QVERIFY(root->findChild<QObject*>("retryBuildButton")->property("visible").toBool());
        root->setProperty("focusZone", 1);
        root->setProperty("contentIndex", 0);
        QVERIFY(QMetaObject::invokeMethod(root, "handleGamepadAction", Q_ARG(QVariant, 4)));
        QVERIFY(controller.buildActive());
        QTRY_COMPARE_WITH_TIMEOUT(installed.count(), 2, 5000);
        QVERIFY(!controller.buildFailed());
        engine.rootObjects().clear();
        QVERIFY(qmlProblems.isEmpty());
    }
    void readyIsoOnlyProfileEnablesPlay() {
        Fixture f; QVERIFY(f.create()); QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root,f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(),5000);
        QQmlApplicationEngine engine; qmlProblems.clear(); auto* root=loadUi(engine,controller);
        QVERIFY2(root,qPrintable(qmlProblems.join("\n")));
        auto* play=root->findChild<QObject*>("playButton");
        QVERIFY(play && play->property("enabled").toBool());
        QCOMPARE(controller.files().size(),2);
        engine.rootObjects().clear(); QVERIFY(qmlProblems.isEmpty());
    }
    void unchangedIsoConfigStartsClean() {
        Fixture f; QVERIFY(f.create()); QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root,f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(),5000);
        QVERIFY(!controller.dirty());
        QVERIFY(controller.verificationMessage().isEmpty());
    }
    void freshLaunchVerificationRejectsChangedIsoAndMissingExecutable() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QSignalSpy failed(&controller, &launcher::LauncherController::gameFailed);
        QSignalSpy started(&controller, &launcher::LauncherController::gameStarted);
        QVERIFY(writeFile(f.iso, "ISO changed after verification"));
        controller.launchGame();
        QVERIFY(controller.gameActive());
        controller.launchGame();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(), 5000);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(started.count(), 0);
        QVERIFY(!controller.ready());
        QCOMPARE(row(controller,0)["state"].toString(), "mismatch");
        QVERIFY(controller.launchError().contains("Проверка перед запуском"));

        Fixture missing;
        QVERIFY(missing.create());
        QVERIFY(missing.install(missing.iso, {}, {}));
        launcher::LauncherController noExecutable(missing.root, missing.expected);
        QTRY_VERIFY_WITH_TIMEOUT(noExecutable.ready(), 5000);
        QSignalSpy planFailed(&noExecutable, &launcher::LauncherController::gameFailed);
        noExecutable.launchGame();
        QVERIFY(noExecutable.gameActive());
        QTRY_VERIFY_WITH_TIMEOUT(!noExecutable.gameActive(), 5000);
        QCOMPARE(planFailed.count(), 1);
        QVERIFY(noExecutable.launchError().contains("missing"));
        QVERIFY(!noExecutable.gameRunning());
    }
    void failedFreshLaunchClearsIsoCacheBeforeOrdinaryVerification() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QVERIFY(!controller.cachedIsoPath.isEmpty());

        const QDateTime originalMtime = QFileInfo(f.iso).lastModified();
        QFile changedIso(f.iso);
        QVERIFY(changedIso.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QByteArray changed(32 * 1024 * 1024, 'z');
        QCOMPARE(changedIso.write(changed), qint64(changed.size()));
        QVERIFY(changedIso.setFileTime(originalMtime, QFileDevice::FileModificationTime));
        changedIso.close();
        QCOMPARE(QFileInfo(f.iso).size(), qint64(changed.size()));

        QSignalSpy failed(&controller, &launcher::LauncherController::gameFailed);
        controller.launchGame();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(), 5000);
        QCOMPARE(failed.count(), 1);
        QVERIFY(controller.cachedIsoPath.isEmpty());
        QCOMPARE(controller.cachedIsoSize, qint64(-1));

        controller.verifyNow();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QVERIFY(!controller.ready());
        QCOMPARE(row(controller, 0)["state"].toString(), "mismatch");
    }
    void launchRejectsIniChangedDuringFreshVerification() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
#if defined(Q_OS_WIN)
        QVERIFY(writeFile(f.root+"/Drakengard.exe", "stub"));
#else
        const QString stub = f.root+"/Drakengard";
        QVERIFY(writeFile(stub, "#!/bin/sh\nexit 0\n"));
        QVERIFY(QFile::setPermissions(stub, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
#endif
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QSignalSpy failed(&controller, &launcher::LauncherController::gameFailed);
        QSignalSpy started(&controller, &launcher::LauncherController::gameStarted);
        controller.launchGame();
        QByteArray changed = f.original;
        changed.replace("volume=5", "volume=6");
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), changed));
        QVERIFY(controller.gameActive());
        QVERIFY(controller.busy());
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(), 5000);
        QCOMPARE(started.count(), 0);
        QCOMPARE(failed.count(), 1);
        QVERIFY2(controller.launchError().contains("Drakengard.ini"), qPrintable(controller.launchError()));
        QVERIFY(controller.launchError().contains("изменён"));
    }
    void launchPassesNativeSaveSlotEnvironment() {
#if defined(Q_OS_WIN)
        QSKIP("Native environment capture test is POSIX-only");
#else
        Fixture f; QVERIFY(f.create()); QVERIFY(f.install(f.iso, {}, {}));
        const QString stub = f.root + "/Drakengard";
        QVERIFY(writeFile(stub, "#!/bin/sh\nprintf '%s|%s' \"$DRAKENGARD_NATIVE_SAVE_DIR\" \"$DRAKENGARD_SAVE_SLOT\" > \"$SAVE_CAPTURE\"\n"));
        QVERIFY(QFile::setPermissions(stub, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QString capture = f.root + "/save-env.txt";
        ScopedEnvironment captureEnv("SAVE_CAPTURE", QFile::encodeName(capture).constData());
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QVERIFY(controller.setActiveSaveSlot(3));
        controller.launchGame();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(), 5000);
        QFile output(capture); QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), QFile::encodeName(f.root + "/saves") + "|3");
#endif
    }

#if !defined(Q_OS_WIN)
    void runnerConfigChangesRefreshLauncherState() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        auto bindings = drakengard::ActionBindings::defaults("default_gamepad", "gamepad2");
        QVERIFY(bindings.setBinding("Menu", "menu_confirm", drakengard::PadToken::CROSS));
        const QString bindingsPath = f.root + "/config/Bindings.default_gamepad.ini";
        const auto serialized = bindings.serialize();
        QVERIFY(serialized.find("menu_confirm=CROSS") != std::string::npos);
        QVERIFY(writeFile(bindingsPath, QByteArray(serialized.data(), static_cast<qsizetype>(serialized.size()))));
        const QString stub = f.root + "/Drakengard";
        const QString config = launcher::GameConfig::configPath(f.root);
        const QByteArray script = QString("#!/bin/sh\n"
            "sed -i 's/active=default_keyboard/active=default_gamepad/; s/device=gamepad0/device=gamepad2/' '%1'\n"
            "printf '\\n[Mouse]\\nsensitivity=0.37\\ninvert_x=1\\ninvert_y=0\\ncenter_rate=0.42\\n' >> '%1'\n"
            "sed -i 's/=CROSS/=CIRCLE/g' '%2'\n")
            .arg(config, bindingsPath).toUtf8();
        QVERIFY(writeFile(stub, script));
        QVERIFY(QFile::setPermissions(stub, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QVERIFY(!controller.pad.isEnabled());
        controller.launchGame();
        QVERIFY(!controller.pad.isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(), 5000);
        QCOMPARE(controller.activeControlProfile(), QString("default_gamepad"));
        QCOMPARE(controller.controlDevice(), QString("gamepad2"));
        QCOMPARE(controller.gamepadSourceLabel(), QString("Геймпад 3"));
        QVERIFY(controller.pad.isEnabled());
        QVERIFY(qAbs(controller.mouseSensitivity() - 0.37) < 0.001);
        QVERIFY(controller.mouseInvertX());
        QVERIFY(qAbs(controller.mouseCenterRate() - 0.42) < 0.001);
        QVERIFY2(controller.actionBindingsError().isEmpty(), qPrintable(controller.actionBindingsError()));
        QCOMPARE(actionRow(controller, "menu_confirm").value("token").toString(), QString("CIRCLE"));
        controller.adjustAxisSensitivity(0, true);
        QVERIFY(controller.saveControls());
        QVERIFY(readBytes(config).contains("sensitivity=0.37"));
        QVERIFY(readBytes(config).contains("invert_x=1"));
        QVERIFY(readBytes(bindingsPath).contains("menu_confirm=CIRCLE"));
    }

    void gamepadIsSuppressedUntilStubProcessFinishes() {
        ScopedEnvironment debugTab("DRAKENGARD_DEBUG_TAB", "1");
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, {}, {}));
        const QString settingsPath = launcher::GameConfig::configPath(f.root);
        const QString stub = f.root+"/Drakengard";
        QVERIFY(writeFile(stub, "#!/bin/sh\nsleep 0.4\nexit 7\n"));
        QVERIFY(QFile::setPermissions(stub, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QQmlApplicationEngine engine;
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        auto* window = qobject_cast<QQuickWindow*>(root);
        QVERIFY(window);
        QSignalSpy finished(&controller, &launcher::LauncherController::gameFinished);
        QSignalSpy failed(&controller, &launcher::LauncherController::gameFailed);
        const QString volumePath = f.root + "/volume.txt";
        QFile settingsBeforeFile(settingsPath);
        QVERIFY(settingsBeforeFile.open(QIODevice::ReadOnly));
        const QByteArray settingsBefore = settingsBeforeFile.readAll();
        const bool volumeExistedBefore = QFileInfo::exists(volumePath);
        QByteArray volumeBefore;
        if (volumeExistedBefore) {
            QFile volumeBeforeFile(volumePath);
            QVERIFY(volumeBeforeFile.open(QIODevice::ReadOnly));
            volumeBefore = volumeBeforeFile.readAll();
        }
        action(controller, 6);
        QVERIFY(root->property("bigPicture").toBool());
        QSignalSpy actions(&controller, &launcher::LauncherController::gamepadAction);
        controller.launchGame();
        QVERIFY(controller.gameActive());
        const QString originalIso = controller.isoPath();
        QVERIFY(!controller.saveConfig());
        controller.setIsoPath(f.badIso);
        controller.verifyNow();
        QCOMPARE(controller.isoPath(), originalIso);
        QVERIFY(root->findChild<QObject*>("mainInteractive")->property("enabled").toBool());
        QVERIFY(root->findChild<QObject*>("bottomBar")->property("enabled").toBool());
        root->setProperty("focusZone", 0);
        root->setProperty("navIndex", 0);
        QVERIFY(QMetaObject::invokeMethod(root, "handleGamepadAction", Q_ARG(QVariant, 1)));
        QCOMPARE(root->property("navIndex").toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(root, "handleGamepadAction", Q_ARG(QVariant, 4)));
        QCOMPARE(root->property("currentPage").toString(), QString("Файлы игры"));
        QVERIFY(!root->findChild<QObject*>("verifyButton")->property("enabled").toBool());
        root->setProperty("focusZone", 0);
        root->setProperty("navIndex", root->property("pages").toStringList().indexOf("Debug") - 1);
        QVERIFY(QMetaObject::invokeMethod(root, "handleGamepadAction", Q_ARG(QVariant, 1)));
        QVERIFY(QMetaObject::invokeMethod(root, "handleGamepadAction", Q_ARG(QVariant, 4)));
        QCOMPARE(root->property("currentPage").toString(), QString("Debug"));
        QVERIFY(root->findChild<QObject*>("debugPage")->property("enabled").toBool());
        QVERIFY(root->findChild<QObject*>("debugLogView")->property("enabled").toBool());
        controller.setVolume(35);
        QCOMPARE(controller.volume(), 5);
        QVERIFY(!controller.audioError().isEmpty());
        controller.setMuted(true);
        QVERIFY(!controller.audioError().isEmpty());
        QCOMPARE(QFileInfo::exists(volumePath), volumeExistedBefore);
        QFile settingsAfterFile(settingsPath);
        QVERIFY(settingsAfterFile.open(QIODevice::ReadOnly));
        QCOMPARE(settingsAfterFile.readAll(), settingsBefore);
        if (volumeExistedBefore) {
            QFile volumeAfterFile(volumePath);
            QVERIFY(volumeAfterFile.open(QIODevice::ReadOnly));
            QCOMPARE(volumeAfterFile.readAll(), volumeBefore);
        }
        QVERIFY(!window->close());
        QVERIFY(window->isVisible());
        action(controller,1);
        QCOMPARE(actions.count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QCOMPARE(finished[0][0].toInt(), 7);
        QCOMPARE(finished[0][1].toBool(), false);
        QVERIFY(!controller.gameActive());
        QVERIFY(root->property("bigPicture").toBool());
        QCOMPARE(failed.count(), 0);
        action(controller,1);
        QCOMPARE(actions.count(), 1);
        QTest::keyClick(window, Qt::Key_F11);
        QVERIFY(!root->property("bigPicture").toBool());
        engine.rootObjects().clear();
        QVERIFY(qmlProblems.isEmpty());
    }
#endif
};

QTEST_MAIN(UiSmokeTest)
#include "ui_smoke_test.moc"
