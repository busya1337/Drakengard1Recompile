#include "SaveManager.h"

#include "Ps2MemoryCard.h"
#include "SavesManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUuid>
#include <algorithm>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace launcher {
namespace {

bool occupied(const QString& path)
{
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

bool safeDirectory(const QString& path, bool create, QString* error)
{
    QFileInfo info(path);
    if (info.isSymLink()) {
        *error = QStringLiteral("Папка сохранений не может быть символической ссылкой");
        return false;
    }
    if (!info.exists() && create) {
        if (!QDir().mkpath(path)) {
            *error = QStringLiteral("Не удалось создать папку сохранений");
            return false;
        }
        info.setFile(path);
    }
    if (info.exists() && !info.isDir()) {
        *error = QStringLiteral("Путь сохранений не является папкой");
        return false;
    }
    return true;
}

bool safeFileTarget(const QString& path, QString* error)
{
    const QFileInfo info(path);
    if (info.isSymLink()) {
        *error = QStringLiteral("Целевой файл является символической ссылкой");
        return false;
    }
    if (info.exists() && !info.isFile()) {
        *error = QStringLiteral("Целевой путь не является обычным файлом");
        return false;
    }
    return true;
}

bool writeAtomic(const QString& path, const QByteArray& data, bool overwrite, QString* error)
{
    if (!safeFileTarget(path, error))
        return false;
    if (!overwrite && occupied(path)) {
        *error = QStringLiteral("Файл назначения уже существует");
        return false;
    }
    const QFileInfo info(path);
    if (overwrite) {
        QSaveFile file(path);
        file.setDirectWriteFallback(false);
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() ||
            !file.commit()) {
            *error = QStringLiteral("Не удалось сохранить файл «%1»: %2")
                         .arg(path, file.errorString());
            file.cancelWriting();
            return false;
        }
        return true;
    }

    const QString temp = info.dir().filePath(QStringLiteral(".%1.%2.tmp")
        .arg(info.fileName(), QUuid::createUuid().toString(QUuid::Id128)));
    QFile file(temp);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        *error = QStringLiteral("Не удалось создать временный файл «%1»").arg(temp);
        return false;
    }
    if (file.write(data) != data.size() || !file.flush()) {
        *error = QStringLiteral("Не удалось записать файл «%1»: %2").arg(path, file.errorString());
        file.close();
        QFile::remove(temp);
        return false;
    }
    file.close();
    if (occupied(path) || !QFile::rename(temp, path)) {
        *error = QStringLiteral("Файл назначения уже существует или не удалось завершить запись");
        QFile::remove(temp);
        return false;
    }
    return true;
}

class SlotLease {
public:
    ~SlotLease()
    {
#ifdef _WIN32
        if (m_handle != INVALID_HANDLE_VALUE) {
            CloseHandle(m_handle);
        }
#else
        if (m_fd >= 0) {
            ::flock(m_fd, LOCK_UN);
            ::close(m_fd);
        }
#endif
    }

