#include "../Ps2MemoryCard.h"
#include "../SaveDataParser.h"
#include "save_fixture.h"

#include <QtEndian>
#include <QTemporaryDir>
#include <QtTest>

using namespace launcher;
namespace {
quint32 u32(const QByteArray& b,int o) { return qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(b.constData()+o)); }
void p32(QByteArray& b,int o,quint32 v) { qToLittleEndian(v,reinterpret_cast<uchar*>(b.data()+o)); }
}
class Ps2CardTest final : public QObject {
    Q_OBJECT
private slots:
    void systemSave()
    {
        const auto system=launcher_test::testSystemSaveBlob();
        QCOMPARE(system.size(),128);
        QString error;
        QVERIFY2(SaveDataParser::validateSystemSave(system,&error),qPrintable(error));
        auto bad=system; bad[0x28]^=1; QVERIFY(!SaveDataParser::validateSystemSave(bad,&error)); QVERIFY(!error.isEmpty());
        QVERIFY(!SaveDataParser::validateSystemSave(system.left(127),&error));
    }

    void buildAndRead()
    {
        const auto game=launcher_test::testGameSaveBlob();
        const auto system=launcher_test::testSystemSaveBlob();
        QString error;
        const auto image=Ps2MemoryCard::buildImage(game,system,&error);
        QVERIFY2(!image.isEmpty(),qPrintable(error));
        QCOMPARE(image.size(),8650752);
        QCOMPARE(image.mid(0,27),QByteArray("Sony PS2 Memory Card Format"));
        QCOMPARE(qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(image.constData()+0x28)),512);
        QCOMPARE(qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(image.constData()+0x2a)),2);
        QCOMPARE(image.mid(0x1c,7),QByteArray("1.2.0.0"));
        QCOMPARE(quint8(image[0x150]),quint8(2));
        QCOMPARE(quint8(image[0x151]),quint8(0x2b));
        QCOMPARE(u32(image,0x50),8u);
        for(int i=0;i<32;++i) QCOMPARE(u32(image,0xd0+i*4),0xffffffffu);
        QCOMPARE(image.mid(528+512,3),QByteArray::fromHex("777f7f"));
        QCOMPARE(u32(image,43*1056+0x10),0u);
        QCOMPARE(u32(image,43*1056+0x14),2u);
        QCOMPARE(image.mid(43*1056+0x40,1),QByteArray("."));
        QCOMPARE(image.at(43*1056+0x41),char(0));
        QVERIFY(image.mid(45*1056+512,12)!=QByteArray::fromHex("777f7f777f7f777f7f777f7f"));
        QCOMPARE(image.mid(45*1056+524,4),QByteArray(4,char(0)));
        const auto extracted=Ps2MemoryCard::readImageBytes(image);
        QVERIFY2(extracted.ok,qPrintable(extracted.error));
        QVERIFY(extracted.hasSystem); QCOMPARE(extracted.gameSave,game); QCOMPARE(extracted.systemSave,system);
        const auto noSystem=Ps2MemoryCard::readImageBytes(Ps2MemoryCard::buildImage(game));
        QVERIFY(noSystem.ok); QVERIFY(!noSystem.hasSystem); QVERIFY(noSystem.systemSave.isEmpty());
        QVERIFY(Ps2MemoryCard::buildImage(QByteArray("bad"),{},&error).isEmpty());
        QVERIFY(Ps2MemoryCard::buildImage(game,QByteArray("bad"),&error).isEmpty());
    }

    void rejectsMalformedCards()
    {
        const auto valid=Ps2MemoryCard::buildImage(launcher_test::testGameSaveBlob(),launcher_test::testSystemSaveBlob());
        QVERIFY(!valid.isEmpty());
        auto bad=valid; bad[0]='X'; QVERIFY(!Ps2MemoryCard::readImageBytes(bad).ok);
        QVERIFY(!Ps2MemoryCard::readImageBytes(valid.left(valid.size()-1)).ok);
        bad=valid; p32(bad,0x50,0xffffffff); QVERIFY(!Ps2MemoryCard::readImageBytes(bad).ok);
        bad=valid; bad[0x2a]=1; bad[0x2b]=0; QVERIFY(!Ps2MemoryCard::readImageBytes(bad).ok);
        bad=valid; // The root FAT chain points back to its first cluster.
        p32(bad,9*1056 + 4,0x80000000); QVERIFY(!Ps2MemoryCard::readImageBytes(bad).ok);
        bad=valid; // Mark gamefile unused in the subdirectory.
        bad[44*1056]=0; bad[44*1056+1]=0; QVERIFY(!Ps2MemoryCard::readImageBytes(bad).ok);
        bad=valid; bad[45*1056+0x10]^=1; QVERIFY(!Ps2MemoryCard::readImageBytes(bad).ok);
        bad=valid; bad[47*1056+0x10]^=1; QVERIFY(!Ps2MemoryCard::readImageBytes(bad).ok);
    }

    void fileRead()
    {
        QTemporaryDir dir; QVERIFY(dir.isValid());
        const auto path=dir.filePath("card.ps2");
        QVERIFY(launcher_test::writeTestPs2Card(path,launcher_test::testGameSaveBlob()));
        QVERIFY(Ps2MemoryCard::readImage(path).ok);
    }
};
QTEST_GUILESS_MAIN(Ps2CardTest)
#include "ps2_card_test.moc"
