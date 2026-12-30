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
QByteArray graphicsConfigBytes(int liveScale, const QByteArray& perfOverlay = QByteArray(),
                               bool includePerfOverlay = true) {
    QByteArray data = configBytes(QString());
    data += "\n[Graphics]\n; keep graphics comment\nlive_scale=" + QByteArray::number(liveScale) + "\n";
    if (includePerfOverlay) data += "perf_overlay=" + perfOverlay + "\n";
    data += "unknown_graphics=preserve\n\n[Launcher]\nwindow_width=1111\nwindow_height=777\n";
    return data;
}
QByteArray readConfigFile(const QString& root) {
    QFile file(GameConfig::configPath(root));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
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

    void perfOverlayDefaultsRoundTripsAndPreservesGraphics() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        GameConfig config;
        QString error;
        QVERIFY2(GameConfig::read(GameConfig::configPath(dir.path()), &config, &error), qPrintable(error));
        QCOMPARE(config.perfOverlay(), QString("simple"));

        QVERIFY(writeConfig(dir.path(), graphicsConfigBytes(2, "profiler")));
        QVERIFY2(GameConfig::read(GameConfig::configPath(dir.path()), &config, &error), qPrintable(error));
        QCOMPARE(config.perfOverlay(), QString("profiler"));
        QCOMPARE(config.liveScale(), 2);
        QVERIFY(config.rawBytes().contains("; keep graphics comment"));
        QVERIFY(config.rawBytes().contains("unknown_graphics=preserve"));
        QVERIFY2(config.writeVerified(GameConfig::configPath(dir.path()), dir.filePath("new.iso"), &error),
                 qPrintable(error));
        const QByteArray saved = readConfigFile(dir.path());
        QVERIFY(saved.contains("iso=new.iso"));
        QVERIFY(saved.contains("perf_overlay=profiler"));
        QVERIFY(saved.contains("live_scale=2"));
        QVERIFY(saved.contains("; keep graphics comment"));
        QVERIFY(saved.contains("unknown_graphics=preserve"));
        QVERIFY(saved.contains("window_width=1111"));
        QVERIFY(saved.contains("window_height=777"));
    }

    void missingInvalidPerfOverlayFallsBackToSimple() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        GameConfig config;
        QString error;
        QVERIFY(writeConfig(dir.path(), graphicsConfigBytes(2, QByteArray(), false)));
        QVERIFY2(GameConfig::read(GameConfig::configPath(dir.path()), &config, &error), qPrintable(error));
        QCOMPARE(config.perfOverlay(), QString("simple"));
        QCOMPARE(config.liveScale(), 2);

        for (const QByteArray& invalid : {QByteArray("turbo"), QByteArray("Simple"), QByteArray("")}) {
            QVERIFY(writeConfig(dir.path(), graphicsConfigBytes(2, invalid, true)));
            GameConfig loaded;
            QVERIFY2(GameConfig::read(GameConfig::configPath(dir.path()), &loaded, &error), qPrintable(error));
            QCOMPARE(loaded.perfOverlay(), QString("simple"));
            QCOMPARE(loaded.liveScale(), 2);
            QCOMPARE(loaded.bootElf(), QString("data/boot.elf"));
            QVERIFY(loaded.rawBytes().contains("; keep graphics comment"));
            QVERIFY(loaded.rawBytes().contains("unknown_graphics=preserve"));
            QVERIFY2(loaded.writeVerified(GameConfig::configPath(dir.path()), dir.filePath("verified.iso"), &error),
                     qPrintable(error));
            const QByteArray saved = readConfigFile(dir.path());
            QVERIFY(saved.contains("iso=verified.iso"));
            QVERIFY(saved.contains("perf_overlay=simple"));
            QVERIFY(saved.contains("live_scale=2"));
            QVERIFY(saved.contains("; keep graphics comment"));
            QVERIFY(saved.contains("unknown_graphics=preserve"));
            QVERIFY(saved.contains("window_width=1111"));
            QVERIFY(saved.contains("window_height=777"));
        }
    }
};

QTEST_GUILESS_MAIN(ConfigTest)
#include "config_test.moc"
