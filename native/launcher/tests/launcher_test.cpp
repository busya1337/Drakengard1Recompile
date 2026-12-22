#include "Launcher.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace launcher;

class LauncherTest : public QObject {
    Q_OBJECT
private slots:
    void plans() {
        QTemporaryDir dir;
        for (const char* name : {"Drakengard.exe", "Drakengard"}) {
            QFile file(dir.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.close();
        }
        const auto windows = buildLaunchPlan(Platform::Windows, dir.path(),
                                              [](const QString&) { return QString(); });
        QVERIFY(windows.error.isEmpty());
        QVERIFY(windows.args.isEmpty());
        const auto native = buildLaunchPlan(Platform::Linux, dir.path(),
                                             [](const QString&) { return QString("1"); });
        QVERIFY(native.error.isEmpty());
        QVERIFY(native.nativeUnverified);
        const auto missing = buildLaunchPlan(Platform::Windows, dir.filePath("absent"),
                                              [](const QString&) { return QString(); });
        QVERIFY(!missing.error.isEmpty());
    }

    void exitCode() {
        if (!QFileInfo("/bin/sh").isExecutable()) QSKIP("requires /bin/sh");
        Launcher launcher;
        VerificationResult verification;
        verification.ready = true;
        LaunchPlan plan{"/bin/sh", {"-c", "exit 3"}, QDir::tempPath(), {}};
        QSignalSpy finished(&launcher, &Launcher::finished);
        QVERIFY(launcher.start(plan, verification));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 5000);
        QCOMPARE(finished.takeFirst()[0].toInt(), 3);
    }
};

QTEST_GUILESS_MAIN(LauncherTest)
#include "launcher_test.moc"
