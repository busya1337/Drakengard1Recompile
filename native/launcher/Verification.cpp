#include "Verification.h"
#include "ExpectedHashes.h"
#include "GameConfig.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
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

    for (const QString& inputPath : {inputs.iso, inputs.bios, inputs.mec, inputs.bootPlan,
                                     inputs.hardwareState}) {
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

struct RomEntry {
    QString name;
    quint32 offset = 0, size = 0, extOffset = 0;
    quint16 extSize = 0;
    bool elf = false;
};

quint16 read16(const QByteArray& data, qsizetype offset) {
    return quint16(quint8(data[offset])) | (quint16(quint8(data[offset + 1])) << 8);
}
quint32 read32(const QByteArray& data, qsizetype offset) {
    return quint32(quint8(data[offset])) | (quint32(quint8(data[offset + 1])) << 8) |
           (quint32(quint8(data[offset + 2])) << 16) | (quint32(quint8(data[offset + 3])) << 24);
}
void append16(QByteArray& data, quint16 value) {
    data.append(char(value)); data.append(char(value >> 8));
}
void append32(QByteArray& data, quint32 value) {
    for (int i = 0; i < 4; ++i) data.append(char(value >> (i * 8)));
}
quint32 aligned16(quint32 value) { return (value + 15u) & ~15u; }

bool parseRomfs(const QByteArray& image, qsizetype tableOffset, QVector<RomEntry>* entries, QString* error) {
    auto reject = [&](const QString& why) { if (error) *error = why; return false; };
    if (image.size() < 64 || image.size() > 16 * 1024 * 1024 ||
        tableOffset < 0 || tableOffset % 16 || tableOffset > image.size() - 64)
        return reject("Некорректная ROMFS структура.");
    quint32 dataOffset = 0, extOffset = 0, tableSize = 0;
    bool terminated = false;
    QSet<QString> names;
    const qsizetype limit = std::min<qsizetype>((image.size() - tableOffset) / 16, 4096);
    for (qsizetype index = 0; index < limit; ++index) {
        const qsizetype pos = tableOffset + index * 16;
        if (tableSize && pos >= tableOffset + tableSize) break;
        const QByteArray raw = image.mid(pos, 16);
        if (raw == QByteArray(16, '\0')) {
            if (!tableSize) return reject("ROMFS завершился до размера ROMDIR.");
            for (qsizetype i = pos; i < tableOffset + tableSize; ++i)
                if (image[i] != '\0') return reject("Данные после ROMDIR terminator.");
            terminated = true;
            break;
        }
        QByteArray nameBytes = raw.left(10);
        const int nul = nameBytes.indexOf('\0');
        if (nul >= 0) {
            for (int i = nul + 1; i < nameBytes.size(); ++i)
                if (nameBytes[i] != '\0') return reject("Некорректное заполнение имени ROMFS.");
            nameBytes.truncate(nul);
        }
        const QString name = QString::fromLatin1(nameBytes);
        static const QRegularExpression validName("^[A-Z0-9_.-]{1,10}$");
        if (!validName.match(name).hasMatch() || name == "." || name == ".." ||
            (names.contains(name) && name != "-")) return reject("Некорректное или повторное имя ROMFS.");
        names.insert(name);
        const quint16 extSize = read16(raw, 10);
        const quint32 size = read32(raw, 12);
        if (index < 3 && name != QStringList{"RESET", "ROMDIR", "EXTINFO"}[index])
            return reject("Обязательные разделы ROMFS отсутствуют или переставлены.");
        if (index == 0 && aligned16(size) != quint32(tableOffset))
            return reject("RESET не указывает на заданный ROMDIR.");
        if (index == 1) {
            tableSize = size;
            if (size < 64 || size % 16 || size > quint32(image.size() - tableOffset) || size > 4096 * 16)
                return reject("Некорректный размер ROMDIR.");
        }
        if (extSize % 4 || dataOffset > quint32(image.size()) || size > quint32(image.size()) - dataOffset)
            return reject("ROMFS extent выходит за границы образа.");
        const QByteArray payload = image.mid(dataOffset, size);
        bool elf = false;
        if (payload.startsWith(QByteArray("\x7f" "ELF", 4))) {
            if (payload.size() < 52 || quint8(payload[4]) != 1 || quint8(payload[5]) != 1 ||
                quint8(payload[6]) != 1 || read16(payload, 18) != 8 || read32(payload, 20) != 1)
                return reject("Неподдерживаемый или повреждённый ELF в ROMFS.");
            elf = true;
        }
        entries->push_back({name, dataOffset, size, extOffset, extSize, elf});
        dataOffset += aligned16(size);
        extOffset += extSize;
    }
    if (!terminated || entries->size() < 3) return reject("Не найден ограниченный ROMDIR terminator.");
    if ((*entries)[1].offset != quint32(tableOffset) ||
        (*entries)[2].offset != quint32(tableOffset) + tableSize ||
        extOffset != (*entries)[2].size)
        return reject("Размещение разделов ROMFS не совпадает.");
    return true;
}

bool entryVersion(const QByteArray& image, const QVector<RomEntry>& entries,
                  const RomEntry& entry, quint16* version, QString* error) {
    qsizetype pos = entries[2].offset + entry.extOffset;
    const qsizetype end = pos + entry.extSize;
    bool found = false;
    *version = 0;
    while (pos < end) {
        if (end - pos < 4) { if (error) *error = "Повреждён EXTINFO."; return false; }
        const quint16 value = read16(image, pos);
        const quint8 length = quint8(image[pos + 2]), kind = quint8(image[pos + 3]);
        if (length % 4 || pos + 4 + length > end) {
            if (error) *error = "Некорректная запись EXTINFO.";
            return false;
        }
        if (kind == 2) {
            if (found) { if (error) *error = "Повторная версия модуля EXTINFO."; return false; }
            *version = value;
            found = true;
        }
        pos += 4 + length;
    }
    return true;
}

bool makeBootPlan(const QByteArray& bios, const QByteArray& update, QByteArray* plan, QString* error) {
    QVector<RomEntry> biosEntries, updateEntries;
    if (!parseRomfs(bios, 0x2740, &biosEntries, error) ||
        !parseRomfs(update, 0, &updateEntries, error)) return false;
    const QList<QByteArray> images{bios, update};
    const QList<QVector<RomEntry>> allEntries{biosEntries, updateEntries};
    int configImage = -1;
    RomEntry config;
    for (int i = 0; i < allEntries.size(); ++i)
        for (const auto& entry : allEntries[i])
            if (entry.name == "IOPBTCONF") { configImage = i; config = entry; }
    if (configImage < 0) { if (error) *error = "IOPBTCONF не найден."; return false; }
    const QByteArray configData = images[configImage].mid(config.offset, config.size);
    const QStringList lines = QString::fromLatin1(configData).split('\n');
    bool gotStart = false;
    quint32 start = 0;
    QStringList names;
    static const QRegularExpression startPattern("^@[0-9a-fA-F]{1,8}$");
    static const QRegularExpression modulePattern("^[A-Z0-9_.-]{1,10}$");
    for (QString line : lines) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#')) continue;
        if (line.startsWith('@')) {
            if (gotStart || !startPattern.match(line).hasMatch()) {
                if (error) *error = "Некорректный адрес старта IOPBTCONF.";
                return false;
            }
            bool ok = false;
            start = line.mid(1).toUInt(&ok, 16);
            if (!ok) { if (error) *error = "Некорректный адрес старта."; return false; }
            gotStart = true;
        } else if (modulePattern.match(line).hasMatch() && line != "." && line != ".." && line != "-") {
            if (names.contains(line)) { if (error) *error = "Повторный модуль IOPBTCONF."; return false; }
            names.push_back(line);
        } else { if (error) *error = "Неподдерживаемая директива IOPBTCONF."; return false; }
    }
    if (!gotStart || start % 16 || start > 0x100000 || names.size() < 2 || names.size() > 128 ||
        names[0] != "SYSMEM" || names[1] != "LOADCORE") {
        if (error) *error = "Неподдерживаемая схема загрузки IOP.";
        return false;
    }
    struct Selected { int image; RomEntry entry; };
    QVector<Selected> selected;
    for (const QString& name : names) {
        bool found = false;
        quint16 bestVersion = 0;
        int bestImage = -1;
        RomEntry best;
        for (int image = 0; image < allEntries.size(); ++image) {
            for (const auto& entry : allEntries[image]) {
                if (entry.name != name) continue;
                quint16 revision = 0;
                if (!entryVersion(images[image], allEntries[image], entry, &revision, error)) return false;
                if (!found || revision > bestVersion || (revision == bestVersion && image > bestImage)) {
                    found = true; bestVersion = revision; bestImage = image; best = entry;
                }
            }
        }
        if (!found || !best.elf) {
            if (error) *error = found ? "Модуль не является поддерживаемым ELF: " + name
                                      : "Не найден модуль: " + name;
            return false;
        }
        selected.push_back({bestImage, best});
    }
    *plan = QByteArray("D1IOP01\0", 8);
    append32(*plan, start);
    append32(*plan, selected.size());
    for (const auto& module : selected) {
        const QByteArray name = module.entry.name.toLatin1();
        plan->append(name.leftJustified(10, '\0'));
        append16(*plan, 0);
        append32(*plan, module.entry.size);
        plan->append(images[module.image].mid(module.entry.offset, module.entry.size));
        if (plan->size() > 512 * 1024) {
            if (error) *error = "План загрузки превышает поддерживаемый размер.";
            return false;
        }
    }
    return true;
}

