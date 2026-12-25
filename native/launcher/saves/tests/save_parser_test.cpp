#include "../SaveDataParser.h"
#include "save_fixture.h"

#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QtTest>

using namespace launcher;

class SaveParserTest final : public QObject {
    Q_OBJECT
private slots:
    void gameSave()
    {
        const auto result=SaveDataParser::parseGameSave(launcher_test::testGameSaveBlob());
        QVERIFY(result.found); QVERIFY(result.valid);
        QCOMPARE(result.playTimeSeconds,3723u); QCOMPARE(result.playTimeFraction,0.25);
        QCOMPARE(result.storyGroup,2u); QCOMPARE(result.storySlot,15u);
        QCOMPARE(result.characterExp,1234u); QCOMPARE(result.characterLevel,7u);
        QCOMPARE(result.dragonExp,5678u); QCOMPARE(result.dragonLevel,12u);
        QCOMPARE(result.weaponCount,3u);
        auto bad=launcher_test::testGameSaveBlob(); bad[0x10]^=1;
        QVERIFY(!SaveDataParser::parseGameSave(bad).valid);
        bad=launcher_test::testGameSaveBlob(); bad[0x28]^=1;
        QVERIFY(!SaveDataParser::parseGameSave(bad).valid);
        bad=launcher_test::testGameSaveBlob(); bad[0x28]^=1;
        bad.replace(0x10,16,QCryptographicHash::hash(bad.mid(0x20),QCryptographicHash::Md5));
        const auto innerBad=SaveDataParser::parseGameSave(bad);
        QVERIFY(!innerBad.valid); QVERIFY(!innerBad.error.isEmpty());
        const auto shortResult=SaveDataParser::parseGameSave(launcher_test::testGameSaveBlob().left(0x50));
        QVERIFY(shortResult.found); QVERIFY(!shortResult.valid); QVERIFY(!shortResult.error.isEmpty());
        auto trailing=launcher_test::testGameSaveBlob();
        trailing.append(char(0));
        const auto trailingResult=SaveDataParser::parseGameSave(trailing);
        QVERIFY(trailingResult.found); QVERIFY(!trailingResult.valid);
    }

    void slotFile()
    {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        auto result=SaveDataParser::parseSlotFile(dir.filePath("missing.dat"));
        QVERIFY(!result.found); QVERIFY(!result.valid);
        const auto path=dir.filePath("slot01.dat");
        QVERIFY(launcher_test::writeTestSlotFile(path,launcher_test::testGameSaveBlob()));
        result=SaveDataParser::parseSlotFile(path);
        QVERIFY(result.found); QVERIFY(result.valid); QCOMPARE(result.playTimeSeconds,3723u);
        QVERIFY(launcher_test::writeTestSlotFile(path,launcher_test::testGameSaveBlob()+QByteArray(1,'x')));
        result=SaveDataParser::parseSlotFile(path);
        QVERIFY(result.found); QVERIFY(!result.valid); QVERIFY(!result.error.isEmpty());
        QVERIFY(launcher_test::writeTestSlotFile(path,QByteArray("bad")));
        result=SaveDataParser::parseSlotFile(path);
        QVERIFY(result.found); QVERIFY(!result.valid); QVERIFY(!result.error.isEmpty());
    }

    void savesDirectory()
    {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const QString saves=dir.filePath("saves");
        auto result=SaveDataParser::parseSavesDirectory(saves);
        QVERIFY(!result.found); QVERIFY(!result.valid); QVERIFY(result.error.isEmpty());
        QVERIFY(QDir().mkpath(saves));
        QVERIFY(launcher_test::writeTestSlotFile(saves+"/slot01.dat",launcher_test::testGameSaveBlob()));
        result=SaveDataParser::parseSavesDirectory(saves);
        QVERIFY(result.found); QVERIFY(result.valid); QCOMPARE(result.playTimeSeconds,3723u);
        QVERIFY(launcher_test::writeTestSlotFile(saves+"/slot02.dat",launcher_test::testGameSaveBlobLonger()));
        result=SaveDataParser::parseSavesDirectory(saves);
        QVERIFY(result.valid); QCOMPARE(result.playTimeSeconds,7325u); QCOMPARE(result.playTimeFraction,0.5);
        QCOMPARE(result.storyGroup,3u); QCOMPARE(result.storySlot,16u);
        QCOMPARE(result.characterExp,20000u); QCOMPARE(result.characterLevel,15u);
        QCOMPARE(result.dragonExp,30000u); QCOMPARE(result.dragonLevel,25u);
        QCOMPARE(result.weaponCount,5u);
        QVERIFY(launcher_test::writeTestSlotFile(saves+"/slot03.dat",QByteArray("corrupt")));
        result=SaveDataParser::parseSavesDirectory(saves);
        QVERIFY(result.valid); QCOMPARE(result.playTimeSeconds,7325u);

        const QString empty=dir.filePath("only-corrupt"); QVERIFY(QDir().mkpath(empty));
        QVERIFY(launcher_test::writeTestSlotFile(empty+"/slot9.dat",QByteArray("bad")));
        QVERIFY(launcher_test::writeTestSlotFile(empty+"/other.dat",launcher_test::testGameSaveBlobLonger()));
        QVERIFY(QDir().mkpath(empty+"/BESLES-52322"));
        QVERIFY(launcher_test::writeTestSlotFile(empty+"/BESLES-52322/gamefile",launcher_test::testGameSaveBlobLonger()));
        result=SaveDataParser::parseSavesDirectory(empty);
        QVERIFY(result.found); QVERIFY(!result.valid); QVERIFY(!result.error.isEmpty());
    }
};
QTEST_GUILESS_MAIN(SaveParserTest)
#include "save_parser_test.moc"