    bool acquire(const QString& slotPath)
    {
        m_path = slotPath + QStringLiteral(".drakengard.lock");
#ifdef _WIN32
        const QString native = QDir::toNativeSeparators(m_path);
        m_handle = CreateFileW(reinterpret_cast<const wchar_t*>(native.utf16()),
                               GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (m_handle == INVALID_HANDLE_VALUE)
            return false;
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(m_handle, &info) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            CloseHandle(m_handle);
            m_handle = INVALID_HANDLE_VALUE;
            return false;
        }
        return true;
#else
        const QByteArray native = QFile::encodeName(m_path);
        m_fd = ::open(native.constData(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (m_fd < 0)
            return false;
        if (::flock(m_fd, LOCK_EX | LOCK_NB) != 0) {
            ::close(m_fd);
            m_fd = -1;
            return false;
        }
        return true;
#endif
    }

private:
    QString m_path;
#ifdef _WIN32
    HANDLE m_handle{INVALID_HANDLE_VALUE};
#else
    int m_fd{-1};
#endif
};

SaveSlotInfo inspectSlot(const QString& directory, int number)
{
    SaveSlotInfo info;
    info.slot = number;
    info.fileName = SaveManager::slotFileName(number);
    info.path = QDir(directory).filePath(info.fileName);
    const QFileInfo directoryInfo(directory);
    if (directoryInfo.isSymLink() || (directoryInfo.exists() && !directoryInfo.isDir())) {
        info.exists = true;
        info.error = QStringLiteral("Папка сохранений недоступна или является ссылкой");
        return info;
    }
    const QFileInfo file(info.path);
    info.exists = file.exists() || file.isSymLink();
    if (!info.exists)
        return info;
    if (file.isSymLink() || !file.isFile()) {
        info.error = QStringLiteral("Файл сохранения недоступен или является ссылкой");
        return info;
    }
    const SaveGameData parsed = SaveDataParser::parseSlotFile(info.path);
    info.valid = parsed.valid;
    info.playTimeSeconds = parsed.playTimeSeconds;
    info.playTimeFraction = parsed.playTimeFraction;
    if (parsed.valid) {
        info.storyGroup = parsed.storyGroup;
        info.storySlot = parsed.storySlot;
        info.characterExp = parsed.characterExp;
        info.characterLevel = parsed.characterLevel;
        info.dragonExp = parsed.dragonExp;
        info.dragonLevel = parsed.dragonLevel;
        info.weaponCount = parsed.weaponCount;
    }
    info.error = parsed.error;
    return info;
}

} // namespace

SaveManager::SaveManager(QString savesDirectory)
    : m_directory(QDir::cleanPath(QFileInfo(std::move(savesDirectory)).absoluteFilePath()))
{
}

QString SaveManager::directory() const { return m_directory; }

QString SaveManager::slotFileName(int number)
{
    return number > 0
        ? QStringLiteral("slot%1.dat").arg(number, 2, 10, QLatin1Char('0'))
        : QString{};
}

QString SaveManager::slotPath(int number) const
{
    const QString name = slotFileName(number);
    return name.isEmpty() ? QString{} : QDir(m_directory).filePath(name);
}

QString SaveManager::systemPath() const
{
    return QDir(m_directory).filePath(QStringLiteral("system.dat"));
}

QVector<SaveSlotInfo> SaveManager::listSlots() const
{
    QVector<SaveSlotInfo> result;
    const QFileInfo directoryInfo(m_directory);
    if (directoryInfo.isSymLink() || !directoryInfo.isDir())
        return result;
    static const QRegularExpression slotPattern(QStringLiteral("^slot([0-9]{2,})\\.dat$"));
    const auto files = QDir(m_directory).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot,
                                                        QDir::Name);
    QVector<int> numbers;
    for (const QFileInfo& file : files) {
        const auto match = slotPattern.match(file.fileName());
        if (!match.hasMatch())
            continue;
        bool ok = false;
        const int number = match.captured(1).toInt(&ok);
        if (ok && number > 0 && slotFileName(number) == file.fileName())
            numbers.append(number);
    }
    std::sort(numbers.begin(), numbers.end());
    for (const int number : numbers)
        result.append(inspectSlot(m_directory, number));
    return result;
}

SaveSlotInfo SaveManager::slot(int number) const
{
    if (number <= 0) {
        SaveSlotInfo info;
        info.error = QStringLiteral("Недопустимый номер слота");
        return info;
    }
    return inspectSlot(m_directory, number);
}

SaveGameData SaveManager::bestSave() const
{
    SaveGameData best;
    bool foundAny = false;
    for (const SaveSlotInfo& candidate : listSlots()) {
        foundAny |= candidate.exists;
        if (candidate.valid && (!best.valid || candidate.playTimeSeconds > best.playTimeSeconds)) {
            best.found = true;
            best.valid = true;
            best.playTimeSeconds = candidate.playTimeSeconds;
            best.playTimeFraction = candidate.playTimeFraction;
            best.error.clear();
        }
    }
    if (!best.valid && foundAny) {
        best.found = true;
        best.error = QStringLiteral("Файлы сохранений повреждены");
    }
    return best;
}

bool SaveManager::isSlotInUse(const QString& path)
{
    return SavesManager::isCardInUse(path);
}

SaveManagerImportResult SaveManager::importPs2Image(const QString& imagePath, int targetSlot,
                                                    bool overwrite)
{
    SaveManagerImportResult result;
    result.slot = targetSlot;
    const QString destination = slotPath(targetSlot);
    if (destination.isEmpty()) {
        result.error = QStringLiteral("Недопустимый номер слота");
        return result;
    }
    if (!safeDirectory(m_directory, true, &result.error))
        return result;
    SlotLease lease;
    if (!lease.acquire(destination)) {
        result.error = QStringLiteral("Слот используется запущенной игрой");
        return result;
    }
    if (!safeFileTarget(destination, &result.error))
        return result;
    if (!overwrite && occupied(destination)) {
        result.error = QStringLiteral("Файл назначения уже существует");
        return result;
    }

    const Ps2CardExtract extract = Ps2MemoryCard::readImage(imagePath);
    if (!extract.ok) {
        result.error = extract.error.isEmpty() ? QStringLiteral("Не удалось прочитать карту PS2") : extract.error;
        return result;
    }
    const SaveGameData game = SaveDataParser::parseGameSave(extract.gameSave);
    if (!game.valid) {
        result.error = game.error.isEmpty() ? QStringLiteral("Сохранение на карте повреждено") : game.error;
        return result;
    }
    if (extract.hasSystem) {
        QString systemError;
        if (!SaveDataParser::validateSystemSave(extract.systemSave, &systemError)) {
            result.error = systemError.isEmpty() ? QStringLiteral("Системное сохранение повреждено") : systemError;
            return result;
        }
    } else {
        result.warning = QStringLiteral("На карте нет system.dat; импортирован только слот.");
    }

    QByteArray oldSlot;
    const bool hadSlot = occupied(destination);
    if (hadSlot) {
        QFile file(destination);
        if (!file.open(QIODevice::ReadOnly)) {
            result.error = QStringLiteral("Не удалось прочитать существующий слот");
            return result;
        }
        oldSlot = file.readAll();
        if (file.error() != QFileDevice::NoError) {
            result.error = QStringLiteral("Не удалось сохранить копию существующего слота");
            return result;
        }
    }
    if (!writeAtomic(destination, extract.gameSave, overwrite, &result.error))
        return result;
    if (extract.hasSystem) {
        if (!writeAtomic(systemPath(), extract.systemSave, true, &result.error)) {
            result.error.prepend(QStringLiteral("Не удалось сохранить system.dat: "));
            const bool restored = hadSlot
                ? writeAtomic(destination, oldSlot, true, &result.warning)
                : QFile::remove(destination);
            if (!restored) {
                if (!result.warning.isEmpty())
                    result.warning.prepend(QStringLiteral("Не удалось восстановить слот: "));
                else
                    result.warning = QStringLiteral("Не удалось восстановить слот после ошибки записи system.dat");
            }
            return result;
        }
        result.systemImported = true;
    }
    result.ok = true;
    return result;
}

