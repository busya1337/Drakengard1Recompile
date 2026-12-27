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
            "\n[Input]\nversion=1\nactive=default\n\n[Input.profile.default]\ndevice=0\n"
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
            if (malformed) QVERIFY(writeFile(launcher::GameConfig::configPath(dir.path()), "[Config]\nversion=bad\n"));
            launcher::LauncherController controller(dir.path(), {});
            QCOMPARE(controller.configValid(), !malformed);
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
        QCOMPARE(controller.controlProfiles(), QStringList{"default"});
        QCOMPARE(controller.activeControlProfile(), QString("default"));
        QCOMPARE(controller.controlBindings().size(), 24);
        QCOMPARE(controller.controlAxes().size(), 4);
        controller.deleteControlProfile("default");
        QCOMPARE(controller.activeControlProfile(), QString("default"));
        QVERIFY(!controller.controlsError().isEmpty());
        controller.createControlProfile();
        QCOMPARE(controller.activeControlProfile(), QString("profile1"));
        controller.createControlProfile();
        QCOMPARE(controller.activeControlProfile(), QString("profile2"));
        controller.deleteControlProfile("profile2");
        QCOMPARE(controller.activeControlProfile(), QString("default"));
        controller.selectControlProfile("profile1");
        controller.setControlDevice(2);
        QCOMPARE(controller.controlDevice(), 2);
        controller.adjustAxisDeadzone(0, true);
        controller.adjustAxisSensitivity(1, true);
        controller.setAxisInvert(2, true);
        QCOMPARE(controller.controlAxes()[0].toMap()["deadzone"].toDouble(), 0.20);
        QCOMPARE(controller.controlAxes()[1].toMap()["sensitivity"].toDouble(), 1.1);
        QVERIFY(controller.controlAxes()[2].toMap()["invert"].toBool());
        controller.createControlProfile();
        controller.startCapture("button:0", "pad");
        controller.capturePadToken("SOUTH");
        controller.selectControlProfile("profile1");
        QVERIFY(controller.controlConflicts().join(" ").contains("profile2"));
        controller.deleteControlProfile("profile2");
        QVERIFY(controller.controlConflicts().isEmpty());
        controller.startCapture("button:0", "key");
        QVERIFY(controller.capturing());
        controller.captureKey(Qt::Key_unknown);
        QVERIFY(controller.capturing());
        QVERIFY(!controller.controlsError().isEmpty());
        controller.captureKey(Qt::Key_Shift);
        QVERIFY(controller.capturing());
        QCOMPARE(controller.controlsError(), QString("Клавиши-модификаторы пока не поддерживаются."));
        controller.captureKey(Qt::Key_P);
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["keyToken"].toString(), "P");
        for (const auto& [key, token] : {std::pair{Qt::Key_A, "A"}, {Qt::Key_Z, "Z"}, {Qt::Key_Escape, "Escape"}}) {
            controller.startCapture("button:1", "key");
            controller.captureKey(key);
            QCOMPARE(controller.controlBindings()[1].toMap()["keyToken"].toString(), QString(token));
        }
        controller.startCapture("button:0", "pad");
        QSignalSpy padActions(&controller, &launcher::LauncherController::gamepadAction);
        action(controller, 5);
        QVERIFY(controller.capturing());
        QCOMPARE(padActions.count(), 0);
        controller.capturePadToken("EAST");
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["padToken"].toString(), "EAST");
        QCOMPARE(padActions.count(), 0);
        const QString bindingBeforeCombo = controller.controlBindings()[0].toMap()["padToken"].toString();
        controller.startCapture("button:0", "pad");
        controller.handlePadRawButton("START", {"START"});
        controller.handlePadRawState({"START"});
        QVERIFY(controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["padToken"].toString(), bindingBeforeCombo);
        controller.handlePadRawButton("SELECT", {"START", "SELECT"});
        QVERIFY(controller.capturing());
        controller.handlePadRawState({"START", "SELECT"});
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["padToken"].toString(), bindingBeforeCombo);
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
        QCOMPARE(controller.controlBindings()[0].toMap()["padToken"].toString(), "START");

        controller.startCapture("button:0", "pad");
        controller.handlePadRawButton("SELECT", {"SELECT"});
        controller.handlePadRawState({"SELECT"});
        QVERIFY(controller.capturing());
        controller.handlePadRawState({});
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["padToken"].toString(), "SELECT");

        controller.startCapture("button:0", "pad");
        controller.handlePadRawButton("START", {"START"});
        controller.handlePadRawButton("SOUTH", {"START", "SOUTH"});
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["padToken"].toString(), "SOUTH");
        controller.handlePadRawState({});
        controller.startCapture("button:0", "pad");
        controller.capturePadToken("SOUTH");
        QVERIFY(!controller.capturing());
        QVERIFY(!controller.controlConflicts().isEmpty());
        QVERIFY(!controller.saveControls());
        controller.resetControlProfile();
        controller.setControlDevice(2);
        controller.startCapture("button:0", "key");
        controller.captureKey(Qt::Key_P);
        controller.adjustAxisDeadzone(0, true);
        controller.adjustAxisSensitivity(1, true);
        controller.setAxisInvert(2, true);
        QVERIFY(controller.controlConflicts().isEmpty());
        QVERIFY(controller.controlsDirty());
        QVERIFY(controller.saveControls());
        QVERIFY(!controller.controlsDirty());
        QVERIFY(saved.open(QIODevice::ReadOnly));
        const auto text = saved.readAll();
        QVERIFY(text.contains("[Input]\nversion=1\nactive=profile1"));
        QVERIFY(text.contains("device=2"));
        saved.close();
        launcher::LauncherController restarted(f.root, f.expected);
        QCOMPARE(restarted.activeControlProfile(), "profile1");
        QCOMPARE(restarted.controlDevice(), 2);
        QCOMPARE(restarted.controlBindings()[0].toMap()["keyToken"].toString(), "P");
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
        auto* windowSizeOptions = root->findChild<QObject*>("gameWindowSizeOptions");
        QVERIFY(windowSizeOptions);
        QCOMPARE(windowSizeOptions->property("count").toInt(), 4);
        auto* options = root->findChild<QObject*>("graphicsOptions");
        QVERIFY(options);
        QCOMPARE(options->property("count").toInt(), 5);
        const QStringList expectedDisabled{"Режим окна", "Монитор", "Вертикальная синхронизация", "Фильтрация текстур", "Счётчик FPS"};
        for (int i=0; i<5; ++i) {
            QQuickItem* option = nullptr;
            QVERIFY(QMetaObject::invokeMethod(options, "itemAt", Q_RETURN_ARG(QQuickItem*, option), Q_ARG(int, i)));
            QVERIFY(option);
            QVERIFY(!option->property("enabled").toBool());
            const QString text = option->property("text").toString();
            QVERIFY(text.contains("Пока не поддерживается движком"));
            QVERIFY2(text.contains(expectedDisabled[i]), qPrintable(text));
            QVERIFY(!text.contains("Пропорции"));
            QVERIFY(!text.contains("Внутренний масштаб"));
        }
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
        controller.startCapture("button:0", "pad");
        QVERIFY(root->findChild<QObject*>("capturePrompt")->property("text").toString().contains("START + SELECT"));
        action(controller, 5);
        QVERIFY(controller.capturing());
        controller.cancelCapture();
        controller.startCapture("button:0", "key");
        auto* mainColumn = root->findChild<QObject*>("mainColumn");
        QVERIFY(QMetaObject::invokeMethod(mainColumn, "forceActiveFocus"));
        QTest::keyClick(window, Qt::Key_R);
        QVERIFY(!controller.capturing());
        QCOMPARE(controller.controlBindings()[0].toMap()["keyToken"].toString(), "R");
        root->setProperty("contentIndex", 7);
        action(controller, 4);
        root->setProperty("navIndex", 2);
        root->setProperty("contentIndex", 55);
        QCoreApplication::processEvents();
        auto* bindingsList = root->findChild<QObject*>("controlBindingsList");
        QVERIFY(bindingsList);
        QVERIFY(bindingsList->property("contentY").toDouble() > 0);
        root->setProperty("contentIndex", 75);
        QCOMPARE(root->property("contentIndex").toInt(), 75);
        QCOMPARE(controller.controlAxes().size(), 4);
        root->setProperty("contentIndex", 8);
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
        root->setProperty("contentIndex", 8);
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
    void graphicsWindowSizeSelectionPersistsAndRejectsInvalid() {
        Fixture f;
        QVERIFY(f.create());
        const QByteArray customConfig = QString(
            "[Config]\nversion=1\n\n[Firmware]\nboot_elf=%1\niso=%2\n"
            "\n[Input]\nversion=1\nactive=default\n\n[Input.profile.default]\ndevice=0\n"
            "\n[Audio]\nvolume=5\nlast_volume=5\n"
            "\n[Graphics]\n; keep graphics comment\nlive_scale=2\ngame_width=1600\ngame_height=900\nunknown_graphics=preserve\n"
            "\n[Launcher]\nwindow_width=1111\nwindow_height=777\n"
            "\n[Saves]\nactive_card=saves/Slot1.ps2\n\n[Debug]\nEXTRA=preserve\n")
            .arg(QDir(f.root).relativeFilePath(f.elf), QDir(f.root).relativeFilePath(f.iso)).toUtf8();
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), customConfig));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QCOMPARE(controller.gameWidth(), 1600);
        QCOMPARE(controller.gameHeight(), 900);
        QVERIFY(controller.graphicsError().isEmpty());
        const auto initialOptions = controller.gameWindowSizeOptions();
        QCOMPARE(initialOptions.size(), 5);
        QCOMPARE(initialOptions[0].toMap()["label"].toString(), QString("Авто"));
        QCOMPARE(initialOptions[0].toMap()["width"].toInt(), 0);
        QCOMPARE(initialOptions[0].toMap()["height"].toInt(), 0);
        QVERIFY(!initialOptions[0].toMap()["current"].toBool());
        QCOMPARE(initialOptions[4].toMap()["label"].toString(), QString("Другое (1600×900)"));
        QCOMPARE(initialOptions[4].toMap()["width"].toInt(), 1600);
        QCOMPARE(initialOptions[4].toMap()["height"].toInt(), 900);
        QVERIFY(initialOptions[4].toMap()["current"].toBool());

        auto configText = [&]() {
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
        root->setProperty("wizardOpen", false);
        root->setProperty("currentPage", "Графика");
        root->setProperty("focusZone", 1);
        QCoreApplication::processEvents();
        auto* sizeOptions = root->findChild<QObject*>("gameWindowSizeOptions");
        QVERIFY(sizeOptions);
        QCOMPARE(sizeOptions->property("count").toInt(), 5);
        QQuickItem* customItem = nullptr;
        QVERIFY(QMetaObject::invokeMethod(sizeOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, customItem), Q_ARG(int, 4)));
        QVERIFY(customItem);
        QCOMPARE(customItem->property("text").toString(), QString("Другое (1600×900)"));
        QVERIFY(customItem->property("current").toBool());
        QVERIFY(customItem->property("enabled").toBool());
        root->setProperty("contentIndex", 4);
        QCoreApplication::processEvents();
        QVERIFY(customItem->property("selected").toBool());
        auto* disabledOptions = root->findChild<QObject*>("graphicsOptions");
        QVERIFY(disabledOptions);
        QCOMPARE(disabledOptions->property("count").toInt(), 5);
        const QStringList expectedDisabled{"Режим окна", "Монитор", "Вертикальная синхронизация", "Фильтрация текстур", "Счётчик FPS"};
        for (int i = 0; i < 5; ++i) {
            QQuickItem* option = nullptr;
            QVERIFY(QMetaObject::invokeMethod(disabledOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, option), Q_ARG(int, i)));
            QVERIFY(option);
            QVERIFY(!option->property("enabled").toBool());
            const QString text = option->property("text").toString();
            QVERIFY(text.contains("Пока не поддерживается движком"));
            QVERIFY2(text.contains(expectedDisabled[i]), qPrintable(text));
            QVERIFY(!text.contains("Пропорции"));
            QVERIFY(!text.contains("Внутренний масштаб"));
        }

        controller.setVolume(42);
        controller.saveUiGeometry(1190, 730);
        QByteArray saved = configText();
        QVERIFY(saved.contains("game_width=1600"));
        QVERIFY(saved.contains("game_height=900"));
        QVERIFY(saved.contains("live_scale=2"));
        QVERIFY(saved.contains("; keep graphics comment"));
        QVERIFY(saved.contains("unknown_graphics=preserve"));
        QVERIFY(saved.contains("window_width=1190"));
        QVERIFY(saved.contains("window_height=730"));
        QVERIFY(saved.contains("volume=42"));
        QVERIFY(saved.contains("EXTRA=preserve"));

        root->setProperty("contentIndex", 1);
        action(controller, 4);
        QCOMPARE(controller.gameWidth(), 1280);
        QCOMPARE(controller.gameHeight(), 720);
        saved = configText();
        QVERIFY(saved.contains("game_width=1280"));
        QVERIFY(saved.contains("game_height=720"));
        QVERIFY(saved.contains("live_scale=2"));
        QVERIFY(saved.contains("; keep graphics comment"));
        QVERIFY(saved.contains("unknown_graphics=preserve"));
        QVERIFY(saved.contains("EXTRA=preserve"));
        QVERIFY(saved.contains("window_width=1190"));
        QVERIFY(saved.contains("window_height=730"));
        QCoreApplication::processEvents();
        QCOMPARE(sizeOptions->property("count").toInt(), 4);
        QCOMPARE(controller.gameWindowSizeOptions().size(), 4);
        QQuickItem* option1 = nullptr;
        QVERIFY(QMetaObject::invokeMethod(sizeOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, option1), Q_ARG(int, 1)));
        QVERIFY(option1);
        QCOMPARE(option1->property("text").toString(), QString("1280×720"));
        QVERIFY(option1->property("current").toBool());

        root->setProperty("contentIndex", 1);
        action(controller, 3);
        QCOMPARE(controller.gameWidth(), 1920);
        QCOMPARE(controller.gameHeight(), 1080);
        QCOMPARE(root->property("contentIndex").toInt(), 2);
        action(controller, 2);
        QCOMPARE(controller.gameWidth(), 1280);
        QCOMPARE(controller.gameHeight(), 720);
        QCOMPARE(root->property("contentIndex").toInt(), 1);

        auto* mainColumn = root->findChild<QObject*>("mainColumn");
        QVERIFY(mainColumn);
        QVERIFY(QMetaObject::invokeMethod(mainColumn, "forceActiveFocus"));
        QTRY_VERIFY_WITH_TIMEOUT(mainColumn->property("activeFocus").toBool(), 2000);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(root->property("contentIndex").toInt(), 2);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(controller.gameWidth(), 1920);
        QCOMPARE(controller.gameHeight(), 1080);
        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(controller.gameWidth(), 2560);
        QCOMPARE(controller.gameHeight(), 1440);
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(controller.gameWidth(), 1920);
        QCOMPARE(controller.gameHeight(), 1080);

        root->setProperty("contentIndex", 0);
        action(controller, 4);
        QCOMPARE(controller.gameWidth(), 0);
        QCOMPARE(controller.gameHeight(), 0);
        saved = configText();
        QVERIFY(saved.contains("game_width=0"));
        QVERIFY(saved.contains("game_height=0"));
        QVERIFY(saved.contains("live_scale=2"));
        QVERIFY(saved.contains("; keep graphics comment"));
        QVERIFY(saved.contains("unknown_graphics=preserve"));
        QVERIFY(saved.contains("EXTRA=preserve"));

        const QByteArray bytesBeforeInvalid = configText();
        QSignalSpy graphicsChanged(&controller, &launcher::LauncherController::graphicsChanged);
        QVERIFY(!controller.setGameWindowSize(1280, 0));
        QCOMPARE(controller.graphicsError(), QString("Недопустимый размер игрового окна."));
        QCOMPARE(configText(), bytesBeforeInvalid);
        QVERIFY(!controller.setGameWindowSize(16385, 720));
        QCOMPARE(controller.graphicsError(), QString("Недопустимый размер игрового окна."));
        QCOMPARE(configText(), bytesBeforeInvalid);
        QVERIFY(graphicsChanged.count() >= 2);
        QCoreApplication::processEvents();
        auto* graphicsErrorText = root->findChild<QObject*>("graphicsErrorText");
        QVERIFY(graphicsErrorText);
        QCOMPARE(graphicsErrorText->property("text").toString(), QString("Недопустимый размер игрового окна."));
        QVERIFY(graphicsErrorText->property("visible").toBool());
        QVERIFY(controller.setGameWindowSize(0, 0));
        QVERIFY(controller.graphicsError().isEmpty());
        QCOMPARE(configText(), bytesBeforeInvalid);
        QCoreApplication::processEvents();
        QVERIFY(!graphicsErrorText->property("visible").toBool());

        controller.launching = true;
        QVERIFY(!controller.setGameWindowSize(1280, 720));
        QVERIFY(!controller.graphicsError().isEmpty());
        QCOMPARE(configText(), bytesBeforeInvalid);
        controller.launching = false;

        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
        engine.rootObjects().clear();
    }
    void graphicsAspectAndGpuScaleSelectionPersistsAndRejectsInvalid() {
        Fixture f;
        QVERIFY(f.create());
        const QByteArray customConfig = QString(
            "[Config]\nversion=1\n\n[Firmware]\nboot_elf=%1\niso=%2\n"
            "\n[Input]\nversion=1\nactive=default\n\n[Input.profile.default]\ndevice=0\n"
            "\n[Audio]\nvolume=5\nlast_volume=5\n"
            "\n[Graphics]\n; keep graphics comment\nlive_scale=2\n"
            "game_width=1600\ngame_height=900\naspect=4:3\ngpu_scale=2\nunknown_graphics=preserve\n"
            "\n[Launcher]\nwindow_width=1111\nwindow_height=777\n"
            "\n[Saves]\nactive_card=saves/Slot1.ps2\n\n[Debug]\nEXTRA=preserve\n")
            .arg(QDir(f.root).relativeFilePath(f.elf), QDir(f.root).relativeFilePath(f.iso)).toUtf8();
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), customConfig));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QCOMPARE(controller.graphicsAspect(), QString("4:3"));
        QCOMPARE(controller.graphicsGpuScale(), 2);
        const auto aspectOpts = controller.aspectOptions();
        QCOMPARE(aspectOpts.size(), 2);
        QCOMPARE(aspectOpts[0].toMap()["value"].toString(), QString("16:9"));
        QCOMPARE(aspectOpts[0].toMap()["label"].toString(), QString("16:9"));
        QVERIFY(!aspectOpts[0].toMap()["current"].toBool());
        QCOMPARE(aspectOpts[1].toMap()["value"].toString(), QString("4:3"));
        QCOMPARE(aspectOpts[1].toMap()["label"].toString(), QString("4:3"));
        QVERIFY(aspectOpts[1].toMap()["current"].toBool());
        const auto gpuOpts = controller.gpuScaleOptions();
        QCOMPARE(gpuOpts.size(), 2);
        QCOMPARE(gpuOpts[0].toMap()["value"].toInt(), 1);
        QCOMPARE(gpuOpts[0].toMap()["label"].toString(), QString("1×"));
        QVERIFY(!gpuOpts[0].toMap()["current"].toBool());
        QCOMPARE(gpuOpts[1].toMap()["value"].toInt(), 2);
        QCOMPARE(gpuOpts[1].toMap()["label"].toString(), QString("2×"));
        QVERIFY(gpuOpts[1].toMap()["current"].toBool());

        auto configText = [&]() {
            QFile file(launcher::GameConfig::configPath(f.root));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        auto preservedSettings = [&]() {
            const QByteArray text = configText();
            return text.contains("live_scale=2") && text.contains("; keep graphics comment") &&
                   text.contains("unknown_graphics=preserve") && text.contains("game_width=1600") &&
                   text.contains("game_height=900") && text.contains("window_width=1190") &&
                   text.contains("window_height=730") && text.contains("volume=42") &&
                   text.contains("EXTRA=preserve");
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
        root->setProperty("wizardOpen", false);
        root->setProperty("currentPage", "Графика");
        root->setProperty("focusZone", 1);
        QCoreApplication::processEvents();

        auto* graphicsScroll = root->findChild<QObject*>("graphicsScroll");
        QVERIFY(graphicsScroll);
        auto* aspectRepeater = root->findChild<QObject*>("aspectOptions");
        QVERIFY(aspectRepeater);
        QCOMPARE(aspectRepeater->property("count").toInt(), 2);
        for (int i = 0; i < 2; ++i) {
            QQuickItem* item = nullptr;
            QVERIFY(QMetaObject::invokeMethod(aspectRepeater, "itemAt", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, i)));
            QVERIFY(item);
            QCOMPARE(item->objectName(), QString("aspectOption-%1").arg(i));
            QCOMPARE(item->property("text").toString(), i == 0 ? QString("16:9") : QString("4:3"));
            QCOMPARE(item->property("current").toBool(), i == 1);
            QVERIFY(item->property("enabled").toBool());
        }
        auto* gpuRepeater = root->findChild<QObject*>("gpuScaleOptions");
        QVERIFY(gpuRepeater);
        QCOMPARE(gpuRepeater->property("count").toInt(), 2);
        for (int i = 0; i < 2; ++i) {
            QQuickItem* item = nullptr;
            QVERIFY(QMetaObject::invokeMethod(gpuRepeater, "itemAt", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, i)));
            QVERIFY(item);
            QCOMPARE(item->objectName(), QString("gpuScaleOption-%1").arg(i));
            QCOMPARE(item->property("text").toString(), i == 0 ? QString("1×") : QString("2×"));
            QCOMPARE(item->property("current").toBool(), i == 1);
            QVERIFY(item->property("enabled").toBool());
        }
        auto* disabledOptions = root->findChild<QObject*>("graphicsOptions");
        QVERIFY(disabledOptions);
        QCOMPARE(disabledOptions->property("count").toInt(), 5);
        const QStringList expectedDisabled{"Режим окна", "Монитор", "Вертикальная синхронизация", "Фильтрация текстур", "Счётчик FPS"};
        for (int i = 0; i < 5; ++i) {
            QQuickItem* option = nullptr;
            QVERIFY(QMetaObject::invokeMethod(disabledOptions, "itemAt", Q_RETURN_ARG(QQuickItem*, option), Q_ARG(int, i)));
            QVERIFY(option);
            QVERIFY(!option->property("enabled").toBool());
            const QString text = option->property("text").toString();
            QVERIFY(text.contains("Пока не поддерживается движком"));
            QVERIFY2(text.contains(expectedDisabled[i]), qPrintable(text));
            QVERIFY(!text.contains("Пропорции"));
            QVERIFY(!text.contains("Внутренний масштаб"));
        }
        auto* gpuHint = root->findChild<QObject*>("gpuScaleHint");
        QVERIFY(gpuHint);
        const QString hint = gpuHint->property("text").toString();
        QVERIFY(hint.contains("4-выборочный"));
        QVERIFY(hint.contains("прогрессивный"));
        QVERIFY(hint.contains("нативном размере"));

        controller.setVolume(42);
        controller.saveUiGeometry(1190, 730);
        QByteArray saved = configText();
        QVERIFY(saved.contains("aspect=4:3"));
        QVERIFY(saved.contains("gpu_scale=2"));
        QVERIFY(preservedSettings());

        const int sizeCount = controller.gameWindowSizeOptions().length();
        const int aspectBase = sizeCount;
        const int gpuBase = sizeCount + controller.aspectOptions().length();
        QCOMPARE(sizeCount, 5);

        root->setProperty("contentIndex", aspectBase);
        action(controller, 4);
        QCOMPARE(controller.graphicsAspect(), QString("16:9"));
        saved = configText();
        QVERIFY(saved.contains("aspect=16:9"));
        QVERIFY(saved.contains("gpu_scale=2"));
        QVERIFY(preservedSettings());
        QCoreApplication::processEvents();
        QQuickItem* aspect0 = nullptr;
        QVERIFY(QMetaObject::invokeMethod(aspectRepeater, "itemAt", Q_RETURN_ARG(QQuickItem*, aspect0), Q_ARG(int, 0)));
        QVERIFY(aspect0 && aspect0->property("current").toBool());

        root->setProperty("contentIndex", aspectBase + 1);
        action(controller, 4);
        QCOMPARE(controller.graphicsAspect(), QString("4:3"));
        QVERIFY(configText().contains("aspect=4:3"));
        QVERIFY(preservedSettings());

        root->setProperty("contentIndex", aspectBase);
        action(controller, 4);
        QCOMPARE(controller.graphicsAspect(), QString("16:9"));
        action(controller, 3);
        QCOMPARE(controller.graphicsAspect(), QString("4:3"));
        QCOMPARE(root->property("contentIndex").toInt(), aspectBase + 1);
        action(controller, 2);
        QCOMPARE(controller.graphicsAspect(), QString("16:9"));
        QCOMPARE(root->property("contentIndex").toInt(), aspectBase);

        root->setProperty("contentIndex", gpuBase);
        action(controller, 4);
        QCOMPARE(controller.graphicsGpuScale(), 1);
        saved = configText();
        QVERIFY(saved.contains("gpu_scale=1"));
        QVERIFY(saved.contains("aspect=16:9"));
        QVERIFY(preservedSettings());
        QCoreApplication::processEvents();
        QQuickItem* gpu0 = nullptr;
        QVERIFY(QMetaObject::invokeMethod(gpuRepeater, "itemAt", Q_RETURN_ARG(QQuickItem*, gpu0), Q_ARG(int, 0)));
        QVERIFY(gpu0 && gpu0->property("current").toBool());

        root->setProperty("contentIndex", gpuBase + 1);
        action(controller, 4);
        QCOMPARE(controller.graphicsGpuScale(), 2);
        saved = configText();
        QVERIFY(saved.contains("gpu_scale=2"));
        QVERIFY(preservedSettings());

        root->setProperty("contentIndex", gpuBase);
        action(controller, 3);
        QCOMPARE(controller.graphicsGpuScale(), 1);
        QCOMPARE(root->property("contentIndex").toInt(), gpuBase);
        action(controller, 2);
        QCOMPARE(controller.graphicsGpuScale(), 2);
        QCOMPARE(root->property("contentIndex").toInt(), gpuBase + 1);

        auto* mainColumn = root->findChild<QObject*>("mainColumn");
        QVERIFY(mainColumn);
        QVERIFY(QMetaObject::invokeMethod(mainColumn, "forceActiveFocus"));
        QTRY_VERIFY_WITH_TIMEOUT(mainColumn->property("activeFocus").toBool(), 2000);
        root->setProperty("contentIndex", aspectBase);
        QCoreApplication::processEvents();
        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(controller.graphicsAspect(), QString("4:3"));
        QCOMPARE(root->property("contentIndex").toInt(), aspectBase + 1);
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(controller.graphicsAspect(), QString("16:9"));
        QCOMPARE(root->property("contentIndex").toInt(), aspectBase);

        QVERIFY(controller.setGpuScale(1));
        root->setProperty("contentIndex", gpuBase);
        QCoreApplication::processEvents();
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(root->property("contentIndex").toInt(), gpuBase + 1);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(controller.graphicsGpuScale(), 2);
        QVERIFY(configText().contains("gpu_scale=2"));
        QVERIFY(preservedSettings());

        const QByteArray bytesBeforeInvalid = configText();
        QSignalSpy graphicsChanged(&controller, &launcher::LauncherController::graphicsChanged);
        QVERIFY(!controller.setGraphicsAspect("16:10"));
        QCOMPARE(controller.graphicsError(), QString("Недопустимые пропорции."));
        QCOMPARE(configText(), bytesBeforeInvalid);
        QVERIFY(!controller.setGraphicsAspect(""));
        QCOMPARE(controller.graphicsError(), QString("Недопустимые пропорции."));
        QCOMPARE(configText(), bytesBeforeInvalid);
        QVERIFY(!controller.setGpuScale(3));
        QCOMPARE(controller.graphicsError(), QString("Недопустимый внутренний масштаб GPU."));
        QCOMPARE(configText(), bytesBeforeInvalid);
        QVERIFY(!controller.setGpuScale(0));
        QCOMPARE(controller.graphicsError(), QString("Недопустимый внутренний масштаб GPU."));
        QCOMPARE(configText(), bytesBeforeInvalid);
        QVERIFY(graphicsChanged.count() >= 4);
        QCoreApplication::processEvents();
        auto* errorText = root->findChild<QObject*>("graphicsErrorText");
        QVERIFY(errorText);
        QCOMPARE(errorText->property("text").toString(), QString("Недопустимый внутренний масштаб GPU."));
        QVERIFY(errorText->property("visible").toBool());

        QVERIFY(controller.setGraphicsAspect("4:3"));
        QVERIFY(controller.graphicsError().isEmpty());
        QVERIFY(configText().contains("aspect=4:3"));
        QVERIFY(preservedSettings());
        QCoreApplication::processEvents();
        QVERIFY(!errorText->property("visible").toBool());

        const QByteArray bytesBeforeActive = configText();
        controller.launching = true;
        QVERIFY(!controller.setGameWindowSize(1280, 720));
        QCOMPARE(controller.graphicsError(), QString("Настройки графики нельзя менять во время игры."));
        QVERIFY(!controller.setGraphicsAspect("16:9"));
        QCOMPARE(controller.graphicsError(), QString("Настройки графики нельзя менять во время игры."));
        QVERIFY(!controller.setGpuScale(1));
        QCOMPARE(controller.graphicsError(), QString("Настройки графики нельзя менять во время игры."));
        QCOMPARE(configText(), bytesBeforeActive);
        controller.launching = false;

        controller.kitBuildActive = true;
        QVERIFY(!controller.setGameWindowSize(1280, 720));
        QCOMPARE(controller.graphicsError(), QString("Настройки графики нельзя менять во время сборки."));
        QVERIFY(!controller.setGraphicsAspect("16:9"));
        QCOMPARE(controller.graphicsError(), QString("Настройки графики нельзя менять во время сборки."));
        QVERIFY(!controller.setGpuScale(1));
        QCOMPARE(controller.graphicsError(), QString("Настройки графики нельзя менять во время сборки."));
        QCOMPARE(configText(), bytesBeforeActive);
        controller.kitBuildActive = false;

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
        root->setProperty("focusZone", 1);
        auto* sensitivitySlider = root->findChild<QObject*>("mouseSensitivitySlider");
        auto* centerSlider = root->findChild<QObject*>("mouseCenterRateSlider");
        QVERIFY(sensitivitySlider);
        QVERIFY(centerSlider);
        QVERIFY(root->findChild<QObject*>("mouseSettingsPanel"));
        QVERIFY(root->findChild<QObject*>("mouseInvertXButton"));
        QVERIFY(root->findChild<QObject*>("mouseInvertYButton"));
        const double initialSensitivity = controller.mouseSensitivity();
        const double initialCenterRate = controller.mouseCenterRate();
        root->setProperty("contentIndex", 76);
        action(controller, 3);
        QVERIFY(qAbs(controller.mouseSensitivity() - qRound((initialSensitivity + 0.0005) * 10000) / 10000.0) < 0.000001);
        action(controller, 2);
        QVERIFY(qAbs(controller.mouseSensitivity() - initialSensitivity) < 0.000001);
        root->setProperty("contentIndex", 77);
        action(controller, 3);
        QVERIFY(qAbs(controller.mouseCenterRate() - qRound((initialCenterRate + 0.01) * 100) / 100.0) < 0.000001);
        root->setProperty("contentIndex", 78);
        const bool initialInvertX = controller.mouseInvertX();
        action(controller, 4);
        QCOMPARE(controller.mouseInvertX(), !initialInvertX);
        root->setProperty("contentIndex", 79);
        const bool initialInvertY = controller.mouseInvertY();
        action(controller, 4);
        QCOMPARE(controller.mouseInvertY(), !initialInvertY);
        const double beforeInvalid = controller.mouseSensitivity();
        QVERIFY(!controller.setMouseSettings(2.0, controller.mouseInvertX(), controller.mouseInvertY(), controller.mouseCenterRate()));
        QVERIFY(!controller.mouseError().isEmpty());
        QCOMPARE(controller.mouseSensitivity(), beforeInvalid);

        root->setProperty("navIndex", 8);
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
        QQuickItem* savesNav = nullptr;
        QVERIFY(QMetaObject::invokeMethod(navRepeater, "itemAt",
            Q_RETURN_ARG(QQuickItem*, savesNav), Q_ARG(int, 5)));
        QVERIFY(savesNav);
        QVERIFY(savesNav->property("current").toBool());
        QVERIFY(!savesNav->property("selected").toBool());
        root->setProperty("currentPage", "Звук");
        QCoreApplication::processEvents();
        QQuickItem* soundNav = nullptr;
        QVERIFY(QMetaObject::invokeMethod(navRepeater, "itemAt",
            Q_RETURN_ARG(QQuickItem*, soundNav), Q_ARG(int, 4)));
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
        root->setProperty("navIndex", 7);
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
        root->setProperty("navIndex", 7);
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
