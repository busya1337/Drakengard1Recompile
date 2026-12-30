#include "Verification.h"
#include "ExpectedHashes.h"
#include "GameConfig.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <algorithm>
#include <filesystem>
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#endif

namespace launcher {
namespace {
bool validHash(const QString& hash) {
    return hash.size() == 64 &&
           std::all_of(hash.cbegin(), hash.cend(), [](QChar c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}

QString comparablePath(const QString& path) {
    const QFileInfo info(path);
    const QString resolved = info.canonicalFilePath();
    return QDir::cleanPath(resolved.isEmpty() ? info.absoluteFilePath() : resolved);
}

std::filesystem::path toFsPath(const QString& path) {
#ifdef Q_OS_WIN
    return std::filesystem::path(path.toStdWString());
#else
    const QByteArray encoded = QFile::encodeName(path);
    return std::filesystem::path(encoded.constData());
#endif
}

bool samePath(const QString& left, const QString& right) {
    const Qt::CaseSensitivity sensitivity =
#ifdef Q_OS_WIN
        Qt::CaseInsensitive;
#else
        Qt::CaseSensitive;
#endif
    if (comparablePath(left).compare(comparablePath(right), sensitivity) == 0) return true;
    if (!QFileInfo(left).exists() || !QFileInfo(right).exists()) return false;
    std::error_code ec;
    const bool equivalent = std::filesystem::equivalent(toFsPath(left), toFsPath(right), ec);
    return ec || equivalent;
}

bool safeExtractionDestination(const VerificationInputs& inputs, QString* destination, QString* error) {
    auto reject = [&] {
        if (error) *error = "Автоизвлечение boot.elf разрешено только в data/boot.elf установки.";
        return false;
    };
    if (inputs.gameDir.isEmpty()) return reject();

    const QFileInfo gameInfo(inputs.gameDir);
    if (!gameInfo.exists() || !gameInfo.isDir()) return reject();
    const QString gameDir = QDir::cleanPath(gameInfo.absoluteFilePath());
    const QString dataPath = QDir(gameDir).filePath("data");
    const QFileInfo dataInfo(dataPath);
    if (dataInfo.isSymLink()) return reject();

    const QString trustedPath = QDir(dataPath).filePath("boot.elf");
    const Qt::CaseSensitivity sensitivity =
#ifdef Q_OS_WIN
        Qt::CaseInsensitive;
#else
        Qt::CaseSensitive;
#endif
    if (QDir::cleanPath(QFileInfo(inputs.bootElf).absoluteFilePath())
            .compare(QDir::cleanPath(QFileInfo(trustedPath).absoluteFilePath()), sensitivity) != 0)
        return reject();
    if (QFileInfo(trustedPath).isSymLink()) return reject();
    if (QFileInfo(trustedPath).exists()) {
        std::error_code ec;
        if (std::filesystem::hard_link_count(toFsPath(trustedPath), ec) > 1 || ec) return reject();
    }

    for (const QString& inputPath : {inputs.iso}) {
        if (!inputPath.isEmpty() && samePath(inputs.bootElf, inputPath)) return reject();
    }

    if (!dataInfo.exists()) {
        if (!QDir().mkpath(dataPath)) return reject();
    }
    const QString canonicalGameDir = gameInfo.canonicalFilePath();
    const QString canonicalParent = QFileInfo(dataPath).canonicalFilePath();
    if (canonicalGameDir.isEmpty() || canonicalParent.isEmpty()) return reject();
    const QString relative = QDir(canonicalGameDir).relativeFilePath(canonicalParent);
    if (relative == ".." || relative.startsWith("../") || QDir::isAbsolutePath(relative))
        return reject();
    if (destination) *destination = trustedPath;
    return true;
}


}

bool ExpectedHashes::complete() const {
    return validHash(elf) && validHash(iso);
}

ExpectedHashes defaultExpectedHashes() {
    return {ExpectedElf, ExpectedIso};
}

QString sha256File(const QString& path, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = file.errorString();
        return {};
    }
#ifdef Q_OS_WIN
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    struct Handles {
        BCRYPT_ALG_HANDLE& algorithm;
        BCRYPT_HASH_HANDLE& hash;
        ~Handles() {
            if (hash) BCryptDestroyHash(hash);
            if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
        }
    } handles{algorithm, hash};
    QByteArray digest(32, Qt::Uninitialized);
    auto fail = [&](NTSTATUS status) {
        if (error) *error = QStringLiteral("Windows SHA-256 failed (0x%1).")
            .arg(static_cast<quint32>(status), 8, 16, QLatin1Char('0'));
    };
    NTSTATUS status = BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
    if (status < 0) { fail(status); return {}; }
    status = BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0);
    if (status < 0) { fail(status); return {}; }
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(1024 * 1024);
        if (chunk.isEmpty() && file.error() != QFile::NoError) {
            if (error) *error = file.errorString();
            return {};
        }
        status = BCryptHashData(hash, reinterpret_cast<PUCHAR>(
            const_cast<char*>(chunk.constData())), static_cast<ULONG>(chunk.size()), 0);
        if (status < 0) { fail(status); return {}; }
    }
    status = BCryptFinishHash(hash, reinterpret_cast<PUCHAR>(digest.data()),
                              static_cast<ULONG>(digest.size()), 0);
    if (status < 0) { fail(status); return {}; }
    return QString::fromLatin1(digest.toHex());
#else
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
#endif
}

