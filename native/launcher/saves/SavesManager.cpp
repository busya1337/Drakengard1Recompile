#include "SavesManager.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace launcher {
namespace {
constexpr qint64 kCardBytes = 528LL * 16384;
constexpr qsizetype kChunk = 1024 * 1024;
const QByteArray kPs2Signature("Sony PS2 Memory Card Format");

QString reasonToken(BackupReason reason)
{
    switch (reason) {
    case BackupReason::Manual: return "manual";
    case BackupReason::AutoLaunch: return "auto-launch";
    case BackupReason::AutoImport: return "auto-import";
    case BackupReason::AutoRestore: return "auto-restore";
    case BackupReason::BeforeUpdate: return "before-update";
    }
    return {};
}

QString reasonLabel(BackupReason reason)
{
    switch (reason) {
    case BackupReason::Manual: return QStringLiteral("Ручная копия");
    case BackupReason::AutoLaunch: return QStringLiteral("Перед запуском");
    case BackupReason::AutoImport: return QStringLiteral("Перед импортом");
    case BackupReason::AutoRestore: return QStringLiteral("Перед восстановлением");
    case BackupReason::BeforeUpdate: return QStringLiteral("Перед обновлением");
    }
    return QStringLiteral("Копия");
}

bool parseReason(const QString& token, BackupReason* reason)
{
    for (const auto candidate : {BackupReason::Manual, BackupReason::AutoLaunch,
                                 BackupReason::AutoImport, BackupReason::AutoRestore,
                                 BackupReason::BeforeUpdate}) {
        if (reasonToken(candidate) == token) {
            *reason = candidate;
            return true;
        }
    }
    return false;
}

QString ioError(const QString& operation, const QString& path, const QString& detail)
{
    return QStringLiteral("%1 «%2»: %3").arg(operation, path, detail);
}

bool occupied(const QString& path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

QString canonicalOrAbsolute(const QString& path)
{
    const QFileInfo info(path);
    const QString canonical = info.canonicalFilePath();
    return QDir::cleanPath(canonical.isEmpty() ? info.absoluteFilePath() : canonical);
}

bool ensureDirectory(const QString& path, QString* error)
{
    if (QDir().mkpath(path))
        return true;
    *error = QStringLiteral("Не удалось создать папку «%1»").arg(path);
    return false;
}

class MutationLocks {
public:
    bool acquire(QStringList directories, QString* error)
    {
        for (const auto& directory : directories) {
            if (!ensureDirectory(directory, error))
                return false;
        }
        std::sort(directories.begin(), directories.end(), [](const auto& a, const auto& b) {
            return canonicalOrAbsolute(a) < canonicalOrAbsolute(b);
        });
        directories.erase(std::unique(directories.begin(), directories.end(), [](const auto& a, const auto& b) {
            return canonicalOrAbsolute(a) == canonicalOrAbsolute(b);
        }), directories.end());
        for (const auto& directory : directories) {
            const QString lockPath = QDir(directory).filePath(QStringLiteral(".drakengard-saves.lock"));
            if (QFileInfo(lockPath).isSymLink()) {
                *error = QStringLiteral("Недопустимый файл блокировки «%1»").arg(lockPath);
                return false;
            }
            auto lock = std::make_unique<QLockFile>(lockPath);
            lock->setStaleLockTime(0);
            if (!lock->tryLock(0)) {
                *error = QStringLiteral("Ресурс занят другой операцией: «%1»").arg(directory);
                return false;
            }
            m_locks.push_back(std::move(lock));
        }
        return true;
    }

private:
    std::vector<std::unique_ptr<QLockFile>> m_locks;
};

bool writeStream(QFileDevice& input, QFileDevice& output, const QString& sourcePath,
                 const QString& targetPath, const QString& expectedHash, qint64 expectedSize,
                 QString* error)
{
    if (input.size() != expectedSize) {
        *error = QStringLiteral("Размер исходного файла изменился");
        return false;
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 written = 0;
    while (!input.atEnd()) {
        const QByteArray chunk = input.read(kChunk);
        if (chunk.isEmpty() && input.error() != QFileDevice::NoError) {
            *error = ioError(QStringLiteral("Ошибка чтения"), sourcePath, input.errorString());
            return false;
        }
        if (chunk.isEmpty())
            break;
        hash.addData(chunk);
        if (output.write(chunk) != chunk.size()) {
            *error = ioError(QStringLiteral("Ошибка записи"), targetPath, output.errorString());
            return false;
        }
        written += chunk.size();
    }
    if (written != expectedSize || input.size() != expectedSize ||
        hash.result().toHex() != expectedHash.toLatin1()) {
        *error = QStringLiteral("Контрольная сумма или размер исходного файла не совпадает");
        return false;
    }
    return true;
}

bool copyAtomic(const QString& source, const QString& target, const QString& expectedHash,
                qint64 expectedSize, bool replace, QString* error)
{
    QFileInfo targetInfo(target);
    if (targetInfo.isSymLink()) {
        *error = QStringLiteral("Целевой путь является символической ссылкой");
        return false;
    }
    if (!ensureDirectory(targetInfo.absolutePath(), error))
        return false;
    if (!replace && occupied(target)) {
        *error = QStringLiteral("Файл назначения уже существует");
        return false;
    }
    QFile input(source);
    if (!input.open(QIODevice::ReadOnly)) {
        *error = ioError(QStringLiteral("Не удалось открыть файл"), source, input.errorString());
        return false;
    }
    if (replace) {
        QSaveFile output(target);
        output.setDirectWriteFallback(false);
        if (!output.open(QIODevice::WriteOnly)) {
            *error = ioError(QStringLiteral("Не удалось создать файл"), target, output.errorString());
            return false;
        }
        if (!writeStream(input, output, source, target, expectedHash, expectedSize, error)) {
            input.close();
            output.cancelWriting();
            return false;
        }
        input.close();
        if (!output.commit()) {
            *error = ioError(QStringLiteral("Не удалось сохранить файл"), target, output.errorString());
            return false;
        }
        return true;
    }

    const QString temp = targetInfo.dir().filePath(QStringLiteral(".%1.%2.tmp")
        .arg(targetInfo.fileName(), QUuid::createUuid().toString(QUuid::Id128)));
    QFile output(temp);
    if (!output.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        *error = ioError(QStringLiteral("Не удалось создать временный файл"), temp, output.errorString());
        return false;
    }
    const bool copied = writeStream(input, output, source, temp, expectedHash, expectedSize, error) &&
                        output.flush();
    input.close();
    output.close();
    if (!copied) {
        if (error->isEmpty())
            *error = ioError(QStringLiteral("Ошибка записи"), temp, output.errorString());
        QFile::remove(temp);
        return false;
    }
    if (occupied(target) || !QFile::rename(temp, target)) {
        *error = QStringLiteral("Файл назначения уже существует или не удалось завершить запись");
        QFile::remove(temp);
        return false;
    }
    return true;
}

bool writeMetadata(const QString& path, const BackupEntry& entry, bool replace, QString* error)
{
    const QJsonObject json{
        {QStringLiteral("schema"), 1},
        {QStringLiteral("id"), entry.id},
        {QStringLiteral("created"), entry.created.toUTC().toString(Qt::ISODateWithMs)},
        {QStringLiteral("reason"), reasonToken(entry.reason)},
        {QStringLiteral("name"), entry.name},
        {QStringLiteral("manual"), entry.manual},
        {QStringLiteral("sha256"), entry.sha256},
        {QStringLiteral("size"), static_cast<double>(entry.size)},
        {QStringLiteral("validCard"), entry.validCard}
    };
    const QByteArray data = QJsonDocument(json).toJson(QJsonDocument::Compact);
    if (replace) {
        QSaveFile file(path);
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
            *error = ioError(QStringLiteral("Не удалось записать метаданные"), path, file.errorString());
            file.cancelWriting();
            return false;
        }
        return true;
    }
    const QFileInfo targetInfo(path);
    const QString temp = targetInfo.dir().filePath(QStringLiteral(".%1.%2.tmp")
        .arg(targetInfo.fileName(), QUuid::createUuid().toString(QUuid::Id128)));
    QFile file(temp);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        *error = ioError(QStringLiteral("Не удалось записать метаданные"), temp, file.errorString());
        return false;
    }
    if (file.write(data) != data.size() || !file.flush()) {
        *error = ioError(QStringLiteral("Не удалось записать метаданные"), temp, file.errorString());
        file.close();
        QFile::remove(temp);
        return false;
    }
    file.close();
    if (occupied(path) || !QFile::rename(temp, path)) {
        *error = QStringLiteral("Не удалось завершить запись метаданных «%1»").arg(path);
        QFile::remove(temp);
        return false;
    }
    return true;
}

bool directChildOf(const QString& path, const QString& directory)
{
    const QFileInfo info(path);
    const QFileInfo parent(info.absolutePath());
    const QFileInfo root(directory);
    return !info.isSymLink() && parent.canonicalFilePath() == root.canonicalFilePath();
}

bool readEntry(const QString& metadataPath, const QString& backupsDir, BackupEntry* entry, QString* warning)
{
    const QFileInfo metaInfo(metadataPath);
    const QString id = metaInfo.completeBaseName();
    static const QRegularExpression safeId(QStringLiteral("^[0-9]{8}T[0-9]{6}Z-[a-z-]+(?:-[0-9]+)?$"));
    if (!safeId.match(id).hasMatch() || !directChildOf(metadataPath, backupsDir)) {
        *warning = QStringLiteral("Небезопасный путь метаданных «%1»").arg(metaInfo.fileName());
        return false;
    }
    QFile file(metadataPath);
    if (!file.open(QIODevice::ReadOnly)) {
        *warning = ioError(QStringLiteral("Не удалось прочитать метаданные"), metadataPath, file.errorString());
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    const QJsonObject json = doc.object();
    BackupReason reason;
    const QString hash = json.value(QStringLiteral("sha256")).toString();
    const QString backupPath = QDir(backupsDir).filePath(id + QStringLiteral(".ps2"));
    const QJsonValue sizeValue = json.value(QStringLiteral("size"));
    const double sizeNumber = sizeValue.toDouble(-1);
    const bool manual = json.value(QStringLiteral("manual")).toBool();
    if (parseError.error != QJsonParseError::NoError || !doc.isObject() ||
        json.value(QStringLiteral("schema")).toInt() != 1 ||
        json.value(QStringLiteral("id")).toString() != id ||
        !parseReason(json.value(QStringLiteral("reason")).toString(), &reason) ||
        (manual != (reason == BackupReason::Manual)) ||
        !QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(hash).hasMatch() ||
        !json.value(QStringLiteral("created")).isString() ||
        !sizeValue.isDouble() || sizeNumber < 0 || sizeNumber > kCardBytes ||
        std::floor(sizeNumber) != sizeNumber ||
        !json.value(QStringLiteral("name")).isString() ||
        !json.value(QStringLiteral("manual")).isBool() ||
        !json.value(QStringLiteral("validCard")).isBool() ||
        !QFileInfo(backupPath).isFile() || !directChildOf(backupPath, backupsDir)) {
        *warning = QStringLiteral("Повреждённые или неполные метаданные «%1»").arg(metaInfo.fileName());
        return false;
    }
    const qint64 size = static_cast<qint64>(sizeNumber);
    const bool validCard = json.value(QStringLiteral("validCard")).toBool();
    if ((validCard && size != kCardBytes) || QFileInfo(backupPath).size() != size) {
        *warning = QStringLiteral("Размер копии «%1» не совпадает с метаданными").arg(id);
        return false;
    }
    QString hashError;
    if (SavesManager::sha256File(backupPath, &hashError) != hash) {
        *warning = QStringLiteral("Контрольная сумма копии «%1» не совпадает").arg(id);
        return false;
    }
    if (validCard && !SavesManager::validateCard(backupPath).ok) {
        *warning = QStringLiteral("Формат копии «%1» не совпадает с PS2").arg(id);
        return false;
    }
    entry->id = id;
    entry->backupPath = backupPath;
    entry->metadataPath = metadataPath;
    entry->created = QDateTime::fromString(json.value(QStringLiteral("created")).toString(), Qt::ISODateWithMs);
    if (!entry->created.isValid())
        entry->created = QDateTime::fromString(json.value(QStringLiteral("created")).toString(), Qt::ISODate);
    entry->reason = reason;
    entry->reasonLabel = reasonLabel(reason);
    entry->name = json.value(QStringLiteral("name")).toString();
    entry->manual = manual;
    entry->sha256 = hash;
    entry->size = size;
    entry->validCard = validCard;
    if (!entry->created.isValid()) {
        *warning = QStringLiteral("Некорректная дата копии «%1»").arg(id);
        return false;
    }
    return true;
}

bool verifyEntry(const QString& backupsDir, const BackupEntry& expected, BackupEntry* verified,
                 QString* error)
{
    static const QRegularExpression safeId(QStringLiteral("^[0-9]{8}T[0-9]{6}Z-[a-z-]+(?:-[0-9]+)?$"));
    if (!safeId.match(expected.id).hasMatch()) {
        *error = QStringLiteral("Недопустимый идентификатор резервной копии");
        return false;
    }
    const QString expectedCard = QDir(backupsDir).filePath(expected.id + QStringLiteral(".ps2"));
    const QString expectedMetadata = QDir(backupsDir).filePath(expected.id + QStringLiteral(".json"));
    if ((!expected.backupPath.isEmpty() &&
         canonicalOrAbsolute(expected.backupPath) != canonicalOrAbsolute(expectedCard)) ||
        (!expected.metadataPath.isEmpty() &&
         canonicalOrAbsolute(expected.metadataPath) != canonicalOrAbsolute(expectedMetadata))) {
        *error = QStringLiteral("Пути резервной копии не совпадают с её идентификатором");
        return false;
    }
    QString warning;
    if (!readEntry(expectedMetadata,
                   backupsDir, verified, &warning) ||
        verified->sha256 != expected.sha256 || verified->size != expected.size ||
        verified->validCard != expected.validCard) {
        *error = warning.isEmpty() ? QStringLiteral("Проверка резервной копии не пройдена") : warning;
        return false;
    }
    return true;
}

void prune(const QString& backupsDir, int autoLimit, const QSet<QString>& protectedIds, QString* warning);

OperationResult backupRaw(const QString& source, const QString& backupsDir, BackupReason reason,
                          const QString& customName, int autoLimit, bool acceptInvalid,
                          bool doPrune, const QSet<QString>& protectedIds = {})
{
    OperationResult result;
    QFileInfo sourceInfo(source);
    if (sourceInfo.isSymLink() || !sourceInfo.isFile() || !sourceInfo.isReadable()) {
        result.error = QStringLiteral("Файл карты недоступен для чтения или является ссылкой");
        return result;
    }
    const CardCheck check = SavesManager::validateCard(source);
    if (!check.ok && !acceptInvalid) {
        result.error = check.error;
        return result;
    }
    if (!check.ok && sourceInfo.size() > kCardBytes) {
        result.error = QStringLiteral("Повреждённая карта превышает допустимый размер резервной копии");
        return result;
    }
    QString hashError;
    const QString hash = SavesManager::sha256File(source, &hashError);
    if (hash.isEmpty()) {
        result.error = hashError;
        return result;
    }
    SavesManager manager(backupsDir);
    const auto existing = manager.listBackups();
    const bool wantsManual = reason == BackupReason::Manual;
    for (const auto& found : existing) {
        if (found.sha256 != hash || found.size != sourceInfo.size())
            continue;
        BackupEntry entry = found;
        if (wantsManual && !entry.manual) {
            entry.manual = true;
            entry.reason = BackupReason::Manual;
            entry.reasonLabel = reasonLabel(entry.reason);
            const QString name = customName.trimmed().left(80);
            if (!name.isEmpty())
                entry.name = name;
            if (!writeMetadata(entry.metadataPath, entry, true, &result.error))
                return result;
            BackupEntry checked;
            if (!verifyEntry(backupsDir, entry, &checked, &result.error))
                return result;
            entry = checked;
        }
        result.ok = true;
        result.skippedDuplicate = true;
        result.backup = entry;
        return result;
    }
    if (!ensureDirectory(backupsDir, &result.error))
        return result;
    const QDateTime created = QDateTime::currentDateTimeUtc();
    const QString base = created.toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'-")) + reasonToken(reason);
    QString id = base;
    int suffix = 1;
    while (occupied(QDir(backupsDir).filePath(id + QStringLiteral(".ps2"))) ||
           occupied(QDir(backupsDir).filePath(id + QStringLiteral(".json"))))
        id = base + QStringLiteral("-%1").arg(suffix++);
    BackupEntry entry;
    entry.id = id;
    entry.backupPath = QDir(backupsDir).filePath(id + QStringLiteral(".ps2"));
    entry.metadataPath = QDir(backupsDir).filePath(id + QStringLiteral(".json"));
    entry.created = created;
    entry.reason = reason;
    entry.reasonLabel = reasonLabel(reason);
    entry.manual = reason == BackupReason::Manual;
    entry.name = customName.trimmed().left(80);
    if (entry.name.isEmpty())
        entry.name = reasonLabel(reason);
    entry.sha256 = hash;
    entry.size = sourceInfo.size();
    entry.validCard = check.ok;
    if (!copyAtomic(source, entry.backupPath, hash, entry.size, false, &result.error))
        return result;
    if (!writeMetadata(entry.metadataPath, entry, false, &result.error))
        return result;
    BackupEntry checked;
    if (!verifyEntry(backupsDir, entry, &checked, &result.error))
        return result;
    result.ok = true;
    result.backup = checked;
    if (doPrune && !entry.manual && autoLimit >= 0) {
        QSet<QString> protectedNow = protectedIds;
        protectedNow.insert(entry.id);
        prune(backupsDir, autoLimit, protectedNow, &result.warning);
    }
    return result;
}

bool removeStagedPair(const BackupEntry& entry, QString* warning)
{
    const QString stagedMetadata = entry.metadataPath + QStringLiteral(".deleting");
    const QString stagedBackup = entry.backupPath + QStringLiteral(".deleting");
    auto rollback = [](const QString& staged, const QString& original) {
        return !QFileInfo::exists(staged) ||
               (!occupied(original) && QFile::rename(staged, original));
    };
    auto fail = [&] {
        if (!warning->isEmpty()) *warning += QStringLiteral("; ");
        *warning += QStringLiteral("Не удалось безопасно удалить копию «%1»").arg(entry.id);
        return false;
    };
    QFile metadata(entry.metadataPath);
    if (!metadata.open(QIODevice::ReadOnly))
        return fail();
    const QByteArray metadataBytes = metadata.readAll();
    const bool readFailed = metadata.error() != QFileDevice::NoError;
    metadata.close();
    if (readFailed)
        return fail();
    if (!QFile::rename(entry.metadataPath, stagedMetadata))
        return fail();
    if (!QFile::rename(entry.backupPath, stagedBackup)) {
        const bool restored = rollback(stagedMetadata, entry.metadataPath);
        fail();
        if (!restored) *warning += QStringLiteral(" (метаданные остались во временном файле)");
        return false;
    }
    if (!QFile::remove(stagedMetadata)) {
        const bool metadataRestored = rollback(stagedMetadata, entry.metadataPath);
        const bool backupRestored = rollback(stagedBackup, entry.backupPath);
        fail();
        if (!metadataRestored || !backupRestored)
            *warning += QStringLiteral(" (не все файлы удалось вернуть на место)");
        return false;
    }
    if (!QFile::remove(stagedBackup)) {
        const bool backupRestored = rollback(stagedBackup, entry.backupPath);
        bool metadataRestored = false;
        if (backupRestored) {
            QSaveFile restoreMetadata(entry.metadataPath);
            restoreMetadata.setDirectWriteFallback(false);
            metadataRestored = restoreMetadata.open(QIODevice::WriteOnly) &&
                               restoreMetadata.write(metadataBytes) == metadataBytes.size() &&
                               restoreMetadata.commit();
            if (!metadataRestored)
                restoreMetadata.cancelWriting();
        }
        fail();
        if (!backupRestored || !metadataRestored)
            *warning += QStringLiteral(" (не все файлы удалось вернуть на место)");
        return false;
    }
    return true;
}

void prune(const QString& backupsDir, int autoLimit, const QSet<QString>& protectedIds, QString* warning)
{
    auto entries = SavesManager(backupsDir).listBackups();
    QVector<BackupEntry> automatic;
    for (const auto& item : entries)
        if (!item.manual)
            automatic.append(item);
    int excess = automatic.size() - autoLimit;
    for (qsizetype i = automatic.size() - 1; i >= 0 && excess > 0; --i) {
        if (protectedIds.contains(automatic[i].id))
            continue;
        if (!removeStagedPair(automatic[i], warning))
            break;
        --excess;
    }
}

void importCandidates(const QString& folder, QStringList* valid)
{
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QFileInfo info(path);
        const QString suffix = info.suffix().toLower();
        if (info.isSymLink() || (suffix != QStringLiteral("ps2") && suffix != QStringLiteral("mcd")))
            continue;
        const auto check = SavesManager::validateCard(path);
        if (check.ok)
            valid->append(path);
    }
}
} // namespace

