#include "LauncherController.h"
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
bool writeValidCard(const QString& path, char tail = 'a') {
    QByteArray image(static_cast<qsizetype>(launcher::SavesManager::cardBytes()), tail);
    const QByteArray signature("Sony PS2 Memory Card Format");
    image.replace(0, signature.size(), signature);
    return writeFile(path, image);
}
QByteArray hardwareSeed() {
    QByteArray data("D1HW001\0", 8);
    for (quint32 value : {2u, 0x1F801450u, 1u, 0x1F801578u, 1u})
        for (int i = 0; i < 4; ++i) data.append(char(value >> (i * 8)));
    return data;
}
struct Fixture {
    QTemporaryDir temp;
    QString root, iso, badIso, bios, badBios, mec, badMec, elf, boot, hardware, subDir;
    launcher::ExpectedHashes expected;
    QByteArray original;
    bool create() {
        if (!temp.isValid()) return false;
        root = temp.path();
        iso = root + "/Образ игры/Диск PAL.iso";
        badIso = root + "/Образ игры/неверный.iso";
        bios = root + "/BIOS/Европа.bin";
        badBios = root + "/BIOS/неверный.bin";
        mec = root + "/BIOS/Европа.mec";
        badMec = root + "/BIOS/неверный.mec";
        elf = root + "/data/boot.elf";
        boot = root + "/data/boot-plan.bin";
        hardware = root + "/data/hardware-state.bin";
        subDir = root + "/browse";
        if (!writeFile(iso, QByteArray(32 * 1024 * 1024, 'x')) ||
            !writeFile(badIso, "wrong ISO") ||
            !writeFile(bios, "synthetic BIOS fixture") ||
            !writeFile(badBios, "wrong BIOS") ||
            !writeFile(mec, "synthetic MEC fixture") ||
            !writeFile(badMec, "wrong MEC") ||
            !writeFile(elf, "boot elf fixture") ||
            !writeFile(boot, "boot plan fixture") ||
            !writeFile(hardware, hardwareSeed()) ||
            !writeFile(root + "/Образ игры/Альфа.iso", "another ISO fixture") ||
            !writeFile(subDir + "/выбор.iso", "browser ISO fixture")) return false;
        expected = {hash(elf), hash(iso), hash(bios), hash(boot), hash(hardware), hash(mec)};
        return expected.complete();
    }
    QByteArray config(const QString& isoPath, const QString& biosPath, const QString& mecPath) const {
        return QString("[Config]\nversion=1\n\n[Firmware]\n"
            "boot_elf=%1\niso=%2\nboot_plan=%3\nboot_plan_sha256=%4\n"
            "hardware_state=%5\nhardware_state_sha256=%6\nbios=%7\nbios_sha256=%8\nmec=%9\nmec_sha256=%10\n"
            "\n[Input]\nversion=1\nactive=default\n\n[Input.profile.default]\ndevice=0\n"
            "\n[Audio]\nvolume=5\nlast_volume=5\n\n[Graphics]\nlive_scale=1\n"
            "\n[Launcher]\nwindow_width=1280\nwindow_height=800\n"
            "\n[Saves]\nactive_card=saves/Slot1.ps2\n\n[Debug]\nEXTRA=preserve\n")
            .arg(QDir(root).relativeFilePath(elf), QDir(root).relativeFilePath(isoPath),
                 QDir(root).relativeFilePath(boot), expected.bootPlan,
                 QDir(root).relativeFilePath(hardware), expected.hardwareState,
                 QDir(root).relativeFilePath(biosPath), expected.bios,
                 QDir(root).relativeFilePath(mecPath), expected.mec).toUtf8();
    }
    bool install(const QString& isoPath, const QString& biosPath, const QString& mecPath) {
        original = config(isoPath, biosPath, mecPath);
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
    void pickerAcceptedResponsesAlwaysClose() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        launcher::LauncherController controller(temp.path(), {});
        QSignalSpy picker(&controller, &launcher::LauncherController::pickerRequested);

        const QString originalCard = controller.activeCardPath();
        const QString invalidCard = temp.path() + "/missing.ps2";
        controller.openBrowser("card", invalidCard);
        controller.applyPickedPath("card", QUrl::fromLocalFile(invalidCard));
        QVERIFY(!controller.browserOpen());
        QCOMPARE(controller.activeCardPath(), originalCard);
        QVERIFY(!controller.savesError().isEmpty());

        controller.openBrowser("cardImportFolder", temp.path());
        const auto request = picker.takeLast();
        QCOMPARE(request[0].toString(), QString("cardImportFolder"));
        QCOMPARE(request[1].toUrl(), QUrl::fromLocalFile(temp.path()));
        QVERIFY(request[3].toStringList().isEmpty());
        QVERIFY(request[4].toBool());
        controller.applyPickedPath("cardImportFolder", QUrl("https://example.invalid/card"));
        QVERIFY(!controller.browserOpen());
        QCOMPARE(controller.activeCardPath(), originalCard);
    }
    void missingAndMalformedConfigRefuseLaunch() {
        for (bool malformed : {false, true}) {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            if (malformed) QVERIFY(writeFile(launcher::GameConfig::configPath(dir.path()), "not a valid config"));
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
        QVERIFY(f.install(f.iso, f.bios, f.mec));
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
        action(controller,1);
        QCOMPARE(root->property("contentIndex").toInt(), 1);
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
        controller.openBrowser("bios", f.bios);
        QCOMPARE(picker.count(), 0);
        controller.applyPickedPath("bios", QUrl::fromLocalFile(f.bios));
        QVERIFY(controller.browserOpen()); // A stale dialog response cannot consume the active request.
        controller.applyPickedPath("iso", QUrl::fromLocalFile(f.iso));
        QVERIFY(!controller.browserOpen());
        QCOMPARE(controller.isoPath(), f.iso);
        controller.openBrowser("cardImportFolder", f.root);
        QCOMPARE(folderDialog->property("title").toString(), QString("Импорт карты из папки"));
        QCOMPARE(folderDialog->property("currentFolder").toUrl(), QUrl::fromLocalFile(f.root));
        QVERIFY(folderDialog->property("visible").toBool());
        QVERIFY(fileDialog->property("nameFilters").toStringList().size() == 1);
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
        QVERIFY(QFileInfo::exists(launcher::GameConfig::configPath(f.root)));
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
        QVERIFY(f.install(f.iso, f.bios, f.mec));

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
    void wizardKeepsConfiguredMecSavesAndRestarts() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.badIso, f.badBios, f.mec));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QVERIFY(!controller.ready());
        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        QVERIFY(root->property("wizardOpen").toBool());
        QVERIFY(!root->findChild<QObject*>("mainInteractive")->property("enabled").toBool());
        QVERIFY(!root->findChild<QObject*>("bottomBar")->property("enabled").toBool());
        action(controller,5);
        QVERIFY(!root->property("wizardOpen").toBool());
        QVERIFY(root->findChild<QObject*>("mainInteractive")->property("enabled").toBool());
        QVERIFY(root->findChild<QObject*>("bottomBar")->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(root, "openSetupWizard"));
        QVERIFY(root->property("wizardOpen").toBool());
        QCOMPARE(root->property("wizardStep").toInt(), 0);
        QCOMPARE(row(controller,0)["state"].toString(), "mismatch");
        QVERIFY(row(controller,0)["message"].toString().contains("не соответствует"));
        QVERIFY(row(controller,0)["message"].toString().contains("не соответствует поддерживаемому профилю"));
        action(controller,4);
        QVERIFY(controller.browserOpen());
        controller.applyPickedPath("iso", QUrl::fromLocalFile(f.iso));
        QVERIFY(!controller.browserOpen());
        QCOMPARE(controller.isoPath(), f.iso);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        action(controller,1);
        action(controller,4);
        QCOMPARE(root->property("wizardStep").toInt(), 1);
        QVERIFY(!root->findChild<QObject*>("wizardStepText")->property("text").toString().contains("MEC"));
        action(controller,4);
        QVERIFY(controller.browserOpen());
        controller.applyPickedPath("bios", QUrl::fromLocalFile(f.bios));
        QCOMPARE(controller.biosPath(), f.bios);
        QCOMPARE(controller.mecPath(), f.mec);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        action(controller,1);
        action(controller,1);
        action(controller,4);
        QCOMPARE(root->property("wizardStep").toInt(), 2);
        QSignalSpy beforeSave(&controller, &launcher::LauncherController::verificationChanged);
        action(controller,1);
        action(controller,4);
        QVERIFY(!root->property("wizardOpen").toBool());
        QVERIFY(controller.ready());
        QVERIFY(!controller.busy());
        QCOMPARE(beforeSave.count(), 1);
        QFile savedFile(launcher::GameConfig::configPath(f.root));
        QVERIFY(savedFile.open(QIODevice::ReadOnly));
        const auto saved = savedFile.readAll();
        QVERIFY(saved.contains("EXTRA=preserve"));
        QVERIFY(saved.contains("iso=" + QDir(f.root).relativeFilePath(f.iso).toUtf8()));
        QVERIFY(saved.contains("bios=" + QDir(f.root).relativeFilePath(f.bios).toUtf8()));
        QVERIFY(saved.contains("bios_sha256=" + f.expected.bios.toUtf8()));
        QVERIFY(saved.contains("mec=" + QDir(f.root).relativeFilePath(f.mec).toUtf8()));
        QVERIFY(saved.contains("mec_sha256=" + f.expected.mec.toUtf8()));
        launcher::LauncherController restarted(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(restarted.ready(), 5000);
        QVERIFY(!restarted.dirty());
        engine.rootObjects().clear();
        QVERIFY(qmlProblems.isEmpty());
    }
    void repairsStoredBiosAndMecHashesWithoutRehash() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
        QByteArray staleConfig = f.original;
        staleConfig.replace("bios_sha256=" + f.expected.bios.toUtf8(), "bios_sha256=" + QByteArray(64, '0'));
        staleConfig.replace("mec_sha256=" + f.expected.mec.toUtf8(), "mec_sha256=" + QByteArray(64, '1'));
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), staleConfig));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QVERIFY(controller.dirty());
        QCOMPARE(row(controller,1)["state"].toString(), "ok");
        QCOMPARE(controller.files().size(), 2);
        controller.setIsoPath(f.badIso);
        controller.setIsoPath(f.iso);
        QVERIFY(controller.dirty());
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QVERIFY(controller.dirty());
        QSignalSpy verificationChanged(&controller, &launcher::LauncherController::verificationChanged);
        QVERIFY(controller.saveConfig());
        QVERIFY(controller.ready());
        QVERIFY(!controller.busy());
        QCOMPARE(verificationChanged.count(), 1);
        QFile savedFile(launcher::GameConfig::configPath(f.root));
        QVERIFY(savedFile.open(QIODevice::ReadOnly));
        const auto saved = savedFile.readAll();
        QVERIFY(saved.contains("bios_sha256=" + f.expected.bios.toUtf8()));
        QVERIFY(saved.contains("mec_sha256=" + f.expected.mec.toUtf8()));
        launcher::LauncherController restarted(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(restarted.ready(), 5000);
        QVERIFY(!restarted.dirty());
    }
    void controlsProfilesCapturesConflictsAxesAndAtomicSave() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
        launcher::LauncherController controller(f.root, f.expected);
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
        QVERIFY(QFileInfo::exists(launcher::GameConfig::configPath(f.root)));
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
        QFile saved(launcher::GameConfig::configPath(f.root));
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
        const QString path = launcher::GameConfig::configPath(root);
        Fixture fixture;
        QVERIFY(fixture.create());
        QVERIFY(fixture.install(fixture.iso, fixture.bios, fixture.mec));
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
        launcher::LauncherController appeared(appearedDir.path(), {});
        appeared.adjustAxisDeadzone(0, true);
        const QString appearedPath = launcher::GameConfig::configPath(appearedDir.path());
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
        QVERIFY(QFileInfo::exists(launcher::GameConfig::configPath(cyrillicRoot)));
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
            const QString unreadablePath = launcher::GameConfig::configPath(unreadableDir.path());
            const QByteArray protectedBytes = fixture.original;
            QVERIFY(writeFile(unreadablePath, protectedBytes));
            QVERIFY(QFile::setPermissions(unreadablePath, QFileDevice::Permissions{}));
            launcher::LauncherController unreadable(unreadableDir.path(), {});
            QVERIFY(unreadable.controlsError().contains("Не удалось прочитать"));
            QVERIFY(!unreadable.saveControls());
            QVERIFY(QFile::setPermissions(unreadablePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
            QFile protectedFile(unreadablePath);
            QVERIFY(protectedFile.open(QIODevice::ReadOnly));
            QCOMPARE(protectedFile.readAll(), protectedBytes);
        }
#endif
    }
    void soundGraphicsCaptureAndBigPictureUi() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
        launcher::LauncherController controller(f.root, f.expected);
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
        QFile unified(launcher::GameConfig::configPath(f.root));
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
        action(controller, 4);
        QCOMPARE(controller.volume(), 37);
        root->setProperty("currentPage", "Графика");
        auto* options = root->findChild<QObject*>("graphicsOptions");
        QVERIFY(options);
        QCOMPARE(options->property("count").toInt(), 8);
        for (int i=0; i<8; ++i) {
            QQuickItem* option = nullptr;
            QVERIFY(QMetaObject::invokeMethod(options, "itemAt", Q_RETURN_ARG(QQuickItem*, option), Q_ARG(int, i)));
            QVERIFY(option);
            QVERIFY(!option->property("enabled").toBool());
            QVERIFY(option->property("text").toString().contains("Пока не поддерживается движком"));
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
        QVERIFY(QFileInfo::exists(launcher::GameConfig::configPath(f.root)));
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
    void invalidVolumeFallsBackAndMuteRemembersVolume() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
        QByteArray brokenAudio = f.original;
        brokenAudio.replace("volume=5", "volume=not-a-number");
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), brokenAudio));
        launcher::LauncherController controller(f.root, f.expected);
        QCOMPARE(controller.volume(), 5);
        controller.setVolume(63);
        controller.setMuted(true);
        controller.setMuted(false);
        QCOMPARE(controller.volume(), 63);
    }
    void savesControllerAndPageSmoke() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString root=temp.path();
        launcher::LauncherController controller(root,{});
        QCOMPARE(controller.activeCardPath(),root+"/saves/Slot1.ps2");
        QVERIFY(!controller.cardValid());
        QVERIFY(controller.createNewCard());
        QCOMPARE(QFileInfo(controller.activeCardPath()).fileName(),QString("Slot1.ps2"));
        QCOMPARE(QFileInfo(controller.activeCardPath()).size(),launcher::SavesManager::cardBytes());
        QVERIFY(controller.cardValid());
        QVERIFY(controller.createNewCard());
        QCOMPARE(QFileInfo(controller.activeCardPath()).fileName(),QString("Slot2.ps2"));
        launcher::LauncherController restartedCard(root,{});
        QCOMPARE(restartedCard.activeCardPath(),controller.activeCardPath());
        QVERIFY(controller.setActiveCard(root+"/saves/Slot1.ps2"));
        QVERIFY(controller.createManualBackup("Перед боссом"));
        QCOMPARE(controller.backupEntries().size(),1);
        const auto backup=controller.backupEntries().first().toMap();
        QCOMPARE(backup["name"].toString(),QString("Перед боссом"));
        QCOMPARE(backup["reasonLabel"].toString(),QString("Ручная копия"));
        QVERIFY(backup["manual"].toBool());
        QVERIFY(controller.createManualBackup("Перед боссом"));
        QVERIFY(controller.savesMessage().contains("Такая резервная копия"));

        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* rootObject=loadUi(engine,controller);
        QVERIFY2(rootObject,qPrintable(qmlProblems.join("\n")));
        rootObject->setProperty("wizardOpen", false);
        auto qmlAction = [&](int value) {
            return QMetaObject::invokeMethod(rootObject, "handleGamepadAction", Q_ARG(QVariant, value));
        };
        rootObject->setProperty("navIndex",5);
        rootObject->setProperty("focusZone",0);
        QVERIFY(qmlAction(4));
        QCOMPARE(rootObject->property("currentPage").toString(),QString("Сохранения"));
        QVERIFY(rootObject->findChild<QObject*>("savesPage"));
        QVERIFY(rootObject->findChild<QObject*>("backupsList"));
        QVERIFY(rootObject->findChild<QObject*>("chooseCardButton"));
        QVERIFY(writeValidCard(controller.activeCardPath(),'x'));
        controller.refreshSaves();
        QCoreApplication::processEvents();
        if(auto* window=qobject_cast<QQuickWindow*>(rootObject)) {
            window->showNormal();
            QCoreApplication::processEvents();
            window->grabWindow().save(screenshotPath("launcher-ui-saves.png"));
        }
        auto* window=qobject_cast<QQuickWindow*>(rootObject);
        QVERIFY(window);
        auto* nameInput=rootObject->findChild<QObject*>("backupNameInput");
        QVERIFY(nameInput);
        nameInput->setProperty("text", "My copy");
        QCOMPARE(nameInput->property("text").toString(),QString("My copy"));
        QVERIFY(QMetaObject::invokeMethod(rootObject,"restoreKeyboardFocus"));
        QVERIFY(rootObject->findChild<QObject*>("mainColumn")->property("activeFocus").toBool());
        rootObject->setProperty("focusZone",1);
        rootObject->setProperty("contentIndex",3);
        QCOMPARE(rootObject->property("contentIndex").toInt(),3);
        QVERIFY(QMetaObject::invokeMethod(rootObject,"createManualBackupFromField"));
        bool customNameFound=false;
        for(const auto& item:controller.backupEntries())
            customNameFound=customNameFound||item.toMap()["name"].toString()=="My copy";
        QVERIFY(customNameFound);
        QVERIFY(writeFile(root+"/saves/Slot1.ps2",QByteArray(static_cast<qsizetype>(launcher::SavesManager::cardBytes()),'z')));
        rootObject->setProperty("focusZone",1);
        QVERIFY(QMetaObject::invokeMethod(rootObject,"activateControl",Q_ARG(QVariant,7)));
        QVERIFY(rootObject->property("confirmOpen").toBool());
        QCOMPARE(rootObject->property("confirmAction").toString(),QString("restore"));
        QVERIFY(qmlAction(5));
        QVERIFY(!rootObject->property("confirmOpen").toBool());
        QVERIFY(controller.restoreBackup(backup["id"].toString()));
        QCOMPARE(controller.backupEntries().size(),3);
        int backupRow=-1;
        for(int i=0;i<controller.backupEntries().size();++i)
            if(controller.backupEntries()[i].toMap()["id"].toString()==backup["id"].toString()) backupRow=i;
        QVERIFY(backupRow>=0);
        QVERIFY(QMetaObject::invokeMethod(rootObject,"activateControl",Q_ARG(QVariant,7+backupRow*2+1)));
        QCOMPARE(rootObject->property("confirmAction").toString(),QString("delete"));
        QVERIFY(qmlAction(4));
        QCOMPARE(controller.backupEntries().size(),2);
        for(const auto& item:controller.backupEntries())
            QVERIFY(item.toMap()["id"].toString()!=backup["id"].toString());
        bool safetyFound=false;
        for(const auto& item:controller.backupEntries())
            safetyFound=safetyFound||item.toMap()["reasonLabel"].toString()==QString("Перед восстановлением");
        QVERIFY(safetyFound);
        const QString source=root+"/external/card.ps2";
        QVERIFY(writeValidCard(source,'q'));
        QVERIFY(controller.importCardFromPath(source));
        QCOMPARE(hash(controller.activeCardPath()),hash(source));
        const QString importFolder=root+"/import-folder";
        QVERIFY(writeValidCard(importFolder+"/folder-card.ps2",'r'));
        controller.openBrowser("cardImportFolder",importFolder);
        controller.applyPickedPath("cardImportFolder",QUrl::fromLocalFile(importFolder));
        QVERIFY(!controller.browserOpen());
        QCOMPARE(hash(controller.activeCardPath()),hash(importFolder+"/folder-card.ps2"));
        const QString exportDir=root+"/exports";
        QVERIFY(QDir().mkpath(exportDir+"/nested"));
        controller.openBrowser("cardExportFolder",exportDir);
        controller.applyPickedPath("cardExportFolder",QUrl::fromLocalFile(exportDir+"/nested"));
        QVERIFY(!controller.browserOpen());
        QDir exported(exportDir);
        const auto files=QDir(exportDir+"/nested").entryList({"*.ps2"},QDir::Files);
        QCOMPARE(files.size(),1);
        QCOMPARE(hash(exportDir+"/nested/"+files.first()),hash(importFolder+"/folder-card.ps2"));
        QVERIFY2(qmlProblems.isEmpty(),qPrintable(qmlProblems.join("\n")));
        engine.rootObjects().clear();
    }
    void saveCardLeaseRejectsControllerMutations() {
#if defined(Q_OS_WIN)
        QSKIP("POSIX flock lease test");
#else
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString root = temp.path();
        const QString card = root + "/saves/Slot1.ps2";
        const QString other = root + "/saves/Slot2.ps2";
        QVERIFY(writeValidCard(card));
        QVERIFY(writeValidCard(other, 'b'));
        const QString lockPath = QFileInfo(card).canonicalFilePath() + ".drakengard.lock";
        const QByteArray nativeLockPath = QFile::encodeName(lockPath);
        const int fd = ::open(nativeLockPath.constData(), O_CREAT | O_RDWR, 0600);
        QVERIFY(fd >= 0);
        QVERIFY(::flock(fd, LOCK_EX | LOCK_NB) == 0);

        launcher::LauncherController controller(root, {});
        QSignalSpy started(&controller, &launcher::LauncherController::gameStarted);
        controller.launchGame();
        QVERIFY(controller.launchError().contains("используется"));
        QCOMPARE(started.count(), 0);
        const QString activeCard = controller.activeCardPath();
        QVERIFY(!controller.setActiveCard(other));
        QVERIFY(controller.savesError().contains("используется"));
        QCOMPARE(controller.activeCardPath(), activeCard);
        QVERIFY(controller.cardInUse());
        QVERIFY(!controller.createManualBackup("blocked"));

        QVERIFY(::flock(fd, LOCK_UN) == 0);
        ::close(fd);
        controller.refreshSaves();
        QVERIFY(!controller.cardInUse());
        QVERIFY(controller.createManualBackup("after release"));
#endif
    }
    void managedBackupCannotBecomeActiveCard() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString root = temp.path();
        const QString card = root + "/saves/Slot1.ps2";
        QVERIFY(writeValidCard(card));
        launcher::LauncherController controller(root, {});
        QVERIFY(controller.createManualBackup("managed"));
        const QStringList backups = QDir(root + "/saves/backups").entryList({"*.ps2"}, QDir::Files);
        QCOMPARE(backups.size(), 1);
        const QString backup = root + "/saves/backups/" + backups.first();
        QVERIFY(!controller.setActiveCard(backup));
        QVERIFY(controller.savesError().contains("коп"));
        QCOMPARE(controller.activeCardPath(), card);

        QFile config(launcher::GameConfig::configPath(root));
        QVERIFY(config.open(QIODevice::ReadOnly));
        auto configBytes = config.readAll();
        config.close();
        configBytes.replace("active_card=saves/Slot1.ps2", "active_card=" + QDir(root).relativeFilePath(backup).toUtf8());
        QVERIFY(writeFile(launcher::GameConfig::configPath(root), configBytes));
        launcher::LauncherController restarted(root, {});
        QCOMPARE(restarted.activeCardPath(), card);
        QVERIFY(restarted.savesError().contains("коп"));
        QVERIFY(QFile::remove(backup));
        QVERIFY(QFileInfo::exists(card));
        QVERIFY(restarted.cardValid());
        QVERIFY(restarted.activeCardPath().contains("/saves/"));
        QVERIFY(!restarted.activeCardPath().contains("/saves/backups/"));
    }
    void audioPersistenceFailureLeavesVolumeUntouched() {
#if defined(Q_OS_WIN)
        QSKIP("POSIX permission semantics");
#else
        if (geteuid() == 0) QSKIP("root bypasses directory write permissions");
#endif
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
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
    void stalePackageHashesMapToRowsAndCannotBeRepairedAway() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
        QByteArray staleConfig = f.original;
        staleConfig.replace("boot_plan_sha256=" + f.expected.bootPlan.toUtf8(), "boot_plan_sha256=" + QByteArray(64, '0'));
        staleConfig.replace("hardware_state_sha256=" + f.expected.hardwareState.toUtf8(), "hardware_state_sha256=" + QByteArray(64, '1'));
        staleConfig.replace("bios_sha256=" + f.expected.bios.toUtf8(), "bios_sha256=" + QByteArray(64, '2'));
        staleConfig.replace("mec_sha256=" + f.expected.mec.toUtf8(), "mec_sha256=" + QByteArray(64, '3'));
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), staleConfig));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QVERIFY(!controller.ready());
        QVERIFY(controller.dirty());
        QVERIFY(controller.verificationMessage().contains("boot-plan config hash"));
        QVERIFY(controller.verificationMessage().contains("hardware-state config hash"));
        QCOMPARE(controller.files().size(), 2);
        QCOMPARE(row(controller,0)["state"].toString(), "ok");
        auto hiddenBootFailure = controller.verified;
        hiddenBootFailure.ready = false;
        hiddenBootFailure.files.resize(10);
        hiddenBootFailure.files[8] = {"BIOS config hash", {}, "Хэш не соответствует профилю.", launcher::FileState::Mismatch};
        hiddenBootFailure.files[3] = {"boot.elf", f.elf, "Файл не найден.", launcher::FileState::Missing};
        controller.applyVerification(hiddenBootFailure);
        QCOMPARE(row(controller,1)["state"].toString(), "mismatch");
        QVERIFY(row(controller,1)["message"].toString().contains("Хэш не соответствует"));
        QVERIFY(controller.verificationMessage().contains("boot.elf"));
        QVERIFY(!controller.saveConfig());
        QFile current(launcher::GameConfig::configPath(f.root));
        QVERIFY(current.open(QIODevice::ReadOnly));
        QCOMPARE(current.readAll(), staleConfig);
    }
    void hiddenMissingPackageFileIsExplainedInMainAndWizard() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
        const QByteArray bootPlan = "boot plan fixture";
        QVERIFY(QFile::remove(f.boot));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QCOMPARE(controller.files().size(), 2);
        for (const auto& visible : controller.files())
            QCOMPARE(visible.toMap()["state"].toString(), "ok");
        QVERIFY(!controller.ready());
        QVERIFY(controller.verificationMessage().contains("boot-plan.bin"));
        QVERIFY(controller.verificationMessage().contains("data/boot-plan.bin"));
        QVERIFY(controller.verificationMessage().contains("Файл не найден."));
        QVERIFY(controller.verificationMessage().contains("Генерация boot-plan.bin не выполнена"));

        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        auto* mainError = root->findChild<QObject*>("verificationErrorText");
        QVERIFY(mainError && mainError->property("visible").toBool());
        QCOMPARE(mainError->property("text").toString(), controller.verificationMessage());
        QVERIFY(QMetaObject::invokeMethod(root, "openSetupWizard"));
        auto* wizardError = root->findChild<QObject*>("wizardVerificationError");
        QVERIFY(wizardError && wizardError->property("visible").toBool());
        QCOMPARE(wizardError->property("text").toString(), controller.verificationMessage());

        QVERIFY(writeFile(f.boot, bootPlan));
        controller.verifyNow();
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QVERIFY(controller.verificationMessage().isEmpty());
        engine.rootObjects().clear();
        QVERIFY(qmlProblems.isEmpty());
    }
    void incompletePrimaryVerificationHidesDerivedDiagnostics() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.badIso, f.badBios, f.mec));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QVERIFY(!controller.ready());
        QVERIFY(controller.verificationMessage().isEmpty());
        QFile log(f.root + "/logs/launcher.log");
        QVERIFY(log.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(log.readAll());
        QVERIFY(!text.contains("MEC"));
        QVERIFY(!text.contains("boot-plan.bin"));
        QVERIFY(!text.contains("hardware-state.bin"));
    }
    void kitBuildRunsAutomaticallyLogsAndCanRetry() {
        ScopedEnvironment debugTab("DRAKENGARD_DEBUG_TAB", "1");
        ScopedEnvironment fakeFailure("FAKE_KIT_FAIL", "1");
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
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
    void missingGeneratableHardwareStateIsRecreatedAndEnablesPlay() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
        QVERIFY(QFile::remove(f.hardware));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QCOMPARE(hash(f.hardware), f.expected.hardwareState);
        QVERIFY(controller.verificationMessage().isEmpty());
        QQmlApplicationEngine engine;
        qmlProblems.clear();
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        auto* play = root->findChild<QObject*>("playButton");
        QVERIFY(play && play->property("enabled").toBool());
        QCOMPARE(controller.files().size(), 2);
        QVERIFY(root->findChild<QObject*>("homeStats"));
        QVERIFY(root->findChild<QObject*>("homeSaveCard"));
        QVERIFY(!root->findChild<QObject*>("fileStatusRow-0"));
        engine.rootObjects().clear();
        QVERIFY(qmlProblems.isEmpty());
    }
    void hiddenPackageHashMismatchesBlockReadyAndSave() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
        QByteArray staleConfig = f.original;
        staleConfig.replace("boot_plan_sha256=" + f.expected.bootPlan.toUtf8(), "boot_plan_sha256=" + QByteArray(64, '0'));
        staleConfig.replace("hardware_state_sha256=" + f.expected.hardwareState.toUtf8(), "hardware_state_sha256=" + QByteArray(64, '1'));
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), staleConfig));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QCOMPARE(controller.files().size(), 2);
        for (const auto& visible : controller.files())
            QCOMPARE(visible.toMap()["state"].toString(), "ok");
        QVERIFY(!controller.ready());
        QVERIFY(controller.dirty());
        QVERIFY(controller.verificationMessage().contains("boot-plan config hash"));
        QVERIFY(controller.verificationMessage().contains("hardware-state config hash"));
        QVERIFY(!controller.saveConfig());
        QFile current(launcher::GameConfig::configPath(f.root));
        QVERIFY(current.open(QIODevice::ReadOnly));
        QCOMPARE(current.readAll(), staleConfig);
    }
    void freshLaunchVerificationRejectsChangedIsoAndMissingExecutable() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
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
        QVERIFY(missing.install(missing.iso, missing.bios, missing.mec));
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
        QVERIFY(f.install(f.iso, f.bios, f.mec));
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
        QVERIFY(f.install(f.iso, f.bios, f.mec));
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
        QVERIFY(controller.gameActive());
        QVERIFY(controller.busy());
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), f.original+"\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(), 5000);
        QCOMPARE(started.count(), 0);
        QCOMPARE(failed.count(), 1);
        QVERIFY2(controller.launchError().contains("Drakengard.ini"), qPrintable(controller.launchError()));
        QVERIFY(controller.launchError().contains("изменён"));
    }
    void launchUsesFreshConfiguredCardAndRejectsManagedBackup() {
#if defined(Q_OS_WIN)
        QSKIP("Native environment capture test is POSIX-only");
#else
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
        QVERIFY(writeFile(f.root + "/Drakengard",
            "#!/bin/sh\nprintf '%s' \"$DRAKENGARD_MEMORY_CARD\" > \"$CARD_CAPTURE\"\n"));
        QVERIFY(QFile::setPermissions(f.root + "/Drakengard",
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QString customCard = f.root + "/saves/custom.ps2";
        QVERIFY(writeValidCard(customCard));
        const QString capture = f.root + "/card-env.txt";
        struct RestoreEnv {
            bool captureExisted = qEnvironmentVariableIsSet("CARD_CAPTURE");
            QByteArray captureValue = qgetenv("CARD_CAPTURE");
            ~RestoreEnv() {
                if (captureExisted) qputenv("CARD_CAPTURE", captureValue);
                else qunsetenv("CARD_CAPTURE");
            }
        } restore;
        qputenv("CARD_CAPTURE", QFile::encodeName(capture));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QByteArray updated = f.original;
        updated.replace("active_card=saves/Slot1.ps2",
            "active_card=" + QDir(f.root).relativeFilePath(customCard).toUtf8());
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), updated));
        QSignalSpy started(&controller, &launcher::LauncherController::gameStarted);
        controller.launchGame();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(), 5000);
        QCOMPARE(started.count(), 1);
        QCOMPARE(controller.activeCardPath(), customCard);
        QFile captured(capture);
        QVERIFY(captured.open(QIODevice::ReadOnly));
        QCOMPARE(captured.readAll(), QDir(f.root).relativeFilePath(customCard).toUtf8());

        const QString backup = f.root + "/saves/backups/managed.ps2";
        QVERIFY(writeValidCard(backup, 'b'));
        updated.replace("active_card=" + QDir(f.root).relativeFilePath(customCard).toUtf8(),
            "active_card=" + QDir(f.root).relativeFilePath(backup).toUtf8());
        QVERIFY(writeFile(launcher::GameConfig::configPath(f.root), updated));
        QSignalSpy failed(&controller, &launcher::LauncherController::gameFailed);
        controller.launchGame();
        QCOMPARE(failed.count(), 1);
        QCOMPARE(started.count(), 1);
        QVERIFY(controller.launchError().contains("резервных копий"));
