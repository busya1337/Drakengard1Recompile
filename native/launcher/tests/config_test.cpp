#include "GameConfig.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace launcher;
namespace {
QByteArray configBytes(const QString& gameDir) {
    return QString("[Config]\nversion=1\n\n[Firmware]\n"
                   "boot_elf=data/boot.elf\niso=old.iso\nboot_plan=data/boot-plan.bin\n"
                   "boot_plan_sha256=%1\nhardware_state=data/hardware-state.bin\n"
                   "hardware_state_sha256=%2\nbios=oldbios\nbios_sha256=%3\nmec=oldmec\n"
                   "mec_sha256=%4\n\n[Input]\nversion=1\nactive=default\n\n"
                   "[Input.profile.default]\ndevice=0\n\n[Audio]\nvolume=5\nlast_volume=5\n"
                   "\n[Debug]\n; keep this comment\nunknown=preserve\n")
        .arg(QString(64, 'a'), QString(64, 'b'), QString(64, 'c'), QString(64, 'd'))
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
        QVERIFY(!config.rawBytes().isEmpty());

        const QByteArray original = configBytes(dir.path());
        QVERIFY(writeConfig(dir.path(), original));
        QVERIFY(GameConfig::read(GameConfig::configPath(dir.path()), &config, &error));
        QVERIFY(config.writeVerified(GameConfig::configPath(dir.path()), dir.filePath("new.iso"),
                                     dir.filePath("newbios"), QString(64, 'e'),
                                     dir.filePath("newmec"), QString(64, 'f'), &error));
        QFile file(GameConfig::configPath(dir.path()));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto saved = file.readAll();
        QVERIFY(saved.contains("; keep this comment"));
        QVERIFY(saved.contains("unknown=preserve"));
        QVERIFY(saved.contains("iso=new.iso"));
        QVERIFY(saved.contains("bios=newbios"));
        QVERIFY(saved.contains("bios_sha256=" + QByteArray(64, 'e')));
        QVERIFY(saved.contains("mec=newmec"));
        QCOMPARE(config.bootElf(), QString("data/boot.elf"));
        QCOMPARE(config.bootPlanHash(), QString(64, 'a'));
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
        QVERIFY(!config.writeVerified(GameConfig::configPath(good.path()), "bad\ninjection",
                                      "bios", QString(64, 'e'), "mec", QString(64, 'f'), &error));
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
        QVERIFY(!config.writeVerified(GameConfig::configPath(dir.path()), "iso", "bios",
                                      QString(64, 'e'), "mec", QString(64, 'f'), &error));
        QVERIFY(error.contains("changed") || error.contains("changed", Qt::CaseInsensitive));
    }

    void windowsPathFormatting() {
        QCOMPARE(GameConfig::formatPath("C:/game", "D:/disc/a.iso"), QString("D:/disc/a.iso"));
        QCOMPARE(GameConfig::formatPath("C:/game", "C:/game/data/a"), QString("data/a"));
    }
};

QTEST_GUILESS_MAIN(ConfigTest)
#include "config_test.moc"