bool safeDerivedDestination(const VerificationInputs& inputs, const QString& configuredPath,
                            const QString& name, QString* destination, QString* error) {
    auto reject = [&] { if (error) *error = "Генерация разрешена только в data/" + name + " установки."; return false; };
    if (inputs.gameDir.isEmpty()) return reject();
    const QFileInfo gameInfo(inputs.gameDir);
    if (!gameInfo.exists() || !gameInfo.isDir() || gameInfo.isSymLink()) return reject();
    const QString root = QDir::cleanPath(gameInfo.absoluteFilePath());
    const QString canonicalRoot = gameInfo.canonicalFilePath();
    if (root.isEmpty() || canonicalRoot.isEmpty()) return reject();
    const QString dataPath = QDir(root).filePath("data");
    const QFileInfo dataInfo(dataPath);
    if (dataInfo.isSymLink() || (dataInfo.exists() && !dataInfo.isDir())) return reject();
    const QString trusted = QDir(dataPath).filePath(name);
    const Qt::CaseSensitivity sensitivity =
#ifdef Q_OS_WIN
        Qt::CaseInsensitive;
#else
        Qt::CaseSensitive;
#endif
    const QString configured = QDir::cleanPath(QFileInfo(configuredPath).absoluteFilePath());
    if (configured.compare(QDir::cleanPath(trusted), sensitivity) != 0) return reject();
    const QFileInfo targetInfo(trusted);
    if (targetInfo.isSymLink()) return reject();
    if (targetInfo.exists()) {
        std::error_code ec;
        if (std::filesystem::hard_link_count(toFsPath(trusted), ec) > 1 || ec) return reject();
    }
    QStringList avoid{inputs.iso, inputs.bios, inputs.bootElf};
    if (name != "Europe.mec") avoid.push_back(inputs.mec);
    if (name != "boot-plan.bin") avoid.push_back(inputs.bootPlan);
    if (name != "hardware-state.bin") avoid.push_back(inputs.hardwareState);
    for (const QString& other : avoid)
        if (!other.isEmpty() && samePath(trusted, other)) return reject();
    if (!dataInfo.exists() && !QDir().mkpath(dataPath)) return reject();
    const QString canonicalData = QFileInfo(dataPath).canonicalFilePath();
    const QString canonicalRelative = QDir(canonicalRoot).relativeFilePath(canonicalData);
    if (canonicalData.isEmpty() || canonicalRelative.compare("data", sensitivity) != 0) return reject();
    if (destination) *destination = trusted;
    return true;
}