#endif
    }
#if !defined(Q_OS_WIN)
    void autoBackupRunsBeforeStubLaunchAndDeduplicates() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso,f.bios,f.mec));
        QVERIFY(writeFile(f.root+"/Drakengard","#!/bin/sh\nsleep 0.15\nexit 0\n"));
        QVERIFY(QFile::setPermissions(f.root+"/Drakengard",QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner));
        QVERIFY(writeValidCard(f.root+"/saves/Slot1.ps2",'a'));
        launcher::LauncherController controller(f.root,f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(),5000);
        controller.launchGame();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(),5000);
        QCOMPARE(controller.backupEntries().size(),1);
        QCOMPARE(controller.backupEntries().first().toMap()["reasonLabel"].toString(),QString("Перед запуском"));
        controller.launchGame();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(),5000);
        QCOMPARE(controller.backupEntries().size(),1);
        QVERIFY(writeValidCard(f.root+"/saves/Slot1.ps2",'z'));
        controller.launchGame();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(),5000);
        QCOMPARE(controller.backupEntries().size(),2);
    }
    void gamepadIsSuppressedUntilStubProcessFinishes() {
        ScopedEnvironment debugTab("DRAKENGARD_DEBUG_TAB", "1");
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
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
        const QString settingsPath = launcher::GameConfig::configPath(f.root);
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
        const QString originalBios = controller.biosPath();
        const QString originalMec = controller.mecPath();
        QVERIFY(!controller.saveConfig());
        controller.setIsoPath(f.badIso);
        controller.setBiosPath(f.badBios);
        controller.verifyNow();
        QCOMPARE(controller.isoPath(), originalIso);
        QCOMPARE(controller.biosPath(), originalBios);
        QCOMPARE(controller.mecPath(), originalMec);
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
