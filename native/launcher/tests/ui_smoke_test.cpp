#include "LauncherController.h"
#include <QtTest>
#include <QDir>
#include <QFile>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickItem>
#include <QQuickStyle>
#include <QFileInfo>

namespace {
QStringList qmlProblems;
void messageHandler(QtMsgType type, const QMessageLogContext&, const QString& message) {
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
            !writeFile(hardware, "hardware fixture") ||
            !writeFile(root + "/Образ игры/Альфа.iso", "another ISO fixture") ||
            !writeFile(subDir + "/выбор.iso", "browser ISO fixture")) return false;
        expected = {hash(elf), hash(iso), hash(bios), hash(boot), hash(hardware), hash(mec)};
        return expected.complete();
    }
    QByteArray config(const QString& isoPath, const QString& biosPath, const QString& mecPath) const {
        return QString("%1\n%2\n%3\n%4\n%5\n%6\n%7\n%8\n%9\n%10\nEXTRA=preserve\r\n")
            .arg(QDir(root).relativeFilePath(elf), QDir(root).relativeFilePath(isoPath),
                 QDir(root).relativeFilePath(boot), expected.bootPlan,
                 QDir(root).relativeFilePath(hardware), expected.hardwareState,
                 QDir(root).relativeFilePath(biosPath), expected.bios,
                 QDir(root).relativeFilePath(mecPath), expected.mec).toUtf8();
    }
    bool install(const QString& isoPath, const QString& biosPath, const QString& mecPath) {
        original = config(isoPath, biosPath, mecPath);
        return writeFile(root + "/Drakengard.ini", original);
    }
};
QObject* loadUi(QQmlApplicationEngine& engine, launcher::LauncherController& controller) {
    engine.rootContext()->setContextProperty("controller", &controller);
    engine.load(QUrl::fromLocalFile(QStringLiteral(QML_SOURCE_DIR "/Main.qml")));
    return engine.rootObjects().isEmpty() ? nullptr : engine.rootObjects().front();
}
void action(launcher::LauncherController& controller, int a) { controller.triggerGamepadAction(a); }
QVariantMap row(const launcher::LauncherController& c, int i) { return c.files().value(i).toMap(); }
int entryIndex(launcher::LauncherController& c, const QString& name) {
    const auto list = c.browserEntries();
    for (int i=0; i<list.size(); ++i) if (list[i].toMap()["name"].toString() == name) return i;
    return -1;
}
void movePickerTo(launcher::LauncherController& c, QObject* root, const QString& name) {
    auto* list = root->findChild<QObject*>("browserList");
    const int target = entryIndex(c, name);
    if (target < 0 || !list) return;
    list->setProperty("currentIndex", 0);
    for (int i=0; i<target; ++i) action(c, 1);
}
}

class UiSmokeTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QQuickStyle::setStyle("Basic"); qInstallMessageHandler(messageHandler); }
    void cleanupTestCase() { qInstallMessageHandler(nullptr); }
    void missingAndMalformedConfigRefuseLaunch() {
        for (bool malformed : {false, true}) {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            if (malformed) QVERIFY(writeFile(dir.path()+"/Drakengard.ini", "not a valid config"));
            launcher::LauncherController controller(dir.path(), {});
            QVERIFY(!controller.configValid());
            QVERIFY(!controller.ready());
            QQmlApplicationEngine engine;
            qmlProblems.clear();
            auto* root = loadUi(engine, controller);
            QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
            QVERIFY(root->findChild<QObject*>("playButton"));
            QVERIFY(!root->findChild<QObject*>("playButton")->property("enabled").toBool());
            QVERIFY(root->findChild<QObject*>("configErrorText"));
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
        QCOMPARE(row(controller,5)["state"].toString(), "ok");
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
        if (auto* window = qobject_cast<QQuickWindow*>(root))
            window->grabWindow().save(QDir::current().filePath("launcher-ui-smoke.png"));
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
        QVERIFY(controller.browserMode() == "bios");
        QVERIFY(!root->findChild<QObject*>("mainInteractive")->property("enabled").toBool());
        QVERIFY(!root->findChild<QObject*>("bottomBar")->property("enabled").toBool());
        auto* browserPath = root->findChild<QObject*>("browserPath");
        QVERIFY(browserPath);
        QVERIFY(QMetaObject::invokeMethod(browserPath, "forceActiveFocus"));
        browserPath->setProperty("text", f.root);
        QTRY_VERIFY(root->property("pathEditing").toBool());
        auto* quickWindow = qobject_cast<QQuickWindow*>(root);
        QVERIFY(quickWindow);
        QTest::keyClick(quickWindow, Qt::Key_Escape);
        QVERIFY(!root->property("pathEditing").toBool());
        action(controller,2);
        QVERIFY(controller.browserPath().endsWith("BIOS") == false);
        action(controller,5);
        QVERIFY(!controller.browserOpen());
        QCOMPARE(root->property("focusZone").toInt(), 1);
        QVERIFY(root->findChild<QObject*>("mainInteractive")->property("enabled").toBool());
        QVERIFY(root->findChild<QObject*>("bottomBar")->property("enabled").toBool());
        action(controller,5);
        QCOMPARE(root->property("focusZone").toInt(), 0);

        controller.openBrowser("iso", f.iso);
        QVERIFY(controller.browserOpen());
        const QString currentDir = controller.browserPath();
        QVERIFY(currentDir.endsWith("Образ игры"));
        const int file = entryIndex(controller, "Диск PAL.iso");
        QVERIFY(file >= 0);
        movePickerTo(controller, root, "Диск PAL.iso");
        action(controller,4);
        QVERIFY(!controller.browserOpen());
        QCOMPARE(controller.isoPath(), f.iso);

        controller.setIsoPath(f.badIso);
        QVERIFY(controller.busy());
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
        QVERIFY(QFileInfo::exists(f.root+"/config/launcher.ini"));
        QVERIFY(changed.count() > 0);
        engine.rootObjects().clear();
        QVERIFY2(qmlProblems.isEmpty(), qPrintable(qmlProblems.join("\n")));
    }
    void wizardAutoDiscoversMecSavesAndRestarts() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.badIso, f.badBios, f.badMec));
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
        QVERIFY(controller.browserMode() == "iso");
        const int isoEntry = entryIndex(controller, "Диск PAL.iso");
        QVERIFY(isoEntry >= 0);
        movePickerTo(controller, root, "Диск PAL.iso");
        action(controller,4);
        QVERIFY(!controller.browserOpen());
        QCOMPARE(controller.isoPath(), f.iso);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        action(controller,1);
        action(controller,4);
        QCOMPARE(root->property("wizardStep").toInt(), 1);
        action(controller,4);
        QVERIFY(controller.browserOpen());
        QVERIFY(controller.browserMode() == "bios");
        const int biosEntry = entryIndex(controller, "Европа.bin");
        QVERIFY(biosEntry >= 0);
        movePickerTo(controller, root, "Европа.bin");
        action(controller,4);
        QCOMPARE(controller.biosPath(), f.bios);
        QCOMPARE(controller.mecPath(), f.mec);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        action(controller,1);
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
        QFile savedFile(f.root+"/Drakengard.ini");
        QVERIFY(savedFile.open(QIODevice::ReadOnly));
        const auto saved = savedFile.readAll();
        QVERIFY(saved.endsWith("EXTRA=preserve\r\n"));
        const auto originalLines = f.original.split('\n');
        const auto savedLines = saved.split('\n');
        for (int i : {0,2,3,4,5,10}) QCOMPARE(savedLines[i], originalLines[i]);
        QCOMPARE(savedLines[1], QDir(f.root).relativeFilePath(f.iso).toUtf8());
        QCOMPARE(savedLines[6], QDir(f.root).relativeFilePath(f.bios).toUtf8());
        QCOMPARE(savedLines[7], f.expected.bios.toUtf8());
        QCOMPARE(savedLines[8], QDir(f.root).relativeFilePath(f.mec).toUtf8());
        QCOMPARE(savedLines[9], f.expected.mec.toUtf8());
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
        auto lines = f.original.split('\n');
        lines[7] = QByteArray(64, '0');
        lines[9] = QByteArray(64, '1');
        const QByteArray staleConfig = lines.join('\n');
        QVERIFY(writeFile(f.root+"/Drakengard.ini", staleConfig));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QVERIFY(controller.dirty());
        QCOMPARE(row(controller,1)["state"].toString(), "ok");
        QCOMPARE(row(controller,2)["state"].toString(), "ok");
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
        QFile savedFile(f.root+"/Drakengard.ini");
        QVERIFY(savedFile.open(QIODevice::ReadOnly));
        const auto saved = savedFile.readAll().split('\n');
        QCOMPARE(saved[7], f.expected.bios.toUtf8());
        QCOMPARE(saved[9], f.expected.mec.toUtf8());
        launcher::LauncherController restarted(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(restarted.ready(), 5000);
        QVERIFY(!restarted.dirty());
    }
    void stalePackageHashesMapToRowsAndCannotBeRepairedAway() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
        auto lines = f.original.split('\n');
        lines[3] = QByteArray(64, '0');
        lines[5] = QByteArray(64, '1');
        lines[7] = QByteArray(64, '2');
        lines[9] = QByteArray(64, '3');
        const QByteArray staleConfig = lines.join('\n');
        QVERIFY(writeFile(f.root+"/Drakengard.ini", staleConfig));
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.busy(), 5000);
        QVERIFY(!controller.ready());
        QVERIFY(controller.dirty());
        QCOMPARE(row(controller,4)["state"].toString(), "mismatch");
        QCOMPARE(row(controller,5)["state"].toString(), "mismatch");
        QVERIFY(row(controller,4)["message"].toString().contains("Drakengard.ini"));
        QVERIFY(row(controller,5)["message"].toString().contains("Drakengard.ini"));
        QVERIFY(!controller.saveConfig());
        QFile current(f.root+"/Drakengard.ini");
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
#if !defined(Q_OS_WIN)
        struct RestoreEnv {
            bool existed = qEnvironmentVariableIsSet("DRAKENGARD_LAUNCHER_NATIVE");
            QByteArray value = qgetenv("DRAKENGARD_LAUNCHER_NATIVE");
            ~RestoreEnv() { if (existed) qputenv("DRAKENGARD_LAUNCHER_NATIVE", value); else qunsetenv("DRAKENGARD_LAUNCHER_NATIVE"); }
        } restore;
        qputenv("DRAKENGARD_LAUNCHER_NATIVE", "1");
