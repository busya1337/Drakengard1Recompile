#include "GameConfig.h"
#include "Verification.h"

#include <QDir>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>
#include <filesystem>

using namespace launcher;
namespace {
QString writeHashFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return {};
    file.write(bytes);
    file.close();
    return sha256File(path);
}
QByteArray syntheticElf() {
    QByteArray elf(4873284, 's');
    elf.replace(0, 7, QByteArray("\x7f" "ELF\x01\x01\x01", 7));
    return elf;
}
bool writeIsoWithElf(const QString& path, const QByteArray& elf) {
    QByteArray iso(287 * 2048, 'i');
    iso += elf;
    return writeHashFile(path, iso).size() == 64;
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
         const QString configPath = GameConfig::configPath(root);
        QDir().mkpath(QFileInfo(configPath).absolutePath());
        QDir().mkpath(root + "/data");
        const auto elf = writeHashFile(root + "/elf", "elf");
        const auto isoHash = writeHashFile(root + "/iso", "iso");
        const auto biosHash = writeHashFile(root + "/bios", "bios");
        const auto mecHash = writeHashFile(root + "/mec", "mec");
        const auto boot = writeHashFile(root + "/boot", "boot");
        const auto hw = writeHashFile(root + "/hardware", "hardware");
        ExpectedHashes expected{elf, isoHash, biosHash, boot, hw, mecHash};
        QByteArray config = "[Config]\nversion=1\n[Firmware]\nboot_elf=elf\niso=iso\nboot_plan=boot\n"
            "boot_plan_sha256=" + boot.toLatin1() + "\nhardware_state=hardware\n" +
            "hardware_state_sha256=" + hw.toLatin1() + "\nbios=oldbios\nbios_sha256=" +
            QByteArray(64, '0') + "\nmec=oldmec\nmec_sha256=" + QByteArray(64, '0') + "\n";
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

    void extractsAndRepairsEmbeddedElfOnlyFromVerifiedIso() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString root = dir.path();
        const QByteArray elf = syntheticElf();
        const QString isoPath = root + "/disc.iso";
        QVERIFY(writeIsoWithElf(isoPath, elf));
        ExpectedHashes expected{
            QString::fromLatin1(QCryptographicHash::hash(elf, QCryptographicHash::Sha256).toHex()),
            sha256File(isoPath), writeHashFile(root + "/bios", "bios"),
            writeHashFile(root + "/boot", "boot"), writeHashFile(root + "/hardware", "hardware"),
            writeHashFile(root + "/mec", "mec")};
        const QString destination = root + "/data/boot.elf";
        VerificationInputs inputs{isoPath, root + "/bios", root + "/mec", destination,
            root + "/boot", root + "/hardware", expected.bootPlan, expected.hardwareState,
            expected.bios, expected.mec, true, root};

        const QString sourceHash = sha256File(isoPath);
        QString sourceError;
        QVERIFY(!extractElfFromIso(isoPath, isoPath, expected.elf, &sourceError));
        QVERIFY(!sourceError.isEmpty());
        QCOMPARE(sha256File(isoPath), sourceHash);

        auto result = verifyAndExtract(expected, inputs);
        QVERIFY(result.ready);
        QCOMPARE(result.files[0].state, FileState::Ok);
        QCOMPARE(result.files[3].state, FileState::Ok);
        QVERIFY(result.files[3].message.contains("извлечён"));
        QFile extracted(destination);
        QVERIFY(extracted.open(QIODevice::ReadOnly));
        QCOMPARE(extracted.readAll(), elf);
        extracted.close();
        QString error;
        QVERIFY(extractElfFromIso(isoPath, destination, expected.elf, &error));
        QVERIFY(error.isEmpty());

        QVERIFY(writeHashFile(destination, "wrong destination").size() == 64);
        QVERIFY(verifyAndExtract(expected, inputs).ready);
        QVERIFY(extracted.open(QIODevice::ReadOnly));
        QCOMPARE(extracted.readAll(), elf);
        extracted.close();

        QVERIFY(QFile::remove(destination));
        const QString originalIsoHash = expected.iso;
        expected.iso = QString(64, '0');
        result = verifyAndExtract(expected, inputs);
        QVERIFY(!result.ready);
        QCOMPARE(result.files[0].state, FileState::Mismatch);
        QVERIFY(!QFileInfo::exists(destination));
        expected.iso = originalIsoHash;

        const QString originalElfHash = expected.elf;
        expected.elf = QString(64, '0');
        QVERIFY(writeHashFile(destination, "preserve this destination").size() == 64);
        QVERIFY(!extractElfFromIso(isoPath, destination, expected.elf, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(extracted.open(QIODevice::ReadOnly));
        QCOMPARE(extracted.readAll(), QByteArray("preserve this destination"));
        extracted.close();
        QVERIFY(QFile::remove(destination));
        expected.elf = originalElfHash;

        QByteArray badElf = elf;
        badElf[0] = 'x';
        const QString badIso = root + "/bad.iso";
        QVERIFY(writeIsoWithElf(badIso, badElf));
        QVERIFY(!extractElfFromIso(badIso, destination, expected.elf, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!QFileInfo::exists(destination));

        ExpectedHashes incomplete = expected;
        incomplete.mec.clear();
        inputs.iso = isoPath;
        result = verifyAndExtract(incomplete, inputs);
        QVERIFY(!result.ready);
        QVERIFY(!QFileInfo::exists(destination));
    }

    void refusesUntrustedExtractionDestinations() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString root = dir.path();
        const QByteArray elf = syntheticElf();
        const QString iso = root + "/disc.iso";
        QVERIFY(writeIsoWithElf(iso, elf));
        ExpectedHashes expected{
            QString::fromLatin1(QCryptographicHash::hash(elf, QCryptographicHash::Sha256).toHex()),
            sha256File(iso), writeHashFile(root + "/bios", "bios"),
            writeHashFile(root + "/boot-plan", "boot"), writeHashFile(root + "/hardware", "hardware"),
            writeHashFile(root + "/mec", "mec")};
        const QString external = root + "/outside.elf";
        QVERIFY(writeHashFile(external, "external").size() == 64);
        VerificationInputs inputs{iso, root + "/bios", root + "/mec", external,
            root + "/boot-plan", root + "/hardware", expected.bootPlan, expected.hardwareState,
            expected.bios, expected.mec, true, root};
        const QStringList protectedPaths{iso, inputs.bios, inputs.mec, inputs.bootPlan,
                                         inputs.hardwareState, external};
        for (const QString& target : protectedPaths) {
            const QByteArray contents = QFile(target).exists() ? [&] {
                QFile file(target);
                if (!file.open(QIODevice::ReadOnly)) return QByteArray{};
                return file.readAll();
            }() : QByteArray{};
            inputs.bootElf = target;
            const auto result = verifyAndExtract(expected, inputs);
            QVERIFY(!result.ready);
            QVERIFY(result.files[3].state != FileState::Ok);
            QVERIFY(result.files[3].message.contains("Автоизвлечение"));
            QFile file(target);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), contents);
        }

        inputs.bootElf = root + "/custom/boot.elf";
        QVERIFY(QDir().mkpath(root + "/custom"));
        QVERIFY(writeHashFile(inputs.bootElf, elf).size() == 64);
        auto result = verifyAndExtract(expected, inputs);
        QVERIFY(result.ready);
        QCOMPARE(result.files[3].state, FileState::Ok);
        QVERIFY(writeHashFile(inputs.bootElf, "incorrect").size() == 64);
        result = verifyAndExtract(expected, inputs);
        QVERIFY(!result.ready);
        QCOMPARE(result.files[3].state, FileState::Mismatch);
        QFile custom(inputs.bootElf);
        QVERIFY(custom.open(QIODevice::ReadOnly));
        QCOMPARE(custom.readAll(), QByteArray("incorrect"));
        custom.close();

        QVERIFY(QFile::remove(inputs.bootElf));
        result = verifyAndExtract(expected, inputs);
        QVERIFY(!result.ready);
        QCOMPARE(result.files[3].state, FileState::Missing);
        QVERIFY(!QFileInfo::exists(inputs.bootElf));
    }

    void refusesHardLinkedExtractionDestinations() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString root = dir.path();
        const QByteArray elf = syntheticElf();
        const QString iso = root + "/disc.iso";
        const QString bios = root + "/bios";
        QVERIFY(writeIsoWithElf(iso, elf));
        QVERIFY(writeHashFile(bios, "bios").size() == 64);
        ExpectedHashes expected{
            QString::fromLatin1(QCryptographicHash::hash(elf, QCryptographicHash::Sha256).toHex()),
            sha256File(iso), sha256File(bios), writeHashFile(root + "/boot-plan", "boot"),
            writeHashFile(root + "/hardware", "hardware"), writeHashFile(root + "/mec", "mec")};
        const QString destination = root + "/data/boot.elf";
        QVERIFY(QDir().mkpath(root + "/data"));
        VerificationInputs inputs{iso, bios, root + "/mec", destination, root + "/boot-plan",
            root + "/hardware", expected.bootPlan, expected.hardwareState, expected.bios,
            expected.mec, true, root};

        auto assertRefusedAndUnchanged = [&](const QString& inputPath, const QByteArray& original) {
            const auto result = verifyAndExtract(expected, inputs);
            QVERIFY(!result.ready);
            QVERIFY(result.files[3].state != FileState::Ok);
            QFile file(inputPath);
            QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), original);
        };
        auto hardLink = [](const QString& source, const QString& link) {
            std::error_code ec;
            std::filesystem::create_hard_link(
#ifdef Q_OS_WIN
                std::filesystem::path(source.toStdWString()),
                std::filesystem::path(link.toStdWString()),
#else
                std::filesystem::path(QFile::encodeName(source).constData()),
                std::filesystem::path(QFile::encodeName(link).constData()),
#endif
                ec);
            return !ec;
        };

        const QString victim = root + "/victim";
        QVERIFY(writeHashFile(victim, "preserve victim").size() == 64);
        if (!hardLink(victim, destination)) QSKIP("Hard links are unavailable on this filesystem.");
        inputs.bootElf = destination;
        assertRefusedAndUnchanged(victim, "preserve victim");
        inputs.bootElf = victim;
        assertRefusedAndUnchanged(victim, "preserve victim");

        QVERIFY(QFile::remove(destination));
        const QByteArray isoContents = [&] {
            QFile file(iso);
            if (!file.open(QIODevice::ReadOnly)) return QByteArray{};
            return file.readAll();
        }();
        QVERIFY(!isoContents.isEmpty());
        if (!hardLink(iso, destination)) QSKIP("Hard links are unavailable on this filesystem.");
        inputs.bootElf = destination;
        QString error;
        QVERIFY(!extractElfFromIso(iso, destination, expected.elf, &error));
        QVERIFY(!error.isEmpty());
        assertRefusedAndUnchanged(iso, isoContents);

        QVERIFY(QFile::remove(destination));
        const QByteArray biosContents = "bios";
        if (!hardLink(bios, destination)) QSKIP("Hard links are unavailable on this filesystem.");
        inputs.bootElf = destination;
        assertRefusedAndUnchanged(bios, biosContents);
    }

    void refusesSymlinkExtractionPaths() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString root = dir.path();
        const QByteArray elf = syntheticElf();
        const QString iso = root + "/disc.iso";
        QVERIFY(writeIsoWithElf(iso, elf));
        ExpectedHashes expected{
            QString::fromLatin1(QCryptographicHash::hash(elf, QCryptographicHash::Sha256).toHex()),
            sha256File(iso), writeHashFile(root + "/bios", "bios"),
            writeHashFile(root + "/boot", "boot"), writeHashFile(root + "/hardware", "hardware"),
            writeHashFile(root + "/mec", "mec")};
        VerificationInputs inputs{iso, root + "/bios", root + "/mec", root + "/data/boot.elf",
            root + "/boot", root + "/hardware", expected.bootPlan, expected.hardwareState,
            expected.bios, expected.mec, true, root};
        const QString victim = root + "/victim";
        QVERIFY(writeHashFile(victim, "preserve me").size() == 64);
        QVERIFY(QDir().mkpath(root + "/data"));
        if (!QFile::link(victim, inputs.bootElf)) QSKIP("Не удалось создать символическую ссылку.");
        if (!QFileInfo(inputs.bootElf).isSymLink()) QSKIP("Эта файловая система не поддерживает символические ссылки.");
        inputs.bootElf = victim; // The configured boot.elf path can name the symlink target directly.
        auto result = verifyAndExtract(expected, inputs);
        QVERIFY(!result.ready);
        QVERIFY(result.files[3].state != FileState::Ok);
        QFile victimFile(victim);
        QVERIFY(victimFile.open(QIODevice::ReadOnly));
        QCOMPARE(victimFile.readAll(), QByteArray("preserve me"));

        inputs.bootElf = root + "/data/boot.elf";
        QVERIFY(QFile::remove(inputs.bootElf));
        if (!QFile::link(root + "/missing-target", inputs.bootElf))
            QSKIP("Не удалось создать символическую ссылку.");
        if (!QFileInfo(inputs.bootElf).isSymLink())
            QSKIP("Эта файловая система не поддерживает символические ссылки.");
        result = verifyAndExtract(expected, inputs);
        QVERIFY(!result.ready);
        QVERIFY(result.files[3].state != FileState::Ok);
        QVERIFY(!QFileInfo::exists(root + "/missing-target"));

        QVERIFY(QFile::remove(inputs.bootElf));
        QVERIFY(QDir().rmdir(root + "/data"));
        QVERIFY(QDir().mkpath(root + "/outside"));
        if (!QFile::link(root + "/outside", root + "/data")) QSKIP("Не удалось создать ссылку на каталог.");
        if (!QFileInfo(root + "/data").isSymLink()) QSKIP("Не удалось создать символическую ссылку на каталог.");
        inputs.bootElf = root + "/data/boot.elf";
        result = verifyAndExtract(expected, inputs);
        QVERIFY(!result.ready);
        QVERIFY(result.files[3].state != FileState::Ok);
        QVERIFY(!QFileInfo::exists(root + "/outside/boot.elf"));
    }
};

QTEST_GUILESS_MAIN(VerificationTest)
#include "verification_test.moc"
