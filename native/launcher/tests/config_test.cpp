#include "GameConfig.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace launcher;
namespace {
QByteArray configBytes(const QString& gameDir) {
    return QString("[Config]\nversion=1\n\n[Firmware]\n"
                   "boot_elf=data/boot.elf\niso=old.iso\n\n[Input]\nversion=1\nactive=default\n\n"
                   "[Input.profile.default]\ndevice=0\n\n[Audio]\nvolume=5\nlast_volume=5\n"
                   "\n[Mouse]\nsensitivity=0.125\ninvert_x=1\ninvert_y=0\ncenter_rate=0.25\n"
                   "\n[Debug]\n; keep this comment\ntest_menu=1\nunknown=preserve\n")
         .toUtf8();
}
bool writeConfig(const QString& root, const QByteArray& data) {
    QDir().mkpath(root + "/config");
    QFile file(GameConfig::configPath(root));
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}
}

class ConfigTest : public QObject {
    Q_OBJECT
private slots:
    void createsFallbackAndPreservesUnknownIniData() {
        QTemporaryDir dir;
        GameConfig config;
        QString error;
        QVERIFY2(GameConfig::read(GameConfig::configPath(dir.path()), &config, &error), qPrintable(error));
        QVERIFY(QFileInfo::exists(GameConfig::configPath(dir.path())));
        QCOMPARE(config.iso(), QString("game.iso"));
        QVERIFY(qAbs(config.mouseSensitivity() - 0.003) < 1e-6);
        QVERIFY(!config.mouseInvertX());
        QVERIFY(qAbs(config.mouseCenterRate() - 0.01) < 1e-6);
        QVERIFY(!config.testMenuEnabled());
        QCOMPARE(config.gameWidth(), 0);
        QCOMPARE(config.gameHeight(), 0);
        QCOMPARE(config.aspect(), QString("16:9"));
        QCOMPARE(config.gpuScale(), 1);
        QVERIFY(!config.rawBytes().isEmpty());

        const QByteArray original = configBytes(dir.path());
        QVERIFY(writeConfig(dir.path(), original));
        QVERIFY(GameConfig::read(GameConfig::configPath(dir.path()), &config, &error));
        QVERIFY(qAbs(config.mouseSensitivity() - 0.125) < 1e-6);
        QVERIFY(config.mouseInvertX());
        QVERIFY(!config.mouseInvertY());
        QVERIFY(qAbs(config.mouseCenterRate() - 0.25) < 1e-6);
        QVERIFY(config.testMenuEnabled());
        QVERIFY(config.writeVerified(GameConfig::configPath(dir.path()), dir.filePath("new.iso"), &error));
        QFile file(GameConfig::configPath(dir.path()));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto saved = file.readAll();
        QVERIFY(saved.contains("; keep this comment"));
        QVERIFY(saved.contains("unknown=preserve"));
        QVERIFY(saved.contains("iso=new.iso"));
        QVERIFY(saved.contains("sensitivity=0.125"));
        QVERIFY(saved.contains("invert_x=1"));
        QVERIFY(saved.contains("invert_y=0"));
        QVERIFY(saved.contains("center_rate=0.25"));
        QVERIFY(saved.contains("test_menu=1"));
        QCOMPARE(config.bootElf(), QString("data/boot.elf"));
    }

