#include "../SaveManager.h"
#include "save_fixture.h"

#include "../Ps2MemoryCard.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

using namespace launcher;

class SaveManagerTest final : public QObject {
    Q_OBJECT
private:
    static QByteArray contents(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    }

    static bool writeBytes(const QString& path, const QByteArray& bytes)
    {
        QFile file(path);
        return file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
               file.write(bytes) == bytes.size();
    }

private slots:
    void missingAndBestSave()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        SaveManager missing(temp.filePath("not-created"));
        QVERIFY(QDir::isAbsolutePath(missing.directory()));
        QCOMPARE(SaveManager::slotFileName(0), QString{});
        QCOMPARE(SaveManager::slotFileName(1), QStringLiteral("slot01.dat"));
        QCOMPARE(SaveManager::slotFileName(7), QStringLiteral("slot07.dat"));
        QCOMPARE(SaveManager::slotFileName(100), QStringLiteral("slot100.dat"));
        QVERIFY(missing.listSlots().isEmpty());
        QVERIFY(!missing.slot(1).exists);
        QCOMPARE(missing.slot(1).fileName, QStringLiteral("slot01.dat"));
        QVERIFY(missing.slot(0).path.isEmpty());
        QVERIFY(!missing.slot(0).error.isEmpty());
        const auto empty = missing.bestSave();
        QVERIFY(!empty.found);
        QVERIFY(empty.error.isEmpty());