SavesManager::SavesManager(QString backupsDir) : m_backupsDir(QDir::cleanPath(std::move(backupsDir))) {}

qint64 SavesManager::cardBytes() { return kCardBytes; }

bool SavesManager::isCardInUse(const QString& cardPath)
{
    const QFileInfo cardInfo(cardPath);
    const QString canonical = cardInfo.canonicalFilePath();
    const QString base = QDir::cleanPath(canonical.isEmpty() ? cardInfo.absoluteFilePath() : canonical);
    const QString lockPath = base + QStringLiteral(".drakengard.lock");
#ifdef _WIN32
    const QString native = QDir::toNativeSeparators(lockPath);
    HANDLE handle = CreateFileW(reinterpret_cast<const wchar_t*>(native.utf16()),
                                GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
        return false;
    }
    const DWORD error = GetLastError();
    return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION;
#else
    const QByteArray native = QFile::encodeName(lockPath);
    const int fd = ::open(native.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return errno != ENOENT;
    struct stat status {};
    if (::fstat(fd, &status) != 0 || !S_ISREG(status.st_mode)) {
        ::close(fd);
        return true;
    }
    if (::flock(fd, LOCK_EX | LOCK_NB) == 0) {
        ::flock(fd, LOCK_UN);
        ::close(fd);
        return false;
    }
    const int error = errno;
    ::close(fd);
    return error == EWOULDBLOCK || error == EAGAIN;
#endif
}

CardCheck SavesManager::validateCard(const QString& path)
{
    const QFileInfo info(path);
    if (info.isSymLink())
        return {false, info.size(), QStringLiteral("Символическая ссылка не является картой")};
    if (!info.exists())
        return {false, 0, QStringLiteral("Файл карты не найден")};
    if (!info.isFile())
        return {false, 0, QStringLiteral("Путь не является файлом")};
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {false, info.size(), QStringLiteral("Файл карты недоступен для чтения")};
    const qint64 size = file.size();
    if (size != cardBytes())
        return {false, size, QStringLiteral("Неверный размер карты PS2")};
    const QByteArray signature = file.read(kPs2Signature.size());
    if (signature == kPs2Signature)
        return {true, size, {}};
    if (!file.seek(0))
        return {false, size, QStringLiteral("Не удалось проверить формат карты")};
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(kChunk);
        if (chunk.isEmpty() && file.error() != QFileDevice::NoError)
            return {false, size, QStringLiteral("Ошибка чтения карты")};
        for (const char byte : chunk)
            if (static_cast<unsigned char>(byte) != 0xff)
                return {false, size, QStringLiteral("Неизвестный формат карты PS2")};
    }
    return {true, size, {}};
}

