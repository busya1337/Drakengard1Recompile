#include "Verification.h"
#include "ExpectedHashes.h"
#include "GameConfig.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <algorithm>

namespace launcher {
namespace {
bool validHash(const QString& hash) {
    return hash.size() == 64 &&
           std::all_of(hash.cbegin(), hash.cend(), [](QChar c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}
}

bool ExpectedHashes::complete() const {
    return validHash(elf) && validHash(iso) && validHash(bios) &&
           validHash(bootPlan) && validHash(hardwareState) && validHash(mec);
}

ExpectedHashes defaultExpectedHashes() {
    return {ExpectedElf, ExpectedIso, ExpectedBios, ExpectedBootPlan, ExpectedHardware, ExpectedMec};
}

QString sha256File(const QString& path, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(1024 * 1024);
        if (chunk.isEmpty() && file.error() != QFile::NoError) {
            if (error) *error = file.errorString();
            return {};
        }
        hash.addData(chunk);
    }
    return QString::fromLatin1(hash.result().toHex());
}

QString discoverMec(const QString& biosPath) {
    const QFileInfo bios(biosPath);
    for (const QFileInfo& entry : QDir(bios.absolutePath()).entryInfoList(QDir::Files | QDir::Readable)) {
        if (entry.completeBaseName().compare(bios.completeBaseName(), Qt::CaseInsensitive) == 0 &&
            entry.suffix().compare("mec", Qt::CaseInsensitive) == 0)
            return entry.absoluteFilePath();
    }
    return {};
}

VerificationInputs configVerificationInputs(const GameConfig& config, const QString& gameDir) {
    auto resolve = [&](const QString& path) { return GameConfig::resolvePath(gameDir, path); };
    return {resolve(config.iso()), resolve(config.bios()), resolve(config.mec()),
            resolve(config.bootElf()), resolve(config.bootPlan()), resolve(config.hardwareState()),
            config.bootPlanHash(), config.hardwareHash(), config.biosHash(), config.mecHash(), true};
}

VerificationInputs wizardVerificationInputs(const GameConfig& config, const QString& gameDir,
                                             const QString& iso, const QString& bios,
                                             const QString& mec) {
    auto inputs = configVerificationInputs(config, gameDir);
    inputs.iso = iso;
    inputs.bios = bios;
    inputs.mec = mec;
    inputs.checkSelectedHashes = false;
    return inputs;
}

VerificationResult verifyFiles(const ExpectedHashes& expected, const VerificationInputs& inputs) {
    VerificationResult result;
    const bool profile = expected.complete();
    auto addFile = [&](const QString& name, const QString& path, const QString& trustedHash) {
        FileResult item{name, path, {}, FileState::Ok};
        if (!profile) {
            item.state = FileState::UnsupportedProfile;
            item.message = "Поддерживаемый профиль отсутствует; запуск запрещён.";
        } else if (path.isEmpty() || !QFileInfo(path).isFile()) {
            item.state = FileState::Missing;
            item.message = name == "MEC" ? "MEC не найден." : "Файл не найден.";
        } else {
            QString error;
            const QString actual = sha256File(path, &error);
            if (actual.isEmpty()) {
                item.state = FileState::Missing;
                item.message = error;
            } else if (actual != trustedHash) {
                item.state = FileState::Mismatch;
                item.message = "Файл не соответствует поддерживаемому профилю.";
            } else {
                item.message = "Проверка пройдена.";
            }
        }
        result.files.push_back(item);
    };
    auto addStoredHash = [&](const QString& name, const QString& stored, const QString& trusted) {
        FileResult item{name, {}, "Хэш в Drakengard.ini не соответствует профилю.",
                        FileState::Mismatch};
        if (!profile) {
            item.state = FileState::UnsupportedProfile;
            item.message = "Поддерживаемый профиль отсутствует; запуск запрещён.";
        } else if (stored == trusted) {
            item.state = FileState::Ok;
            item.message = "Проверка пройдена.";
        }
        result.files.push_back(item);
    };

    addFile("ISO", inputs.iso, expected.iso);
    addFile("BIOS", inputs.bios, expected.bios);
    addFile("MEC", inputs.mec, expected.mec);
    addFile("boot.elf", inputs.bootElf, expected.elf);
    addFile("boot-plan.bin", inputs.bootPlan, expected.bootPlan);
    addFile("hardware-state.bin", inputs.hardwareState, expected.hardwareState);
    addStoredHash("boot-plan config hash", inputs.bootPlanHash, expected.bootPlan);
    addStoredHash("hardware-state config hash", inputs.hardwareStateHash, expected.hardwareState);
    if (inputs.checkSelectedHashes) {
        addStoredHash("BIOS config hash", inputs.biosHash, expected.bios);
        addStoredHash("MEC config hash", inputs.mecHash, expected.mec);
    }
    result.ready = profile && std::all_of(result.files.cbegin(), result.files.cend(),
        [](const FileResult& item) { return item.state == FileState::Ok; });
    return result;
}
}
