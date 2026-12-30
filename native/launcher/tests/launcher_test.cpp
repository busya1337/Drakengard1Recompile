#include "Launcher.h"

#include <QFile>
#include <QFileInfo>
#include <QDir>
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
                                             [](const QString&) { return QString(); });
        QVERIFY(native.error.isEmpty());
        QCOMPARE(native.program, QFileInfo(dir.filePath("Drakengard")).absoluteFilePath());
        QVERIFY(native.args.isEmpty());
        QVERIFY(!native.nativeUnverified);
        const auto missingNative = buildLaunchPlan(Platform::Linux, dir.filePath("absent"),
                                                    [](const QString&) { return QString(); });
        QCOMPARE(missingNative.error, "Game executable is missing: " + QFileInfo(dir.filePath("absent/Drakengard")).absoluteFilePath());
        const auto missing = buildLaunchPlan(Platform::Windows, dir.filePath("absent"),
                                              [](const QString&) { return QString(); });
        QVERIFY(!missing.error.isEmpty());
    }

#if !defined(Q_OS_WIN)
    void explicitWineMode() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile game(dir.filePath("Drakengard.exe"));
        QVERIFY(game.open(QIODevice::WriteOnly));
        game.close();
        const QString bin = dir.filePath("bin");
        QVERIFY(QDir().mkpath(bin));
        QFile wine(QDir(bin).filePath("wine"));
        QVERIFY(wine.open(QIODevice::WriteOnly));
        wine.close();
        QVERIFY(QFile::setPermissions(wine.fileName(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        const QByteArray oldPath = qgetenv("PATH");
        const bool hadPath = qEnvironmentVariableIsSet("PATH");
        qputenv("PATH", QFile::encodeName(bin));
        const auto plan = buildLaunchPlan(Platform::Linux, dir.path(),
            [](const QString& name) { return name == "DRAKENGARD_LAUNCHER_WINE" ? QString("1") : QString(); });
        if (hadPath) qputenv("PATH", oldPath); else qunsetenv("PATH");
        QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
        QCOMPARE(plan.program, QFileInfo(wine.fileName()).absoluteFilePath());
        QCOMPARE(plan.args, QStringList{QFileInfo(game.fileName()).absoluteFilePath()});
    }
#endif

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

    void childEnvironmentOverridesAndUnsets() {
        if (!QFileInfo("/bin/sh").isExecutable()) QSKIP("requires /bin/sh");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString output = dir.filePath("environment.txt");
        Launcher launcher;
        VerificationResult verification;
        verification.ready = true;
        LaunchPlan plan{"/bin/sh", {"-c", "printf '%s' \"$DRAKENGARD_MEMORY_CARD\" > \"$1\"", "sh", output}, dir.path(), {}};
        plan.environment.insert("DRAKENGARD_MEMORY_CARD", "saves/Slot2.ps2");
        QSignalSpy finished(&launcher, &Launcher::finished);
        QVERIFY(launcher.start(plan, verification));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 5000);
        QFile result(output);
        QVERIFY(result.open(QIODevice::ReadOnly));
        QCOMPARE(result.readAll(), QByteArray("saves/Slot2.ps2"));
        result.close();

        QVERIFY(QFile::remove(output));
        plan.environment.clear();
        plan.unsetEnvironment = {"DRAKENGARD_MEMORY_CARD"};
        qputenv("DRAKENGARD_MEMORY_CARD", "stale-value");
        finished.clear();
        QVERIFY(launcher.start(plan, verification));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 5000);
        qunsetenv("DRAKENGARD_MEMORY_CARD");
        QVERIFY(result.open(QIODevice::ReadOnly));
        QCOMPARE(result.readAll(), QByteArray());
    }
};

QTEST_GUILESS_MAIN(LauncherTest)
#include "launcher_test.moc"
