#include "GameConfig.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace launcher;
namespace {
QByteArray configBytes(const QByteArray& ending, bool finalEnding = true, bool extra = false) {
    QByteArray bytes = "data/boot.elf" + ending + "old.iso" + ending +
        "data/boot-plan.bin" + ending + QByteArray(64, 'a') + ending +
        "data/hardware-state.bin" + ending + QByteArray(64, 'b') + ending +
        "oldbios" + ending + QByteArray(64, 'c') + ending + "oldmec" + ending +
        QByteArray(64, 'd');
    if (extra) bytes += ending + "trailing\r\ncontent";
    else if (finalEnding) bytes += ending;
    return bytes;
}
}

class ConfigTest : public QObject {
    Q_OBJECT
private slots:
    void preservesExactEndings() {
        const QList<QByteArray> cases = {
            configBytes("\n"),
            configBytes("\r\n"),
            configBytes("\n", false, true),
            QByteArray("data/boot.elf\r\nold.iso\ndata/boot-plan.bin\r\n") +
             QByteArray(64, 'a') + "\n" + "data/hardware-state.bin\r\n" +
             QByteArray(64, 'b') + "\noldbios\r\n" + QByteArray(64, 'c') +
             "\noldmec\r\n" + QByteArray(64, 'd')
        };
        for (const auto& test : cases) {
            QTemporaryDir dir;
            const QString path = dir.filePath("Drakengard.ini");
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            const QByteArray original = test;
            QCOMPARE(file.write(original), original.size());
            file.close();
            GameConfig config;
            QString error;
            QVERIFY2(GameConfig::read(path, &config, &error), qPrintable(error));
            QVERIFY2(config.writeVerified(path, dir.filePath("new.iso"), dir.filePath("newbios"),
                                           QString(64, 'e'), dir.filePath("newmec"),
                                           QString(64, 'f'), &error), qPrintable(error));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QByteArray expected = original;
            expected.replace("old.iso", "new.iso");
            expected.replace("oldbios", "newbios");
            expected.replace("oldmec", "newmec");
            expected.replace(QByteArray(64, 'c'), QByteArray(64, 'e'));
            expected.replace(QByteArray(64, 'd'), QByteArray(64, 'f'));
            QCOMPARE(file.readAll(), expected);
        }
    }

    void malformedAndInvalidPath() {
        QTemporaryDir dir;
        const QString path = dir.filePath("Drakengard.ini");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("too short");
        file.close();
        GameConfig config;
        QString error;
        QVERIFY(!GameConfig::read(path, &config, &error));
        QFile::remove(path);
        const auto bytes = configBytes("\n");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(bytes);
        file.close();
        QVERIFY(GameConfig::read(path, &config, &error));
        QVERIFY(!config.writeVerified(path, "bad\ninjection", "bios", QString(64, 'e'),
                                      "mec", QString(64, 'f'), &error));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), bytes);
    }

    void saveSafety() {
        QTemporaryDir dir;
        GameConfig config;
        QString error;
        QVERIFY(!config.writeVerified(dir.filePath("missing"), "iso", "bios", QString(64, 'e'),
                                      "mec", QString(64, 'f'), &error));
        const QString path = dir.filePath("Drakengard.ini");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto original = configBytes("\n");
        file.write(original);
        file.close();
        QVERIFY(GameConfig::read(path, &config, &error));
        QVERIFY(QFile::remove(path));
        QVERIFY(!config.writeVerified(path, "iso", "bios", QString(64, 'e'), "mec",
                                      QString(64, 'f'), &error));
        QVERIFY(!QFileInfo::exists(path));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(original);
        file.close();
        QVERIFY(GameConfig::read(path, &config, &error));
        QVERIFY(file.open(QIODevice::Append));
        file.write("external");
        file.close();
        QVERIFY(!config.writeVerified(path, "iso", "bios", QString(64, 'e'), "mec",
                                      QString(64, 'f'), &error));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), original + "external");
    }

    void windowsPathFormatting() {
        QCOMPARE(GameConfig::formatPath("C:/game", "D:/disc/a.iso"), QString("D:/disc/a.iso"));
        QCOMPARE(GameConfig::formatPath("C:/game", "C:/game/data/a"), QString("data/a"));
    }
};

QTEST_GUILESS_MAIN(ConfigTest)
#include "config_test.moc"