SaveManagerExportResult SaveManager::exportPs2Image(int number, const QString& destinationPath,
                                                    bool overwrite)
{
    SaveManagerExportResult result;
    if (number <= 0) {
        result.error = QStringLiteral("Недопустимый номер слота");
        return result;
    }
    const QString source = slotPath(number);
    const QFileInfo saveDirectory(m_directory);
    if (saveDirectory.isSymLink() || (saveDirectory.exists() && !saveDirectory.isDir())) {
        result.error = QStringLiteral("Папка сохранений недоступна или является ссылкой");
        return result;
    }
    if (!saveDirectory.isDir()) {
        result.error = QStringLiteral("Слот сохранения недоступен");
        return result;
    }
    SlotLease lease;
    if (!lease.acquire(source)) {
        result.error = QStringLiteral("Слот используется запущенной игрой");
        return result;
    }
    const SaveGameData game = SaveDataParser::parseSlotFile(source);
    if (!game.valid) {
        result.error = game.error.isEmpty() ? QStringLiteral("Слот сохранения недоступен") : game.error;
        return result;
    }
    QFile gameFile(source);
    if (!gameFile.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("Не удалось прочитать слот сохранения");
        return result;
    }
    const QByteArray gameBytes = gameFile.readAll();
    if (gameBytes.size() != 1296) {
        result.error = QStringLiteral("Файл сохранения прочитан не полностью");
        return result;
    }

    QByteArray systemBytes;
    const QString system = systemPath();
    const QFileInfo systemInfo(system);
    if (systemInfo.exists() || systemInfo.isSymLink()) {
        if (systemInfo.isSymLink() || !systemInfo.isFile()) {
            result.error = QStringLiteral("Файл system.dat недоступен или является ссылкой");
            return result;
        }
        QFile file(system);
        if (!file.open(QIODevice::ReadOnly)) {
            result.error = QStringLiteral("Не удалось прочитать файл system.dat");
            return result;
        }
        systemBytes = file.readAll();
        QString systemError;
        if (systemBytes.size() != 128 ||
            !SaveDataParser::validateSystemSave(systemBytes, &systemError)) {
            result.error = systemError.isEmpty() ? QStringLiteral("Файл system.dat повреждён") : systemError;
            return result;
        }
    } else {
        result.warning = QStringLiteral("Файл system.dat отсутствует; экспортирован только слот.");
    }

    if (destinationPath.trimmed().isEmpty()) {
        result.error = QStringLiteral("Не указан файл назначения");
        return result;
    }
    const QFileInfo destination(destinationPath);
    if (destination.isSymLink() || (destination.exists() && !overwrite)) {
        result.error = destination.isSymLink()
            ? QStringLiteral("Файл назначения является символической ссылкой")
            : QStringLiteral("Файл назначения уже существует");
        return result;
    }
    const QString parent = destination.absolutePath();
    const QFileInfo parentInfo(parent);
    if (parentInfo.isSymLink() || (parentInfo.exists() && !parentInfo.isDir())) {
        result.error = QStringLiteral("Папка назначения недоступна или является ссылкой");
        return result;
    }
    if (!QDir().mkpath(parent)) {
        result.error = QStringLiteral("Не удалось создать папку назначения");
        return result;
    }

    QString buildError;
    const QByteArray image = Ps2MemoryCard::buildImage(gameBytes, systemBytes, &buildError);
    if (image.isEmpty()) {
        result.error = buildError.isEmpty() ? QStringLiteral("Не удалось сформировать карту PS2") : buildError;
        return result;
    }
    if (!writeAtomic(destinationPath, image, overwrite, &result.error))
        return result;
    result.ok = true;
    result.path = QFileInfo(destinationPath).absoluteFilePath();
    return result;
}

} // namespace launcher