QString SavesManager::sha256File(const QString& path, QString* error)
{
    if (error) error->clear();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = ioError(QStringLiteral("Не удалось прочитать файл"), path, file.errorString());
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        const QByteArray chunk = file.read(kChunk);
        if (chunk.isEmpty() && file.error() != QFileDevice::NoError) {
            if (error) *error = ioError(QStringLiteral("Ошибка чтения"), path, file.errorString());
            return {};
        }
        if (chunk.isEmpty()) break;
        hash.addData(chunk);
    }
    return QString::fromLatin1(hash.result().toHex());
}

OperationResult SavesManager::createBackup(const QString& cardPath, BackupReason reason,
                                           const QString& customName, bool manual, int autoLimit)
{
    OperationResult result;
    if (manual) reason = BackupReason::Manual;
    MutationLocks locks;
    if (!locks.acquire({m_backupsDir}, &result.error))
        return result;
    result = backupRaw(cardPath, m_backupsDir, reason, customName, autoLimit, false, true);
    return result;
}

OperationResult SavesManager::deleteBackup(const BackupEntry& entry)
{
    OperationResult result;
    static const QRegularExpression safeId(QStringLiteral("^[0-9]{8}T[0-9]{6}Z-[a-z-]+(?:-[0-9]+)?$"));
    if (!safeId.match(entry.id).hasMatch() || entry.backupPath.isEmpty() ||
        entry.metadataPath.isEmpty()) {
        result.error = QStringLiteral("Недопустимый идентификатор или путь резервной копии");
        return result;
    }
    MutationLocks locks;
    if (!locks.acquire({m_backupsDir}, &result.error))
        return result;
    BackupEntry verified;
    if (!verifyEntry(m_backupsDir, entry, &verified, &result.error))
        return result;
    if (verified.id != entry.id || verified.sha256 != entry.sha256 || verified.size != entry.size ||
        verified.created != entry.created || verified.reason != entry.reason ||
        verified.name != entry.name || verified.manual != entry.manual ||
        verified.validCard != entry.validCard) {
        result.error = QStringLiteral("Данные резервной копии изменились");
        return result;
    }
    if (!removeStagedPair(verified, &result.warning)) {
        result.error = result.warning;
        result.warning.clear();
        return result;
    }
    result.ok = true;
    result.backup = verified;
    return result;
}