bool writeDerived(const QString& path, const QByteArray& bytes, const QString& hash, QString* error) {
    if (QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()) != hash) {
        if (error) *error = "Сгенерированный файл не соответствует профилю.";
        return false;
    }
    QSaveFile output(path);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size() || !output.commit()) {
        if (error) *error = "Не удалось атомарно сохранить файл: " + output.errorString();
        return false;
    }
    return true;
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
    auto resolve = [&](const QString& path) { return GameConfig::resolvePath(gameDir, path); };
    return {resolve(config.iso()), resolve(config.bios()), resolve(config.mec()),
            resolve(config.bootElf()), resolve(config.bootPlan()), resolve(config.hardwareState()),
            config.bootPlanHash(), config.hardwareHash(), config.biosHash(), config.mecHash(), true,
            QDir(gameDir).absolutePath()};
}

VerificationInputs wizardVerificationInputs(const GameConfig& config, const QString& gameDir,
                                             const QString& iso, const QString& bios) {
    auto inputs = configVerificationInputs(config, gameDir);
    inputs.iso = iso;
    inputs.bios = bios;
    inputs.checkSelectedHashes = false;
    inputs.gameDir = QDir(gameDir).absolutePath();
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
        } else if (name == "ISO" && trustedHash == inputs.cachedIsoHash &&
                   !inputs.cachedIsoPath.isEmpty()) {
            const QFileInfo info(path);
            const QString cleanPath = QDir::cleanPath(info.absoluteFilePath());
            if (cleanPath == inputs.cachedIsoPath && info.size() == inputs.cachedIsoSize &&
                info.lastModified().toMSecsSinceEpoch() == inputs.cachedIsoMtime) {
                item.message = "Проверка пройдена.";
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
        FileResult item{name, {}, "Хэш в config/Drakengard.ini не соответствует профилю.",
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
    if (expected.complete() && result.files.size() >= 6 &&
        result.files[0].state == FileState::Ok && result.files[3].state != FileState::Ok &&
        !inputs.bootElf.isEmpty()) {
        QString destination;
        QString error;
        if (!safeExtractionDestination(inputs, &destination, &error)) {
            result.files[3].message += " " + error;
        } else if (!destination.isEmpty() &&
                   extractElfFromIso(inputs.iso, destination, expected.elf, &error))
            result.files[3] = {"boot.elf", destination, "Файл извлечён из ISO. Проверка пройдена.", FileState::Ok};
        else
            result.files[3].message += " " + error;
    }
    if (expected.complete() && result.files.size() >= 8 &&
        result.files[0].state == FileState::Ok && result.files[1].state == FileState::Ok) {
        QByteArray bios;
        auto readBios = [&] {
            if (!bios.isEmpty()) return true;
            QFile file(inputs.bios);
            if (!file.open(QIODevice::ReadOnly) || file.size() > 16 * 1024 * 1024) return false;
            bios = file.readAll();
            return file.error() == QFile::NoError;
        };
        auto generate = [&](int index, const QString& name, const QByteArray& bytes,
                            const QString& trustedHash, const QString& success) {
            QString destination, error;
            if (!safeDerivedDestination(inputs, result.files[index].path, name, &destination, &error) ||
                !writeDerived(destination, bytes, trustedHash, &error)) {
                result.files[index].message += " " + error;
                return;
            }
            result.files[index] = {result.files[index].name, destination, success, FileState::Ok};
        };
        if (result.files[2].state != FileState::Ok) {
            QString error;
            QByteArray mec;
            QVector<RomEntry> entries;
            if (readBios() && parseRomfs(bios, 0x2740, &entries, &error)) {
                const RomEntry* romver = nullptr;
                for (const auto& entry : entries) if (entry.name == "ROMVER") {
                    if (romver) { error = "Повторная запись ROMVER."; romver = nullptr; break; }
                    romver = &entry;
                }
                if (romver && bios.mid(romver->offset, romver->size).startsWith("0200E"))
                    mec = QByteArray("\x03\x06\x02\x00", 4);
                else if (error.isEmpty()) error = "Поддерживается только ROMVER 0200E.";
            } else if (error.isEmpty()) error = "Не удалось прочитать BIOS.";
            if (mec.isEmpty()) result.files[2].message += " Генерация MEC не выполнена: " + error;
            else generate(2, "Europe.mec", mec, expected.mec,
                          "MEC сгенерирован из BIOS. Проверка пройдена.");
        }
        if (result.files[5].state != FileState::Ok) {
            QByteArray hardware("D1HW001\0", 8);
            for (quint32 value : {2u, 0x1F801450u, 1u, 0x1F801578u, 1u}) append32(hardware, value);
            generate(5, "hardware-state.bin", hardware, expected.hardwareState,
                     "Файл сгенерирован. Проверка пройдена.");
        }
        if (result.files[4].state != FileState::Ok) {
            QString error;
            QByteArray update, plan;
            QFile iso(inputs.iso);
            constexpr qint64 updateOffset = 2704LL * 2048;
            constexpr qint64 updateSize = 269889;
            if (!readBios() || !iso.open(QIODevice::ReadOnly) || iso.size() < updateOffset + updateSize ||
                !iso.seek(updateOffset)) {
                error = "Не удалось прочитать ISO update ROMFS.";
            } else {
                update = iso.read(updateSize);
                if (update.size() != updateSize) error = "ISO update ROMFS обрезан.";
                else makeBootPlan(bios, update, &plan, &error);
            }
            if (plan.isEmpty()) result.files[4].message += " Генерация boot-plan.bin не выполнена: " + error;
            else generate(4, "boot-plan.bin", plan, expected.bootPlan,
                          "План загрузки сгенерирован из BIOS и ISO. Проверка пройдена.");
        }
    }
    result.ready = expected.complete() && std::all_of(result.files.cbegin(), result.files.cend(),
        [](const FileResult& item) { return item.state == FileState::Ok; });
    return result;
}
}
