#include "Verification.h"
#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace launcher;

class VerificationTest : public QObject {
    Q_OBJECT
    static QString write(const QString& path, const QByteArray& data) {
        QFile f(path); if (!f.open(QIODevice::WriteOnly)) return {};
        f.write(data); f.close();
        return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
    }
private slots:
    void verifiesIsoAndElfAndReportsFailures() {
        QTemporaryDir d;
        const auto iso = d.filePath("game.iso"), elf = d.filePath("boot.elf");
        ExpectedHashes hashes{write(elf, "elf"), write(iso, "iso")};
        VerificationInputs in{iso, elf, d.path()};
        auto result = verifyFiles(hashes, in);
        QVERIFY(result.ready); QCOMPARE(result.files.size(), 2);
        QCOMPARE(result.files[0].name, "ISO"); QCOMPARE(result.files[1].name, "boot.elf");
        write(elf, "wrong"); QVERIFY(!verifyFiles(hashes, in).ready);
        QFile::remove(elf); QCOMPARE(verifyFiles(hashes, in).files[1].state, FileState::Missing);
        hashes.elf.clear();
        QCOMPARE(verifyFiles(hashes, in).files[0].state, FileState::UnsupportedProfile);
    }
    void extractsOnlyFromVerifiedIsoToTrustedPath() {
        QTemporaryDir d;
        QByteArray payload(4873284, 'x');
        payload.replace(0, 7, QByteArray("\x7f" "ELF\x01\x01\x01", 7));
        QByteArray image(287 * 2048, '\0'); image += payload;
        const QString iso = d.filePath("game.iso");
        const QString isoHash = write(iso, image);
        const QString elfHash = QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex());
        ExpectedHashes hashes{elfHash, isoHash};
        VerificationInputs in{iso, d.filePath("data/boot.elf"), d.path()};
        auto result = verifyAndExtract(hashes, in);
        QVERIFY(result.ready); QCOMPARE(result.files[1].state, FileState::Ok);
        QCOMPARE(sha256File(in.bootElf), elfHash); QCOMPARE(sha256File(iso), isoHash);
        QFile::remove(in.bootElf);
        hashes.iso = QString(64, '0');
        result = verifyAndExtract(hashes, in);
        QVERIFY(!result.ready); QVERIFY(!QFileInfo::exists(in.bootElf));
    }
    void refusesUntrustedDestinationAndPreservesCacheRules() {
        QTemporaryDir d;
        const QString iso = d.filePath("game.iso"), elf = d.filePath("outside.elf");
        write(elf, "elf");
        ExpectedHashes hashes{QString(64, '0'), write(iso, "iso")};
        VerificationInputs in{iso, elf, d.path()};
        auto result = verifyAndExtract(hashes, in);
        QVERIFY(!result.ready); QVERIFY(result.files[1].message.contains("data/boot.elf"));
        in.cachedIsoPath = QFileInfo(iso).absoluteFilePath();
        in.cachedIsoHash = hashes.iso; in.cachedIsoSize = QFileInfo(iso).size();
        in.cachedIsoMtime = QFileInfo(iso).lastModified().toMSecsSinceEpoch();
        QCOMPARE(verifyFiles(hashes, in).files[0].state, FileState::Ok);
    }
};

QTEST_GUILESS_MAIN(VerificationTest)
#include "verification_test.moc"