QVector<BackupEntry> SavesManager::listBackups(QStringList* warnings) const
{
    QVector<BackupEntry> entries;
    QDir dir(m_backupsDir);
    if (!dir.exists()) return entries;
    const auto files = dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    QSet<QString> paired;
    for (const auto& file : files) {
        BackupEntry entry;
        QString warning;
        if (readEntry(file.absoluteFilePath(), m_backupsDir, &entry, &warning)) {
            paired.insert(entry.id);
            entries.append(entry);
        } else if (warnings) {
            warnings->append(warning);
        }
    }
    const auto images = dir.entryInfoList({QStringLiteral("*.ps2")}, QDir::Files, QDir::Name);
    for (const auto& image : images)
        if (!paired.contains(image.completeBaseName()) && warnings)
            warnings->append(QStringLiteral("Копия «%1» без действующих метаданных пропущена").arg(image.fileName()));
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
        return a.created > b.created;
    });
    return entries;
}

OperationResult SavesManager::restoreBackup(const BackupEntry& backup, const QString& activeCardPath)
{
    OperationResult result;
    static const QRegularExpression safeId(QStringLiteral("^[0-9]{8}T[0-9]{6}Z-[a-z-]+(?:-[0-9]+)?$"));
    if (!safeId.match(backup.id).hasMatch()) {
        result.error = QStringLiteral("Недопустимый идентификатор резервной копии");
        return result;
    }
    if (QFileInfo(activeCardPath).isSymLink() ||
        canonicalOrAbsolute(activeCardPath) == canonicalOrAbsolute(backup.backupPath)) {
        result.error = QStringLiteral("Исходный и целевой файлы совпадают или целевой путь является ссылкой");
        return result;
    }
    const QString activeDir = QFileInfo(activeCardPath).absolutePath();
    MutationLocks locks;
    if (!locks.acquire({m_backupsDir, activeDir}, &result.error))
        return result;
    BackupEntry verified;
    if (!verifyEntry(m_backupsDir, backup, &verified, &result.error) ||
        !verified.validCard || verified.size != cardBytes()) {
        if (result.error.isEmpty()) result.error = QStringLiteral("Некорректный образ карты");
        return result;
    }
    QString safetyId;
    if (occupied(activeCardPath)) {
        auto safety = backupRaw(activeCardPath, m_backupsDir, BackupReason::AutoRestore, {}, 10,
                                true, false);
        if (!safety.ok) {
            result.error = QStringLiteral("Не удалось сохранить текущую карту: %1").arg(safety.error);
            return result;
        }
        safetyId = safety.backup.id;
        result.warning = safety.warning;
        BackupEntry safetyCheck;
        if (!verifyEntry(m_backupsDir, safety.backup, &safetyCheck, &result.error) ||
            safetyCheck.validCard != safety.backup.validCard) {
            return result;
        }
    }
    if (!copyAtomic(verified.backupPath, activeCardPath, verified.sha256, verified.size, true, &result.error))
        return result;
    QSet<QString> protectedIds{verified.id};
    if (!safetyId.isEmpty()) protectedIds.insert(safetyId);
    prune(m_backupsDir, 10, protectedIds, &result.warning);
    result.ok = true;
    result.backup = verified;
    return result;
}