#endif
        QSignalSpy planFailed(&noExecutable, &launcher::LauncherController::gameFailed);
        noExecutable.launchGame();
        QVERIFY(noExecutable.gameActive());
        QTRY_VERIFY_WITH_TIMEOUT(!noExecutable.gameActive(), 5000);
        QCOMPARE(planFailed.count(), 1);
        QVERIFY(noExecutable.launchError().contains("missing"));
        QVERIFY(!noExecutable.gameRunning());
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
        struct RestoreEnv {
            bool existed = qEnvironmentVariableIsSet("DRAKENGARD_LAUNCHER_NATIVE");
            QByteArray value = qgetenv("DRAKENGARD_LAUNCHER_NATIVE");
            ~RestoreEnv() { if (existed) qputenv("DRAKENGARD_LAUNCHER_NATIVE", value); else qunsetenv("DRAKENGARD_LAUNCHER_NATIVE"); }
        } restore;
        qputenv("DRAKENGARD_LAUNCHER_NATIVE", "1");
#endif
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QSignalSpy failed(&controller, &launcher::LauncherController::gameFailed);
        QSignalSpy started(&controller, &launcher::LauncherController::gameStarted);
        controller.launchGame();
        QVERIFY(controller.gameActive());
        QVERIFY(controller.busy());
        QVERIFY(writeFile(f.root+"/Drakengard.ini", f.original+"\n"));
        QTRY_VERIFY_WITH_TIMEOUT(!controller.gameActive(), 5000);
        QCOMPARE(started.count(), 0);
        QCOMPARE(failed.count(), 1);
        QVERIFY2(controller.launchError().contains("Drakengard.ini"), qPrintable(controller.launchError()));
        QVERIFY(controller.launchError().contains("изменён"));
    }
#if !defined(Q_OS_WIN)
    void gamepadIsSuppressedUntilStubProcessFinishes() {
        Fixture f;
        QVERIFY(f.create());
        QVERIFY(f.install(f.iso, f.bios, f.mec));
        const QString stub = f.root+"/Drakengard";
        QVERIFY(writeFile(stub, "#!/bin/sh\nsleep 0.2\nexit 7\n"));
        QVERIFY(QFile::setPermissions(stub, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        struct RestoreEnv {
            bool existed = qEnvironmentVariableIsSet("DRAKENGARD_LAUNCHER_NATIVE");
            QByteArray value = qgetenv("DRAKENGARD_LAUNCHER_NATIVE");
            ~RestoreEnv() { if (existed) qputenv("DRAKENGARD_LAUNCHER_NATIVE", value); else qunsetenv("DRAKENGARD_LAUNCHER_NATIVE"); }
        } restore;
        qputenv("DRAKENGARD_LAUNCHER_NATIVE", "1");
        launcher::LauncherController controller(f.root, f.expected);
        QTRY_VERIFY_WITH_TIMEOUT(controller.ready(), 5000);
        QQmlApplicationEngine engine;
        auto* root = loadUi(engine, controller);
        QVERIFY2(root, qPrintable(qmlProblems.join("\n")));
        auto* window = qobject_cast<QQuickWindow*>(root);
        QVERIFY(window);
        QSignalSpy actions(&controller, &launcher::LauncherController::gamepadAction);
        QSignalSpy finished(&controller, &launcher::LauncherController::gameFinished);
        QSignalSpy failed(&controller, &launcher::LauncherController::gameFailed);
        controller.launchGame();
        QVERIFY(controller.gameActive());
        QVERIFY(!window->close());
        QVERIFY(window->isVisible());
        action(controller,1);
        QCOMPARE(actions.count(), 0);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QCOMPARE(finished[0][0].toInt(), 7);
        QCOMPARE(finished[0][1].toBool(), false);
        QVERIFY(!controller.gameActive());
        QCOMPARE(failed.count(), 0);
        action(controller,1);
        QCOMPARE(actions.count(), 1);
        engine.rootObjects().clear();
        QVERIFY(qmlProblems.isEmpty());
    }
#endif
};

QTEST_MAIN(UiSmokeTest)
#include "ui_smoke_test.moc"