    void rejectsMalformedExistingAndUnsafeUpdates() {
        QTemporaryDir dir;
        const QByteArray malformed = "[Config]\nversion=99\n";
        QVERIFY(writeConfig(dir.path(), malformed));
        GameConfig config;
        QString error;
        QVERIFY(!GameConfig::read(GameConfig::configPath(dir.path()), &config, &error));
        QFile file(GameConfig::configPath(dir.path()));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), malformed);

        QTemporaryDir good;
        QVERIFY(writeConfig(good.path(), configBytes(good.path())));
        QVERIFY(GameConfig::read(GameConfig::configPath(good.path()), &config, &error));
        const QByteArray bytes = config.rawBytes();
        QVERIFY(!config.writeVerified(GameConfig::configPath(good.path()), "bad\ninjection", &error));
        QFile unchanged(GameConfig::configPath(good.path()));
        QVERIFY(unchanged.open(QIODevice::ReadOnly));
        QCOMPARE(unchanged.readAll(), bytes);
    }

    void gameWindowSizeRoundtripPreservesGraphicsAndLauncherSettings() {
        QTemporaryDir dir;
        const QByteArray graphicsConfig =
            "[Config]\nversion=1\n\n[Firmware]\nboot_elf=data/boot.elf\niso=old.iso\n\n"
            "[Graphics]\n; keep graphics comment\nlive_scale=2\ngame_width=1600\ngame_height=900\n"
            "aspect=4:3\ngpu_scale=2\nunknown_graphics=preserve\n\n"
            "[Launcher]\nwindow_width=1111\nwindow_height=777\n";
        QVERIFY(writeConfig(dir.path(), graphicsConfig));
        GameConfig config;
        QString error;
        QVERIFY2(GameConfig::read(GameConfig::configPath(dir.path()), &config, &error), qPrintable(error));
        QCOMPARE(config.gameWidth(), 1600);
        QCOMPARE(config.gameHeight(), 900);
        QCOMPARE(config.aspect(), QString("4:3"));
        QCOMPARE(config.gpuScale(), 2);
        QCOMPARE(config.liveScale(), 2);
        QCOMPARE(config.windowWidth(), 1111);
        QCOMPARE(config.windowHeight(), 777);
        QVERIFY(config.writeVerified(GameConfig::configPath(dir.path()), dir.filePath("new.iso"), &error));
        QFile file(GameConfig::configPath(dir.path()));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto saved = file.readAll();
        QVERIFY(saved.contains("game_width=1600"));
        QVERIFY(saved.contains("game_height=900"));
        QVERIFY(saved.contains("aspect=4:3"));
        QVERIFY(saved.contains("gpu_scale=2"));
        QVERIFY(saved.contains("live_scale=2"));
        QVERIFY(saved.contains("; keep graphics comment"));
        QVERIFY(saved.contains("unknown_graphics=preserve"));
        QVERIFY(saved.contains("window_width=1111"));
        QVERIFY(saved.contains("window_height=777"));
        QVERIFY(saved.contains("iso=new.iso"));
    }

    void missingOrInvalidAspectAndGpuScaleFallBackToDefaults() {
        {
            QTemporaryDir dir;
            const QByteArray oldConfig =
                "[Config]\nversion=1\n\n[Firmware]\nboot_elf=data/boot.elf\niso=old.iso\n\n"
                "[Graphics]\nlive_scale=2\ngame_width=1600\ngame_height=900\n";
            QVERIFY(writeConfig(dir.path(), oldConfig));
            GameConfig config;
            QString error;
            QVERIFY2(GameConfig::read(GameConfig::configPath(dir.path()), &config, &error), qPrintable(error));
            QCOMPARE(config.aspect(), QString("16:9"));
            QCOMPARE(config.gpuScale(), 1);
            QCOMPARE(config.gameWidth(), 1600);
            QCOMPARE(config.gameHeight(), 900);
            QCOMPARE(config.liveScale(), 2);
        }
        {
            QTemporaryDir dir;
            const QByteArray invalidConfig =
                "[Config]\nversion=1\n\n[Firmware]\nboot_elf=data/boot.elf\niso=old.iso\n\n"
                "[Graphics]\n; keep graphics comment\nlive_scale=2\naspect=16:10\ngpu_scale=3\n"
                "unknown_graphics=preserve\n";
            QVERIFY(writeConfig(dir.path(), invalidConfig));
            GameConfig config;
            QString error;
            QVERIFY2(GameConfig::read(GameConfig::configPath(dir.path()), &config, &error), qPrintable(error));
            QCOMPARE(config.aspect(), QString("16:9"));
            QCOMPARE(config.gpuScale(), 1);
            QCOMPARE(config.liveScale(), 2);
        }
    }

    void partialOrInvalidGameWindowSizeFallsBackToAuto() {
        const QList<QByteArray> pairs{
            QByteArray("game_width=1280\n"),
            QByteArray("game_width=1280\ngame_height=0\n"),
            QByteArray("game_width=1280\ngame_height=0x2D0\n"),
            QByteArray("game_width=16385\ngame_height=720\n")
        };
        for (const auto& pair : pairs) {
            QTemporaryDir dir;
            QVERIFY(dir.isValid());
            const QByteArray data =
                "[Config]\nversion=1\n\n[Firmware]\nboot_elf=data/boot.elf\niso=old.iso\n\n"
                "[Graphics]\nlive_scale=2\n" + pair +
                "\n[Launcher]\nwindow_width=1111\nwindow_height=777\n";
            QVERIFY(writeConfig(dir.path(), data));
            GameConfig config;
            QString error;
            QVERIFY2(GameConfig::read(GameConfig::configPath(dir.path()), &config, &error), qPrintable(error));
            QCOMPARE(config.gameWidth(), 0);
            QCOMPARE(config.gameHeight(), 0);
            QCOMPARE(config.liveScale(), 2);
            QCOMPARE(config.windowWidth(), 1111);
            QCOMPARE(config.windowHeight(), 777);
        }
    }

    void refusesMissingOrExternallyChangedWrite() {
        QTemporaryDir dir;
        QVERIFY(writeConfig(dir.path(), configBytes(dir.path())));
        GameConfig config;
        QString error;
        QVERIFY(GameConfig::read(GameConfig::configPath(dir.path()), &config, &error));
        QFile file(GameConfig::configPath(dir.path()));
        QVERIFY(file.open(QIODevice::Append));
        file.write("; external\n");
        file.close();
        QVERIFY(!config.writeVerified(GameConfig::configPath(dir.path()), "iso", &error));
        QVERIFY(error.contains("changed") || error.contains("changed", Qt::CaseInsensitive));
    }

    void windowsPathFormatting() {
        QCOMPARE(GameConfig::formatPath("C:/game", "D:/disc/a.iso"), QString("D:/disc/a.iso"));
        QCOMPARE(GameConfig::formatPath("C:/game", "C:/game/data/a"), QString("data/a"));
    }
};

QTEST_GUILESS_MAIN(ConfigTest)
#include "config_test.moc"
