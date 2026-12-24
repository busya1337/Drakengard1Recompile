#include "GameConfig.h"
#include "Verification.h"

#include <QDir>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>
#include <chrono>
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
void put16(QByteArray& data, quint16 value) {
    data.append(char(value)); data.append(char(value >> 8));
}
void put32(QByteArray& data, quint32 value) {
    for (int i = 0; i < 4; ++i) data.append(char(value >> (i * 8)));
}
struct RomFile { QByteArray name, data; quint16 version = 0; };
QByteArray syntheticRomfs(qsizetype tableOffset, const QList<RomFile>& files) {
    struct Item { QByteArray name, data; quint16 version; };
    QList<Item> items{{"RESET", QByteArray(tableOffset, 'R'), 0}, {"ROMDIR", {}, 0},
                      {"EXTINFO", {}, 0}};
    for (const auto& file : files) items.push_back({file.name, file.data, file.version});
    QByteArray ext;
    for (int i = 0; i < items.size(); ++i) {
        if (i >= 3 && items[i].version) {
            put16(ext, items[i].version); ext.append('\0'); ext.append(char(2));
        }
    }
    items[1].data = QByteArray((items.size() + 1) * 16, '\0');
    items[2].data = ext;
    QByteArray table;
    for (int i = 0; i < items.size(); ++i) {
        const auto& item = items[i];
        table.append(item.name.leftJustified(10, '\0'));
        const quint16 extSize = i >= 3 && item.version ? 4 : 0;
        put16(table, extSize);
        put32(table, item.data.size());
    }
    table.append(QByteArray(16, '\0'));
    items[1].data = table;
    QByteArray image;
    for (auto& item : items) {
        image.append(item.data);
        while (image.size() % 16) image.append('\0');
    }
    return image;
}
QByteArray syntheticElfModule() {
    QByteArray elf(52, '\0');
    elf.replace(0, 7, QByteArray("\x7f" "ELF\x01\x01\x01", 7));
    elf[18] = 8; // EM_MIPS
    elf[20] = 1; // EV_CURRENT
    return elf;
}
QByteArray hardwareSeed() {
    QByteArray data("D1HW001\0", 8);
    for (quint32 value : {2u, 0x1F801450u, 1u, 0x1F801578u, 1u}) put32(data, value);
    return data;
}
struct DerivedFixture {
    QTemporaryDir temp;
    QString root, iso, bios, elf, mec, boot, hardware;
    QByteArray biosBytes, isoBytes, bootBytes, hardwareBytes, mecBytes;
    ExpectedHashes expected;
    bool create() {
        root = temp.path();
        QDir().mkpath(root + "/data");
        iso = root + "/disc.iso"; bios = root + "/bios.bin"; elf = root + "/data/boot.elf";
        mec = root + "/data/Europe.mec"; boot = root + "/data/boot-plan.bin";
        hardware = root + "/data/hardware-state.bin";
        const QByteArray module = syntheticElfModule();
        const QByteArray config = "@8000\nSYSMEM\nLOADCORE\n";
        biosBytes = syntheticRomfs(0x2740, {{"ROMVER", "0200E-test"},
            {"IOPBTCONF", config}, {"SYSMEM", module, 3}, {"LOADCORE", module, 2}});
        const QByteArray updateRomfs = syntheticRomfs(0, {{"IOPBTCONF", config}});
        QByteArray update(269889, '\0');
        update.replace(0, updateRomfs.size(), updateRomfs);
        isoBytes = QByteArray(2704 * 2048 + update.size(), 'i');
        isoBytes.replace(2704 * 2048, update.size(), update);
        mecBytes = QByteArray("\x03\x06\x02\x00", 4);
        hardwareBytes = hardwareSeed();
        bootBytes = QByteArray("D1IOP01\0", 8);
        put32(bootBytes, 0x8000); put32(bootBytes, 2);
        for (const QByteArray& name : {QByteArray("SYSMEM"), QByteArray("LOADCORE")}) {
            bootBytes.append(name.leftJustified(10, '\0'));
            put16(bootBytes, 0); put32(bootBytes, module.size()); bootBytes.append(module);
        }
        expected.iso = writeHashFile(iso, isoBytes);
        expected.bios = writeHashFile(bios, biosBytes);
        expected.elf = writeHashFile(elf, "elf");
        expected.bootPlan = QString::fromLatin1(QCryptographicHash::hash(bootBytes, QCryptographicHash::Sha256).toHex());
        expected.hardwareState = QString::fromLatin1(QCryptographicHash::hash(hardwareBytes, QCryptographicHash::Sha256).toHex());
        expected.mec = QString::fromLatin1(QCryptographicHash::hash(mecBytes, QCryptographicHash::Sha256).toHex());
        return expected.complete();
    }
    VerificationInputs inputs() const {
        return {iso, bios, mec, elf, boot, hardware, expected.bootPlan, expected.hardwareState,
                expected.bios, expected.mec, true, root};
    }
};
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
    void generatesAndRepairsVerifiedDerivedFiles() {
        DerivedFixture fixture;
        QVERIFY(fixture.create());
        auto inputs = fixture.inputs();
        auto result = verifyAndExtract(fixture.expected, inputs);
        QVERIFY2(result.ready, qPrintable(result.files[4].message));
        QCOMPARE(result.files[2].state, FileState::Ok);
        QCOMPARE(result.files[4].state, FileState::Ok);
        QCOMPARE(result.files[5].state, FileState::Ok);
        QCOMPARE(sha256File(fixture.mec), fixture.expected.mec);
        QCOMPARE(sha256File(fixture.boot), fixture.expected.bootPlan);
        QCOMPARE(sha256File(fixture.hardware), fixture.expected.hardwareState);
        QFile planFile(fixture.boot);
        QVERIFY(planFile.open(QIODevice::ReadOnly));
        QCOMPARE(planFile.readAll(), fixture.bootBytes);
        planFile.close();

        QVERIFY(writeHashFile(fixture.mec, "wrong mec").size() == 64);
        QVERIFY(writeHashFile(fixture.boot, "wrong plan").size() == 64);
        QVERIFY(writeHashFile(fixture.hardware, "wrong hardware").size() == 64);
        inputs.bootPlanHash = QString(64, '0');
        QVERIFY(QFile::remove(fixture.boot));
        result = verifyAndExtract(fixture.expected, inputs);
        QVERIFY(!result.ready);
        QCOMPARE(result.files[4].state, FileState::Ok);
        QCOMPARE(result.files[6].state, FileState::Mismatch);
        QCOMPARE(sha256File(fixture.boot), fixture.expected.bootPlan);
        inputs.bootPlanHash = fixture.expected.bootPlan;
        result = verifyAndExtract(fixture.expected, inputs);
        QVERIFY(result.ready);
        QCOMPARE(sha256File(fixture.mec), fixture.expected.mec);
        QCOMPARE(sha256File(fixture.boot), fixture.expected.bootPlan);
        QCOMPARE(sha256File(fixture.hardware), fixture.expected.hardwareState);
    }

    void derivedGenerationRejectsNonCanonicalDestination() {
        DerivedFixture fixture;
        QVERIFY(fixture.create());
        auto inputs = fixture.inputs();
        inputs.bootPlan = fixture.root + "/outside/boot-plan.bin";
        const auto result = verifyAndExtract(fixture.expected, inputs);
        QVERIFY(!result.ready);
        QVERIFY(result.files[4].message.contains("data/boot-plan.bin"));
        QVERIFY(!QFileInfo::exists(inputs.bootPlan));
        QVERIFY(!QFileInfo::exists(fixture.root + "/data/boot-plan.bin"));
    }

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

    void cachedIsoRequiresMatchingMetadataAndHash() {
        QTemporaryDir dir;
        const QString iso = dir.path() + "/disc.iso";
        writeHashFile(iso, "disc");
        QFileInfo info(iso);
        std::filesystem::path isoFsPath;
#ifdef Q_OS_WIN
        isoFsPath = std::filesystem::path(iso.toStdWString());
#else
        isoFsPath = std::filesystem::path(QFile::encodeName(iso).constData());
#endif
        const auto originalMtime = std::filesystem::last_write_time(isoFsPath);
        ExpectedHashes hashes;
        hashes.iso = sha256File(iso);
        hashes.bios = writeHashFile(dir.path() + "/bios", "bios");
        hashes.mec = writeHashFile(dir.path() + "/mec", "mec");
        hashes.elf = writeHashFile(dir.path() + "/elf", "elf");
        hashes.bootPlan = QString(64, 'a');
        hashes.hardwareState = QString(64, 'b');
        QVERIFY(hashes.complete());
        VerificationInputs inputs;
        inputs.iso = iso;
        inputs.bios = dir.path() + "/bios";
        inputs.mec = dir.path() + "/mec";
        inputs.cachedIsoPath = QDir::cleanPath(info.absoluteFilePath());
        inputs.cachedIsoSize = info.size();
        inputs.cachedIsoMtime = info.lastModified().toMSecsSinceEpoch();
        inputs.cachedIsoHash = hashes.iso;
        QCOMPARE(verifyFiles(hashes, inputs).files[0].state, FileState::Ok);
        writeHashFile(iso, "evil");
        std::filesystem::last_write_time(isoFsPath, originalMtime);
        QCOMPARE(verifyFiles(hashes, inputs).files[0].state, FileState::Ok);
        auto uncached = inputs;
        uncached.cachedIsoPath.clear();
        QCOMPARE(verifyFiles(hashes, uncached).files[0].state, FileState::Mismatch);
        writeHashFile(iso, "evil-long");
        std::filesystem::last_write_time(isoFsPath, originalMtime + std::chrono::seconds(3));
        QCOMPARE(verifyFiles(hashes, inputs).files[0].state, FileState::Mismatch);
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
            QByteArray(64, '0') + "\nmec=mec\nmec_sha256=" + QByteArray(64, '0') + "\n";
        QFile file(configPath);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(config);
        file.close();
        GameConfig parsed;
        QString error;
        QVERIFY(GameConfig::read(configPath, &parsed, &error));
        auto selected = wizardVerificationInputs(parsed, root, root + "/iso",
                                                   root + "/bios");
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
