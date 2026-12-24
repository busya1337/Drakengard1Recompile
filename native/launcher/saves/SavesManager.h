#pragma once

#include <QDateTime>
#include <QString>
#include <QStringList>
#include <QVector>

namespace launcher {

enum class BackupReason { Manual, AutoLaunch, AutoImport, AutoRestore, BeforeUpdate };

struct BackupEntry {
    QString id;
    QString backupPath;
    QString metadataPath;
    QString name;
    QString sha256;
    qint64 size{};
    QDateTime created;
    BackupReason reason{BackupReason::Manual};
    bool manual{};
    bool validCard{true};
    QString reasonLabel;
};

struct CardCheck {
    bool ok{};
    qint64 size{};
    QString error;
};

struct OperationResult {
    bool ok{};
    bool skippedDuplicate{};
    QString error;
    QString warning;
    BackupEntry backup;
};

class SavesManager {
public:
    explicit SavesManager(QString backupsDir);

    static qint64 cardBytes();
    static CardCheck validateCard(const QString& path);
    static QString sha256File(const QString& path, QString* error = nullptr);

    OperationResult createBackup(const QString& cardPath, BackupReason reason,
                                 const QString& customName = {}, bool manual = false,
                                 int autoLimit = 10);
    OperationResult deleteBackup(const BackupEntry& entry);
    QVector<BackupEntry> listBackups(QStringList* warnings = nullptr) const;
    OperationResult restoreBackup(const BackupEntry& backup, const QString& activeCardPath);
    OperationResult importCard(const QString& sourcePath, const QString& activeCardPath);
    OperationResult exportCard(const QString& activeCardPath, const QString& destinationPath,
                               bool overwrite = false);
    // Creates an erased (0xFF-filled), unformatted raw image; the game must format it before use.
    OperationResult createNewCard(const QString& path);
    // Missing or otherwise unopenable lease sidecars report false; only a held lock reports true.
    static bool isCardInUse(const QString& cardPath);

private:
    QString m_backupsDir;
};

} // namespace launcher
