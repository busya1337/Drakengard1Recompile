#include "LauncherController.h"
#include "Logging.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QFile>
#include <QQuickStyle>
#include <filesystem>

namespace {
bool writeFile(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
}
class DebugLogTest : public QObject {
    Q_OBJECT
    QByteArray oldDebugTab;
    bool hadDebugTab = false;
private slots:
    void initTestCase() {
        hadDebugTab = qEnvironmentVariableIsSet("DRAKENGARD_DEBUG_TAB");
        oldDebugTab = qgetenv("DRAKENGARD_DEBUG_TAB");
    }
    void cleanup() {
        if (hadDebugTab) qputenv("DRAKENGARD_DEBUG_TAB", oldDebugTab);
        else qunsetenv("DRAKENGARD_DEBUG_TAB");
    }
    void loggingTailAndRotation() {
        QTemporaryDir temp;
        const auto path = temp.filePath("logs/test.log");
        launcher::appendLog(path, "abc");
        launcher::appendLog(path, "def");
        QCOMPARE(launcher::readLogTail(path, 4), QByteArray("cdef"));
        launcher::appendLog(path, QByteArray(20, 'x'), 12);
        QVERIFY(QFileInfo(path).size() <= 12);
        QCOMPARE(launcher::readLogTail(path, 12).size(), 12);
    }
    void loggingFollowsSymlinkFileAndRotatesTarget() {
        QTemporaryDir temp;
        const QString victim = temp.filePath("victim");
        const QString log = temp.filePath("logs/launcher.log");
        QVERIFY(writeFile(victim, "keep me"));
        QDir().mkpath(QFileInfo(log).absolutePath());
        std::error_code error;
        std::filesystem::create_symlink(std::filesystem::path(victim.toStdString()),
                                        std::filesystem::path(log.toStdString()), error);
        if (error) QSKIP("Symlinks are unavailable on this system");
        launcher::appendLog(log, "123456");
        QCOMPARE(launcher::readLogTail(log, 100), QByteArray("keep me123456"));
        launcher::appendLog(log, "abcdefghijklmnop", 12);
        QVERIFY(QFileInfo(log).isSymLink());
        QVERIFY(QFileInfo(victim).size() <= 12);
        QVERIFY(launcher::readLogTail(log, 12).endsWith("efghijklmnop"));
        QFile file(victim);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), launcher::readLogTail(log, 12));
    }
    void loggingFollowsSymlinkDirectory() {
        QTemporaryDir temp;
        const QString real = temp.filePath("real-logs");
        const QString linked = temp.filePath("logs");
        QVERIFY(QDir().mkpath(real));
        std::error_code error;
        std::filesystem::create_directory_symlink(std::filesystem::path(real.toStdString()),
                                                  std::filesystem::path(linked.toStdString()), error);
        if (error) QSKIP("Directory symlinks are unavailable on this system");
        const QString log = linked + "/launcher.log";
        launcher::appendLog(log, "before");
        QCOMPARE(launcher::readLogTail(log, 100), QByteArray("before"));
        launcher::appendLog(log, QByteArray(20, 'x'), 12);
        QVERIFY(QFileInfo(linked).isSymLink());
        QVERIFY(QFileInfo(real + "/launcher.log").size() <= 12);
        QCOMPARE(launcher::readLogTail(log, 12).size(), 12);
    }
    void debugVisibilityAndQml() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        qunsetenv("DRAKENGARD_DEBUG_TAB");
        launcher::LauncherController controller(temp.path(), {});
#if defined(DRAKENGARD_CANARY_BUILD) || defined(DRAKENGARD_DEBUG_BUILD)
        QVERIFY(controller.debugTabVisible());
#else
        QVERIFY(!controller.debugTabVisible());
#endif
        qputenv("DRAKENGARD_DEBUG_TAB", "0");
        QVERIFY(!controller.debugTabVisible());
        qputenv("DRAKENGARD_DEBUG_TAB", "1");
        QVERIFY(controller.debugTabVisible());
        QVERIFY(writeFile(temp.filePath("logs/game.log"), "game output"));
        launcher::appendLog(temp.filePath("logs/launcher.log"), "launcher output\n");
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("controller", &controller);
        engine.load(QUrl::fromLocalFile(QStringLiteral(QML_SOURCE_DIR "/Main.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        QObject* root = engine.rootObjects().first();
        QVERIFY(root->property("pages").toStringList().contains("Debug"));
        root->setProperty("currentPage", "Debug");
        QVERIFY(QMetaObject::invokeMethod(root, "refreshDebugLog"));
        auto* view = root->findChild<QObject*>("debugLogView");
        QVERIFY(view);
        QVERIFY(view->property("text").toString().contains("launcher output"));
        QVERIFY(view->property("text").toString().contains("game output"));
    }
    void launcherCapturesMergedOutput() {
        launcher::Launcher process;
        launcher::LaunchPlan plan;
        plan.workingDirectory = QDir::tempPath();
#ifdef Q_OS_WIN
        plan.program = "cmd.exe"; plan.args = {"/c", "echo launcher-test"};
#else
        plan.program = "/bin/sh"; plan.args = {"-c", "printf launcher-test; printf game-error >&2"};
#endif
        launcher::VerificationResult ready; ready.ready = true;
        QByteArray output;
        connect(&process, &launcher::Launcher::outputReceived, this, [&output](const QByteArray& b) { output += b; });
        QSignalSpy finished(&process, &launcher::Launcher::finished);
        QVERIFY(process.start(plan, ready));
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY(output.contains("launcher-test"));
#ifndef Q_OS_WIN
        QVERIFY(output.contains("game-error"));
#endif
    }
    void controllerWritesLifecycleLogs() {
        QTemporaryDir temp;
        launcher::LauncherController controller(temp.path(), {});
        QVERIFY(controller.debugLog().contains("Launcher started"));
        launcher::appendLog(temp.filePath("logs/game.log"), "game output");
        QVERIFY(controller.debugLog().contains("game output"));
    }
};
QTEST_MAIN(DebugLogTest)
#include "debug_log_test.moc"