VerificationInputs configVerificationInputs(const GameConfig& config, const QString& gameDir) {
    return {GameConfig::resolvePath(gameDir, config.iso()),
            GameConfig::resolvePath(gameDir, config.bootElf()), QDir(gameDir).absolutePath()};
}

VerificationInputs wizardVerificationInputs(const GameConfig& config, const QString& gameDir,
                                             const QString& iso) {
    auto inputs = configVerificationInputs(config, gameDir);
    inputs.iso = iso;
    return inputs;
}

VerificationResult verifyFiles(const ExpectedHashes& expected, const VerificationInputs& inputs) {
    VerificationResult result;
    const bool profile = expected.complete();
    auto addFile = [&](const QString& name, const QString& path, const QString& hash) {
        FileResult item{name, path, {}, FileState::Ok};
        if (!profile) {
            item.state = FileState::UnsupportedProfile;
            item.message = "Поддерживаемый профиль отсутствует; запуск запрещён.";
        } else if (path.isEmpty() || !QFileInfo(path).isFile()) {
            item.state = FileState::Missing;
            item.message = "Файл не найден.";
        } else if (name == "ISO" && hash == inputs.cachedIsoHash &&
                   !inputs.cachedIsoPath.isEmpty()) {
            const QFileInfo info(path);
            if (QDir::cleanPath(info.absoluteFilePath()) == inputs.cachedIsoPath &&
                info.size() == inputs.cachedIsoSize &&
                info.lastModified().toMSecsSinceEpoch() == inputs.cachedIsoMtime) {
                item.message = "Проверка пройдена.";
                result.files.push_back(item);
                return;
            }
        }
        if (item.state == FileState::Ok) {
            QString error;
            const QString actual = sha256File(path, &error);
            if (actual.isEmpty()) { item.state = FileState::Missing; item.message = error; }
            else if (actual != hash) { item.state = FileState::Mismatch; item.message = "Файл не соответствует поддерживаемому профилю."; }
            else item.message = "Проверка пройдена.";
        }
        result.files.push_back(item);
    };
    addFile("ISO", inputs.iso, expected.iso);
    addFile("boot.elf", inputs.bootElf, expected.elf);
    result.ready = profile && std::all_of(result.files.cbegin(), result.files.cend(),
        [](const FileResult& item) { return item.state == FileState::Ok; });
    return result;
}

bool extractElfFromIso(const QString& isoPath, const QString& destinationPath,
                       const QString& expectedElfSha256, QString* error) {
    constexpr qint64 offset = 287 * 2048;
    constexpr qint64 size = 4873284;
    if (!validHash(expectedElfSha256)) {
        if (error) *error = "Некорректный ожидаемый SHA-256 boot.elf.";
        return false;
    }
    if (destinationPath.isEmpty() || samePath(isoPath, destinationPath)) {
        if (error) *error = "Нельзя перезаписать ISO при извлечении boot.elf.";
        return false;
    }
    QFile iso(isoPath);
    if (!iso.open(QIODevice::ReadOnly)) {
        if (error) *error = "Не удалось открыть ISO для извлечения boot.elf: " + iso.errorString();
        return false;
    }
    if (iso.size() < offset + size || !iso.seek(offset)) {
        if (error) *error = "ISO слишком короткий или не удалось прочитать boot.elf.";
        return false;
    }
    const QByteArray elf = iso.read(size);
    if (elf.size() != size) {
        if (error) *error = "Не удалось полностью прочитать boot.elf из ISO.";
        return false;
    }
    if (!elf.startsWith(QByteArray("\x7f" "ELF\x01\x01\x01", 7))) {
        if (error) *error = "В ISO по ожидаемому смещению отсутствует корректный ELF.";
        return false;
    }
    if (QString::fromLatin1(QCryptographicHash::hash(elf, QCryptographicHash::Sha256).toHex()) != expectedElfSha256) {
        if (error) *error = "Извлечённый boot.elf не соответствует поддерживаемому профилю.";
        return false;
    }
    QFileInfo destination(destinationPath);
    if (destinationPath.isEmpty() || !QDir().mkpath(destination.absolutePath())) {
        if (error) *error = "Не удалось создать папку для boot.elf.";
        return false;
    }
    if (destination.isFile() && sha256File(destinationPath) == expectedElfSha256) {
        if (error) error->clear();
        return true;
    }
    QSaveFile output(destinationPath);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly) || output.write(elf) != elf.size() || !output.commit()) {
        if (error) *error = "Не удалось атомарно сохранить boot.elf: " + output.errorString();
        return false;
    }
    if (error) error->clear();
    return true;
}

VerificationResult verifyAndExtract(const ExpectedHashes& expected, const VerificationInputs& inputs) {
    auto result = verifyFiles(expected, inputs);
    if (expected.complete() && result.files.size() == 2 &&
        result.files[0].state == FileState::Ok && result.files[1].state != FileState::Ok &&
        !inputs.bootElf.isEmpty()) {
        QString destination, error;
        if (!safeExtractionDestination(inputs, &destination, &error)) {
            result.files[1].message += " " + error;
        } else if (extractElfFromIso(inputs.iso, destination, expected.elf, &error)) {
            result.files[1] = {"boot.elf", destination, "Файл извлечён из ISO. Проверка пройдена.", FileState::Ok};
        } else {
            result.files[1].message += " " + error;
        }
    }
    result.ready = expected.complete() && std::all_of(result.files.cbegin(), result.files.cend(),
        [](const FileResult& item) { return item.state == FileState::Ok; });
    return result;
}
}