        const QString dir = temp.filePath("saves");
        QVERIFY(QDir().mkpath(dir));
        QVERIFY(launcher_test::writeTestSlotFile(dir + "/slot01.dat",
                                                  launcher_test::testGameSaveBlob()));
        QVERIFY(launcher_test::writeTestSlotFile(dir + "/slot12.dat",
                                                  launcher_test::testGameSaveBlobLonger()));
        QVERIFY(launcher_test::writeTestSlotFile(dir + "/slot100.dat", QByteArray("broken")));
        QVERIFY(launcher_test::writeTestSlotFile(dir + "/slot1.dat",
                                                  launcher_test::testGameSaveBlob()));
        QVERIFY(launcher_test::writeTestSlotFile(dir + "/slot001.dat",
                                                  launcher_test::testGameSaveBlob()));
        SaveManager manager(dir);
        const auto list = manager.listSlots();
        QCOMPARE(list.size(), 3);
        QCOMPARE(list[0].slot, 1);
        QCOMPARE(list[1].slot, 12);
        QCOMPARE(list[2].slot, 100);
        QVERIFY(list[0].valid);
        QVERIFY(list[1].valid);
        const auto parsed01 = SaveDataParser::parseSlotFile(manager.slotPath(1));
        const auto parsed12 = SaveDataParser::parseSlotFile(manager.slotPath(12));
        QCOMPARE(list[0].storyGroup, parsed01.storyGroup);
        QCOMPARE(list[0].storySlot, parsed01.storySlot);
        QCOMPARE(list[0].characterExp, parsed01.characterExp);
        QCOMPARE(list[0].characterLevel, parsed01.characterLevel);
        QCOMPARE(list[0].dragonExp, parsed01.dragonExp);
        QCOMPARE(list[0].dragonLevel, parsed01.dragonLevel);
        QCOMPARE(list[0].weaponCount, parsed01.weaponCount);
        QCOMPARE(list[1].storyGroup, parsed12.storyGroup);
        QCOMPARE(list[1].storySlot, parsed12.storySlot);
        QCOMPARE(list[1].characterExp, parsed12.characterExp);
        QCOMPARE(list[1].characterLevel, parsed12.characterLevel);
        QCOMPARE(list[1].dragonExp, parsed12.dragonExp);
        QCOMPARE(list[1].dragonLevel, parsed12.dragonLevel);
        QCOMPARE(list[1].weaponCount, parsed12.weaponCount);
        QVERIFY(list[2].exists);
        QVERIFY(!list[2].valid);
        QVERIFY(!manager.slot(7).exists);
        const auto best = manager.bestSave();
        QVERIFY(best.found);
        QVERIFY(best.valid);
        QCOMPARE(best.playTimeSeconds, 7325u);
        QCOMPARE(best.playTimeFraction, 0.5);
    }

    void importAndValidation()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString dir = temp.filePath("saves");
        const QString image = temp.filePath("source.ps2");
        const QByteArray game = launcher_test::testGameSaveBlob();
        const QByteArray system = launcher_test::testSystemSaveBlob();
        QVERIFY(launcher_test::writeTestSlotFile(dir + "/slot01.dat",
                                                  launcher_test::testGameSaveBlobLonger()));
        QVERIFY(launcher_test::writeTestSlotFile(dir + "/system.dat", QByteArray("old-system")));
        QVERIFY(launcher_test::writeTestPs2Card(image, game, system));
        SaveManager manager(dir);

        auto result = manager.importPs2Image(image, 7);
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.slot, 7);
        QVERIFY(result.systemImported);
        QCOMPARE(contents(manager.slotPath(7)), game);
        QCOMPARE(contents(manager.systemPath()), system);
        QCOMPARE(contents(manager.slotPath(1)), launcher_test::testGameSaveBlobLonger());
        QCOMPARE(manager.bestSave().playTimeSeconds, 7325u);
        QVERIFY(!SaveManager::isSlotInUse(manager.slotPath(7)));
        const QByteArray importedSlot = contents(manager.slotPath(7));
        QVERIFY(!manager.importPs2Image(image, 7).ok);
        QCOMPARE(contents(manager.slotPath(7)), importedSlot);
        QVERIFY(manager.importPs2Image(image, 7, true).ok);
        QCOMPARE(contents(manager.slotPath(7)), game);
        QVERIFY(manager.importPs2Image(image, 100).ok);
        QCOMPARE(contents(manager.slotPath(100)), game);

        const QByteArray oldSlot = contents(manager.slotPath(7));
        const QByteArray oldSystem = contents(manager.systemPath());
        const QString badGameImage = temp.filePath("bad-game.ps2");
        QByteArray badGameCard = launcher_test::makeTestPs2Card(game, system);
        badGameCard[45 * 1056] ^= 0x7f;
        QVERIFY(writeBytes(badGameImage, badGameCard));
        QVERIFY(!manager.importPs2Image(badGameImage, 7, true).ok);
        QCOMPARE(contents(manager.slotPath(7)), oldSlot);
        QCOMPARE(contents(manager.systemPath()), oldSystem);

        const QString badSystemImage = temp.filePath("bad-system.ps2");
        QByteArray badSystemCard = launcher_test::makeTestPs2Card(game, system);
        badSystemCard[47 * 1056] ^= 0x7f;
        QVERIFY(writeBytes(badSystemImage, badSystemCard));
        QVERIFY(!manager.importPs2Image(badSystemImage, 7, true).ok);
        QCOMPARE(contents(manager.slotPath(7)), oldSlot);
        QVERIFY(!manager.importPs2Image(temp.filePath("missing.ps2"), 7, true).ok);
        QVERIFY(!manager.importPs2Image(image, 0).ok);

        const QString noSystemImage = temp.filePath("no-system.ps2");
        QVERIFY(launcher_test::writeTestPs2Card(noSystemImage, game, {}));
        result = manager.importPs2Image(noSystemImage, 7, true);
        QVERIFY(result.ok);
        QVERIFY(!result.systemImported);
        QVERIFY(!result.warning.isEmpty());
        QCOMPARE(contents(manager.systemPath()), oldSystem);
    }

    void symlinksAndLock()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString dir = temp.filePath("saves");
        QVERIFY(QDir().mkpath(dir));
        const QString image = temp.filePath("source.ps2");
        QVERIFY(launcher_test::writeTestPs2Card(image, launcher_test::testGameSaveBlob(),
                                                 launcher_test::testSystemSaveBlob()));
        SaveManager manager(dir);
#ifndef _WIN32
        const QString target = temp.filePath("target");
        QVERIFY(writeBytes(target, launcher_test::testGameSaveBlob()));
        QVERIFY(QFile::link(target, manager.slotPath(1)));
        QVERIFY(!manager.slot(1).valid);
        QVERIFY(!manager.importPs2Image(image, 1).ok);
        QFile::remove(manager.slotPath(1));
        QVERIFY(QFile::link(target, manager.systemPath()));
        QVERIFY(!manager.importPs2Image(image, 1).ok);
        QFile::remove(manager.systemPath());

        const QString lockPath = manager.slotPath(100) + ".drakengard.lock";
        const QByteArray native = QFile::encodeName(lockPath);
        const int fd = ::open(native.constData(), O_CREAT | O_RDWR, 0600);
        QVERIFY(fd >= 0);
        QVERIFY(::flock(fd, LOCK_EX | LOCK_NB) == 0);
        QVERIFY(!manager.importPs2Image(image, 100).ok);
        ::flock(fd, LOCK_UN);
        ::close(fd);
        QVERIFY(!SaveManager::isSlotInUse(manager.slotPath(100)));
        QFile::remove(lockPath);
