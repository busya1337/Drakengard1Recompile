#include "GameConfig.h"
#include "Verification.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace launcher;
namespace {
QString writeHashFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return {};
    file.write(bytes);
    file.close();
    return sha256File(path);
}
}

class VerificationTest : public QObject {
    Q_OBJECT
private slots:
    void configuredPathsAndHashes() {
        QTemporaryDir dir;
        const QString root = dir.path();
        QDir().mkpath(root + "/data");
        ExpectedHashes hashes{
            writeHashFile(root + "/elf", "elf"), writeHashFile(root + "/iso", "iso"),
            writeHashFile(root + "/bios", "bios"), writeHashFile(root + "/boot", "boot"),
            writeHashFile(root + "/hardware", "hardware"), writeHashFile(root + "/mec", "mec")};
        const QString configuredBoot = root + "/substituted-boot";
        const QString configuredHardware = root + "/substituted-hardware";
        writeHashFile(configuredBoot, "boot");
        writeHashFile(configuredHardware, "hardware");
        VerificationInputs inputs{root + "/iso", root + "/bios", root + "/mec",
            root + "/elf", configuredBoot, configuredHardware, hashes.bootPlan,
            hashes.hardwareState, hashes.bios, hashes.mec, true};
        QVERIFY(verifyFiles(hashes, inputs).ready);

        inputs.bootPlanHash = QString(64, '0');
        auto result = verifyFiles(hashes, inputs);
        QVERIFY(!result.ready);
        QCOMPARE(result.files[6].state, FileState::Mismatch);
        inputs.bootPlanHash = hashes.bootPlan;

        writeHashFile(configuredBoot, "altered");
        result = verifyFiles(hashes, inputs);
        QCOMPARE(result.files[4].state, FileState::Mismatch);
        QVERIFY(!result.ready);
    }

    void wizardSelectionIgnoresStaleHashes() {
        QTemporaryDir dir;
        const QString root = dir.path();
        const QString source = root + "/source";
        const QString configPath = root + "/Drakengard.ini";
        QDir().mkpath(root + "/data");
        const auto elf = writeHashFile(root + "/elf", "elf");
        const auto isoHash = writeHashFile(root + "/iso", "iso");
        const auto biosHash = writeHashFile(root + "/bios", "bios");
        const auto mecHash = writeHashFile(root + "/mec", "mec");
        const auto boot = writeHashFile(root + "/boot", "boot");
        const auto hw = writeHashFile(root + "/hardware", "hardware");
        ExpectedHashes expected{elf, isoHash, biosHash, boot, hw, mecHash};
        QByteArray config = "elf\niso\nboot\n" + boot.toLatin1() + "\nhardware\n" +
            hw.toLatin1() + "\noldbios\n" + QByteArray(64, '0') + "\noldmec\n" +
            QByteArray(64, '0') + "\n";
        QFile file(configPath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(config);
        file.close();
        GameConfig parsed;
        QString error;
        QVERIFY(GameConfig::read(configPath, &parsed, &error));
        auto selected = wizardVerificationInputs(parsed, root, root + "/iso",
                                                   root + "/bios", root + "/mec");
        QVERIFY(verifyFiles(expected, selected).ready);
        auto saved = configVerificationInputs(parsed, root);
        QVERIFY(!verifyFiles(expected, saved).ready);
    }

    void wrongBiosMissingMecAndIncompleteProfile() {
        QTemporaryDir dir;
        ExpectedHashes hashes;
        hashes.iso = writeHashFile(dir.filePath("iso"), "iso");
        hashes.bios = writeHashFile(dir.filePath("trusted-bios"), "trusted");
        hashes.mec = writeHashFile(dir.filePath("mec"), "mec");
        hashes.elf = writeHashFile(dir.filePath("elf"), "elf");
        hashes.bootPlan = writeHashFile(dir.filePath("boot"), "boot");
        hashes.hardwareState = writeHashFile(dir.filePath("hardware"), "hardware");
        writeHashFile(dir.filePath("selected-bios"), "self-consistent but wrong");
        VerificationInputs inputs{dir.filePath("iso"), dir.filePath("selected-bios"),
            dir.filePath(""), dir.filePath("elf"), dir.filePath("boot"),
            dir.filePath("hardware"), hashes.bootPlan, hashes.hardwareState, {}, {}, false};
        auto result = verifyFiles(hashes, inputs);
        QCOMPARE(result.files[1].state, FileState::Mismatch);
        QCOMPARE(result.files[2].state, FileState::Missing);
        QVERIFY(!result.ready);
        const auto incomplete = ExpectedHashes{};
        QVERIFY(!incomplete.complete());
        result = verifyFiles(incomplete, inputs);
        QVERIFY(!result.ready);
        QCOMPARE(result.files.first().state, FileState::UnsupportedProfile);
    }

    void mecDiscovery() {
        QTemporaryDir dir;
        const QString bios = dir.filePath("Europe.bin");
        QFile biosFile(bios);
        QVERIFY(biosFile.open(QIODevice::WriteOnly));
        biosFile.close();
        const QString mec = dir.filePath("europe.MEC");
        QFile mecFile(mec);
        QVERIFY(mecFile.open(QIODevice::WriteOnly));
        mecFile.close();
        QCOMPARE(discoverMec(bios), mec);
    }
};

QTEST_GUILESS_MAIN(VerificationTest)
#include "verification_test.moc"