OperationResult SavesManager::importCard(const QString& sourcePath, const QString& activeCardPath)
{
    OperationResult result;
    QString actualSource = sourcePath;
    if (QFileInfo(sourcePath).isDir()) {
        QStringList valid;
        importCandidates(sourcePath, &valid);
        if (valid.size() != 1) {
            result.error = valid.isEmpty()
                ? (QFileInfo(QDir(sourcePath).filePath(QStringLiteral("_pcsx2_superblock"))).exists()
                    ? QStringLiteral("Формат папки PCSX2 не поддерживается; выберите raw-образ .ps2/.mcd")
                    : QStringLiteral("В папке не найдено допустимых образов .ps2/.mcd"))
                : QStringLiteral("В папке найдено несколько карт: %1").arg(valid.join(QStringLiteral(", ")));
            return result;
        }
        actualSource = valid.first();
    }
    const auto sourceCheck = validateCard(actualSource);
    if (!sourceCheck.ok) {
        result.error = sourceCheck.error;
        return result;
    }
    if (canonicalOrAbsolute(actualSource) == canonicalOrAbsolute(activeCardPath) ||
        QFileInfo(activeCardPath).isSymLink()) {
        result.error = QStringLiteral("Исходный и целевой файлы совпадают или целевой путь является ссылкой");
        return result;
    }
    const QString activeDir = QFileInfo(activeCardPath).absolutePath();
    MutationLocks locks;
    if (!locks.acquire({m_backupsDir, activeDir}, &result.error))
        return result;
    QString hashError;
    const QString hash = sha256File(actualSource, &hashError);
    if (hash.isEmpty()) {
        result.error = hashError;
        return result;
    }
    QString safetyId;
    if (occupied(activeCardPath)) {
        auto safety = backupRaw(activeCardPath, m_backupsDir, BackupReason::AutoImport, {}, 10,
                                true, false);
        if (!safety.ok) {
            result.error = QStringLiteral("Не удалось сохранить текущую карту: %1").arg(safety.error);
            return result;
        }
        safetyId = safety.backup.id;
        result.warning = safety.warning;
        BackupEntry safetyCheck;
        if (!verifyEntry(m_backupsDir, safety.backup, &safetyCheck, &result.error) ||
            safetyCheck.validCard != safety.backup.validCard)
            return result;
    }
    if (!copyAtomic(actualSource, activeCardPath, hash, sourceCheck.size, true, &result.error))
        return result;
    QSet<QString> protectedIds;
    if (!safetyId.isEmpty()) protectedIds.insert(safetyId);
    const auto backups = listBackups();
    for (const auto& entry : backups)
        if (canonicalOrAbsolute(entry.backupPath) == canonicalOrAbsolute(actualSource))
            protectedIds.insert(entry.id);
    prune(m_backupsDir, 10, protectedIds, &result.warning);
    result.ok = true;
    return result;
}