#endif
    }

    void importRollsBackWhenSystemTargetIsDirectory()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString dir = temp.filePath("saves");
        QVERIFY(QDir().mkpath(dir));
        SaveManager manager(dir);
        const QString image = temp.filePath("source.ps2");
        const QByteArray game = launcher_test::testGameSaveBlob();
        const QByteArray system = launcher_test::testSystemSaveBlob();
        QVERIFY(launcher_test::writeTestPs2Card(image, game, system));
        QVERIFY(QDir().mkdir(manager.systemPath()));

        auto result = manager.importPs2Image(image, 8);
        QVERIFY(!result.ok);
        QVERIFY(!result.error.isEmpty());
        QVERIFY(!manager.slot(8).exists);
        QVERIFY(QFileInfo(manager.systemPath()).isDir());
        QVERIFY(!SaveManager::isSlotInUse(manager.slotPath(8)));

        const QByteArray original = launcher_test::testGameSaveBlobLonger();
        QVERIFY(launcher_test::writeTestSlotFile(manager.slotPath(12), original));
        result = manager.importPs2Image(image, 12, true);
        QVERIFY(!result.ok);
        QVERIFY(!result.error.isEmpty());
        QCOMPARE(contents(manager.slotPath(12)), original);
        QVERIFY(QFileInfo(manager.systemPath()).isDir());
        QVERIFY(!SaveManager::isSlotInUse(manager.slotPath(12)));

        QVERIFY(QDir(manager.systemPath()).removeRecursively());
        result = manager.importPs2Image(image, 8);
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(contents(manager.slotPath(8)), game);
        QCOMPARE(contents(manager.systemPath()), system);
    }

    void exportCases()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString dir = temp.filePath("saves");
        QVERIFY(QDir().mkpath(dir));
        SaveManager manager(dir);
        const QByteArray game = launcher_test::testGameSaveBlob();
        const QByteArray system = launcher_test::testSystemSaveBlob();
        QVERIFY(launcher_test::writeTestSlotFile(manager.slotPath(1), game));
        QVERIFY(launcher_test::writeTestSlotFile(manager.slotPath(12),
                                                  launcher_test::testGameSaveBlobLonger()));

        const QString noSystemOut = temp.filePath("out/no-system.ps2");
        auto result = manager.exportPs2Image(12, noSystemOut);
        QVERIFY2(result.ok, qPrintable(result.error));
        QVERIFY(!result.warning.isEmpty());
        auto extract = Ps2MemoryCard::readImage(noSystemOut);
        QVERIFY(extract.ok);
        QCOMPARE(extract.gameSave, launcher_test::testGameSaveBlobLonger());
        QVERIFY(!extract.hasSystem);
        QVERIFY(!manager.exportPs2Image(0, temp.filePath("bad.ps2")).ok);

        QVERIFY(launcher_test::writeTestSlotFile(manager.systemPath(), system));
        const QString out = temp.filePath("out/roundtrip.ps2");
        result = manager.exportPs2Image(12, out);
        QVERIFY2(result.ok, qPrintable(result.error));
        QVERIFY(!SaveManager::isSlotInUse(manager.slotPath(12)));
        extract = Ps2MemoryCard::readImage(out);
        QVERIFY(extract.ok);
        QCOMPARE(extract.gameSave, launcher_test::testGameSaveBlobLonger());
        QCOMPARE(extract.systemSave, system);
        QVERIFY(extract.hasSystem);
        QVERIFY(!manager.exportPs2Image(12, out).ok);
        QVERIFY(manager.exportPs2Image(12, out, true).ok);

        QByteArray badSystem = system;
        badSystem[0] ^= 1;
        QVERIFY(writeBytes(manager.systemPath(), badSystem));
        const QString untouched = temp.filePath("out/untouched.ps2");
        QVERIFY(!manager.exportPs2Image(12, untouched).ok);
        QVERIFY(!QFileInfo::exists(untouched));
        QVERIFY(writeBytes(manager.systemPath(), system));
        QVERIFY(!manager.exportPs2Image(12, {}).ok);

#ifndef _WIN32
        const QString linked = temp.filePath("linked.ps2");
        QVERIFY(QFile::link(out, linked));
        QVERIFY(!manager.exportPs2Image(12, linked, true).ok);
#endif
    }
};

QTEST_GUILESS_MAIN(SaveManagerTest)
#include "save_manager_test.moc"