OperationResult SavesManager::exportCard(const QString& activeCardPath, const QString& destinationPath,
                                         bool overwrite)
{
    OperationResult result;
    const auto check = validateCard(activeCardPath);
    if (!check.ok) {
        result.error = check.error;
        return result;
    }
    if (QFileInfo(destinationPath).isSymLink() ||
        canonicalOrAbsolute(activeCardPath) == canonicalOrAbsolute(destinationPath)) {
        result.error = QStringLiteral("Исходный и целевой файлы совпадают или целевой путь является ссылкой");
        return result;
    }
    const QString destinationDir = QFileInfo(destinationPath).absolutePath();
    MutationLocks locks;
    if (!locks.acquire({destinationDir}, &result.error))
        return result;
    if (!overwrite && occupied(destinationPath)) {
        result.error = QStringLiteral("Файл назначения уже существует");
        return result;
    }
    QString hashError;
    const QString hash = sha256File(activeCardPath, &hashError);
    if (hash.isEmpty()) {
        result.error = hashError;
        return result;
    }
    result.ok = copyAtomic(activeCardPath, destinationPath, hash, check.size, overwrite, &result.error);
    return result;
}

OperationResult SavesManager::createNewCard(const QString& path)
{
    OperationResult result;
    if (QFileInfo(path).isSymLink()) {
        result.error = QStringLiteral("Целевой путь является символической ссылкой");
        return result;
    }
    const QString targetDir = QFileInfo(path).absolutePath();
    MutationLocks locks;
    if (!locks.acquire({targetDir}, &result.error))
        return result;
    if (occupied(path)) {
        result.error = QStringLiteral("Файл уже существует");
        return result;
    }
    const QString temp = QFileInfo(path).dir().filePath(QStringLiteral(".%1.%2.tmp")
        .arg(QFileInfo(path).fileName(), QUuid::createUuid().toString(QUuid::Id128)));
    QFile file(temp);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        result.error = ioError(QStringLiteral("Не удалось создать карту"), path, file.errorString());
        return result;
    }
    const QByteArray erased(kChunk, char(0xff));
    qint64 remaining = cardBytes();
    while (remaining > 0) {
        const qint64 count = qMin<qint64>(remaining, erased.size());
        if (file.write(erased.constData(), count) != count) {
            result.error = ioError(QStringLiteral("Ошибка записи карты"), path, file.errorString());
            file.close();
            QFile::remove(temp);
            return result;
        }
        remaining -= count;
    }
    const bool flushed = file.flush();
    file.close();
    if (!flushed || occupied(path) || !QFile::rename(temp, path)) {
        result.error = ioError(QStringLiteral("Не удалось сохранить карту"), path, file.errorString());
        QFile::remove(temp);
        return result;
    }
    result.ok = true;
    return result;
}

} // namespace launcher
