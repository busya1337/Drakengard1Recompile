#include "../SavesManager.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace launcher;

class SavesTest final : public QObject {
    Q_OBJECT
private:
    static bool makeFile(const QString& path, qint64 size, char fill)
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return false;
        QByteArray block(1024 * 1024, fill);
        while (size > 0) {
            const auto count = qMin<qint64>(size, block.size());
            if (file.write(block.constData(), count) != count)
                return false;
            size -= count;
        }
        if (QFileInfo(path).size() == SavesManager::cardBytes() && fill != char(0xff)) {
            const QByteArray signature("Sony PS2 Memory Card Format");
            if (!file.seek(0) || file.write(signature) != signature.size())
                return false;
        }
        return true;
    }

    static QByteArray contents(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    }

private slots:
    void validationAndHash()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QCOMPARE(SavesManager::cardBytes(), 8650752);
        QVERIFY(!SavesManager::validateCard(dir.filePath("missing")).ok);
        QVERIFY(!SavesManager::validateCard(dir.path()).ok);
        const auto wrong = dir.filePath("wrong.ps2");
        QVERIFY(makeFile(wrong, 10, 'x'));
        const auto invalid = SavesManager::validateCard(wrong);
        QVERIFY(!invalid.ok);
        QVERIFY(!invalid.error.isEmpty());
        const auto valid = dir.filePath("valid.ps2");
        QVERIFY(makeFile(valid, SavesManager::cardBytes(), 'A'));
        QVERIFY(SavesManager::validateCard(valid).ok);
        QVERIFY(!SavesManager::sha256File(valid).isEmpty());
        const auto erased = dir.filePath("erased.mcd");
        QVERIFY(makeFile(erased, SavesManager::cardBytes(), char(0xff)));
        QVERIFY(SavesManager::validateCard(erased).ok);
        const auto garbage = dir.filePath("garbage.ps2");
        QVERIFY(makeFile(garbage, SavesManager::cardBytes(), 'G'));
        QFile garbageFile(garbage);
        QVERIFY(garbageFile.open(QIODevice::ReadWrite));
        QVERIFY(garbageFile.seek(0));
        QVERIFY(garbageFile.write("Not a PS2 memory card signature") > 0);
        garbageFile.close();
        const auto garbageCheck = SavesManager::validateCard(garbage);
        QVERIFY(!garbageCheck.ok);
        QVERIFY(!garbageCheck.error.isEmpty());
    }

    void backupDedupMetadataAndOrdering()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto card = dir.filePath("card.ps2");
        QVERIFY(makeFile(card, SavesManager::cardBytes(), 'A'));
        SavesManager manager(dir.filePath("backups"));
        const auto first = manager.createBackup(card, BackupReason::Manual,
                                                QStringLiteral("  save \"one\"  "));
        QVERIFY2(first.ok, qPrintable(first.error));
        QCOMPARE(first.backup.name, QStringLiteral("save \"one\""));
        const auto metadata = QJsonDocument::fromJson(contents(first.backup.metadataPath)).object();
        QCOMPARE(metadata.value("schema").toInt(), 1);
        QCOMPARE(metadata.value("name").toString(), QStringLiteral("save \"one\""));
        QVERIFY(!metadata.contains("sourcePath"));
        const auto duplicate = manager.createBackup(card, BackupReason::AutoLaunch);
        QVERIFY(duplicate.ok);
        QVERIFY(duplicate.skippedDuplicate);
        QCOMPARE(duplicate.backup.id, first.backup.id);
        QVERIFY(duplicate.backup.manual);

        QVERIFY(makeFile(card, SavesManager::cardBytes(), 'B'));
        const auto second = manager.createBackup(card, BackupReason::AutoLaunch);
        QVERIFY(second.ok);
        const auto list = manager.listBackups();
        QCOMPARE(list.size(), 2);
        QCOMPARE(list.first().id, second.backup.id);
        QVERIFY(!list.first().reasonLabel.isEmpty());
    }

    void manualPromotionAndMetadataConsistency()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto card = dir.filePath("card.ps2");
        QVERIFY(makeFile(card, SavesManager::cardBytes(), 'p'));
        SavesManager manager(dir.filePath("backups"));
        const auto automatic = manager.createBackup(card, BackupReason::AutoLaunch);
        QVERIFY(automatic.ok);
        const auto promoted = manager.createBackup(card, BackupReason::Manual, "named");
        QVERIFY(promoted.ok);
        QVERIFY(promoted.skippedDuplicate);
        QCOMPARE(promoted.backup.id, automatic.backup.id);
        QVERIFY(promoted.backup.manual);
        QCOMPARE(promoted.backup.reason, BackupReason::Manual);
        QCOMPARE(promoted.backup.name, QStringLiteral("named"));
        const auto stillManual = manager.createBackup(card, BackupReason::AutoLaunch);
        QVERIFY(stillManual.backup.manual);

        auto json = QJsonDocument::fromJson(contents(promoted.backup.metadataPath)).object();
        json.insert("manual", false);
        QFile metadata(promoted.backup.metadataPath);
        QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::Truncate));
        metadata.write(QJsonDocument(json).toJson());
        metadata.close();
        QStringList warnings;
        QVERIFY(manager.listBackups(&warnings).isEmpty());
        QVERIFY(!warnings.isEmpty());
        QVERIFY(!manager.restoreBackup(promoted.backup, dir.filePath("active.ps2")).ok);
    }

    void metadataRejectsNonIntegerAndOversizedSizes()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto card = dir.filePath("card.ps2");
        QVERIFY(makeFile(card, SavesManager::cardBytes(), 'q'));
        SavesManager manager(dir.filePath("backups"));
        const auto created = manager.createBackup(card, BackupReason::Manual);
        QVERIFY(created.ok);
        for (const QJsonValue invalidSize : {QJsonValue(3.5), QJsonValue(double(SavesManager::cardBytes()) + 1)}) {
            auto json = QJsonDocument::fromJson(contents(created.backup.metadataPath)).object();
            json.insert("size", invalidSize);
            QFile metadata(created.backup.metadataPath);
            QVERIFY(metadata.open(QIODevice::WriteOnly | QIODevice::Truncate));
            metadata.write(QJsonDocument(json).toJson());
            metadata.close();
            QStringList warnings;
            QVERIFY(manager.listBackups(&warnings).isEmpty());
            QVERIFY(!warnings.isEmpty());
        }
    }

    void autoPruneKeepsManual()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto card = dir.filePath("card.ps2");
        SavesManager manager(dir.filePath("backups"));
        QVERIFY(makeFile(card, SavesManager::cardBytes(), 'm'));
        QVERIFY(manager.createBackup(card, BackupReason::Manual, "keep", true).ok);
        for (int i = 0; i < 11; ++i) {
            QVERIFY(makeFile(card, SavesManager::cardBytes(), static_cast<char>('a' + i)));
            const auto result = manager.createBackup(card, BackupReason::AutoLaunch);
            QVERIFY2(result.ok, qPrintable(result.error));
        }
        const auto list = manager.listBackups();
        int manual = 0;
        int automatic = 0;
        for (const auto& entry : list)
            entry.manual ? ++manual : ++automatic;
        QCOMPARE(manual, 1);
        QCOMPARE(automatic, 10);
    }

    void deleteManualAndAutomaticBackups()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto card = dir.filePath("card.ps2");
        QVERIFY(makeFile(card, SavesManager::cardBytes(), 'd'));
        SavesManager manager(dir.filePath("backups"));
        const auto manual = manager.createBackup(card, BackupReason::Manual);
        QVERIFY(manual.ok);
        QVERIFY(makeFile(card, SavesManager::cardBytes(), 'e'));
        const auto automatic = manager.createBackup(card, BackupReason::AutoLaunch);
        QVERIFY(automatic.ok);
        for (const auto& entry : {manual.backup, automatic.backup}) {
            const auto deleted = manager.deleteBackup(entry);
            QVERIFY2(deleted.ok, qPrintable(deleted.error));
            QCOMPARE(deleted.backup.id, entry.id);
            QVERIFY(!QFileInfo::exists(entry.backupPath));
            QVERIFY(!QFileInfo::exists(entry.metadataPath));
        }
        QVERIFY(manager.listBackups().isEmpty());
    }

    void deleteBackupRejectsInvalidOrChangedEntriesAndRollsBack()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto card = dir.filePath("card.ps2");
        QVERIFY(makeFile(card, SavesManager::cardBytes(), 'r'));
        SavesManager manager(dir.filePath("backups"));
        const auto created = manager.createBackup(card, BackupReason::AutoLaunch);
        QVERIFY(created.ok);

        auto invalid = created.backup;
        invalid.id = QStringLiteral("../escape");
        QVERIFY(!manager.deleteBackup(invalid).ok);
        auto changed = created.backup;
        changed.name += QStringLiteral(" changed");
        QVERIFY(!manager.deleteBackup(changed).ok);
        QVERIFY(QFileInfo::exists(created.backup.backupPath));
        QVERIFY(QFileInfo::exists(created.backup.metadataPath));

        QVERIFY(QDir().mkpath(created.backup.backupPath + QStringLiteral(".deleting")));
        const auto rollback = manager.deleteBackup(created.backup);
        QVERIFY(!rollback.ok);
        QVERIFY(QFileInfo::exists(created.backup.backupPath));
        QVERIFY(QFileInfo::exists(created.backup.metadataPath));
        QCOMPARE(manager.listBackups().size(), 1);
    }

    void deleteBackupRejectsMissingImage()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto card = dir.filePath("card.ps2");
        QVERIFY(makeFile(card, SavesManager::cardBytes(), 'm'));
        SavesManager manager(dir.filePath("backups"));
        const auto created = manager.createBackup(card, BackupReason::Manual);
        QVERIFY(created.ok);
        QVERIFY(QFile::remove(created.backup.backupPath));
        QVERIFY(!manager.deleteBackup(created.backup).ok);
        QVERIFY(QFileInfo::exists(created.backup.metadataPath));
    }

    void cardWriterLeaseProbe()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto card = dir.filePath("card.ps2");
        QVERIFY(makeFile(card, 32, 'c'));
        const QString canonical = QFileInfo(card).canonicalFilePath();
        const QString lockPath = canonical + QStringLiteral(".drakengard.lock");
        QVERIFY(!SavesManager::isCardInUse(card));
        QVERIFY(!QFileInfo::exists(lockPath));
#ifndef _WIN32
        const QByteArray native = QFile::encodeName(lockPath);
        const int fd = ::open(native.constData(), O_CREAT | O_RDWR, 0600);
        QVERIFY(fd >= 0);
        QVERIFY(::flock(fd, LOCK_EX | LOCK_NB) == 0);
        QVERIFY(SavesManager::isCardInUse(card));
        QVERIFY(::flock(fd, LOCK_UN) == 0);
        ::close(fd);
        QVERIFY(!SavesManager::isCardInUse(card));
        QVERIFY(::unlink(native.constData()) == 0);
        QVERIFY(::mkfifo(native.constData(), 0600) == 0);
        QVERIFY(SavesManager::isCardInUse(card));
        QVERIFY(::unlink(native.constData()) == 0);
        QVERIFY(::mkdir(native.constData(), 0700) == 0);
        QVERIFY(SavesManager::isCardInUse(card));
        QVERIFY(::rmdir(native.constData()) == 0);
        const QByteArray missingTarget = QFile::encodeName(dir.filePath("missing"));
        QVERIFY(::symlink(missingTarget.constData(), native.constData()) == 0);
        QVERIFY(SavesManager::isCardInUse(card));
        QVERIFY(::unlink(native.constData()) == 0);
#endif
    }

    void pruneStagingFailureRollsBackAndStops()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto card = dir.filePath("card.ps2");
        SavesManager manager(dir.filePath("backups"));
        QVector<BackupEntry> initial;
        for (int i = 0; i < 10; ++i) {
            QVERIFY(makeFile(card, SavesManager::cardBytes(), static_cast<char>('a' + i)));
            const auto created = manager.createBackup(card, BackupReason::AutoLaunch);
            QVERIFY2(created.ok, qPrintable(created.error));
            initial.append(created.backup);
        }
        const auto oldest = manager.listBackups().last();
        QVERIFY(QDir().mkpath(oldest.backupPath + QStringLiteral(".deleting")));
        QVERIFY(makeFile(card, SavesManager::cardBytes(), 'z'));
        const auto created = manager.createBackup(card, BackupReason::AutoLaunch);
        QVERIFY(created.ok);
        QVERIFY(!created.warning.isEmpty());
        const auto remaining = manager.listBackups();
        QCOMPARE(remaining.size(), 11);
        for (const auto& entry : initial) {
            QVERIFY(QFileInfo::exists(entry.backupPath));
            QVERIFY(QFileInfo::exists(entry.metadataPath));
            QVERIFY(std::any_of(remaining.begin(), remaining.end(), [&](const auto& item) {
                return item.id == entry.id;
            }));
        }
    }

    void restoreImportExportAndCorruption()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto source = dir.filePath("source.ps2");
        const auto active = dir.filePath("active.ps2");
        QVERIFY(makeFile(source, SavesManager::cardBytes(), 'S'));
        QVERIFY(makeFile(active, SavesManager::cardBytes(), 'A'));
        SavesManager manager(dir.filePath("backups"));
        const auto backup = manager.createBackup(source, BackupReason::Manual, {}, true);
        QVERIFY(backup.ok);

        const auto restored = manager.restoreBackup(backup.backup, active);
        QVERIFY2(restored.ok, qPrintable(restored.error));
        QCOMPARE(SavesManager::sha256File(active), backup.backup.sha256);
        QCOMPARE(manager.listBackups().size(), 2); // Original plus safety copy.
        QVERIFY(makeFile(source, SavesManager::cardBytes(), 'I'));
        const auto imported = manager.importCard(source, active);
        QVERIFY2(imported.ok, qPrintable(imported.error));
        QCOMPARE(SavesManager::sha256File(active), SavesManager::sha256File(source));

        const auto before = SavesManager::sha256File(active);
        QVERIFY(makeFile(source, 100, 'x'));
        QVERIFY(!manager.importCard(source, active).ok);
        QCOMPARE(SavesManager::sha256File(active), before);
        QVERIFY(!manager.importCard(active, active).ok);

        const auto exportPath = dir.filePath("export.ps2");
        QVERIFY(manager.exportCard(active, exportPath).ok);
        QVERIFY(!manager.exportCard(active, exportPath).ok);
        QVERIFY(manager.exportCard(active, exportPath, true).ok);
        QCOMPARE(SavesManager::sha256File(exportPath), before);
        const auto untouched = dir.filePath("untouched");
        QVERIFY(makeFile(untouched, 17, 'z'));
        QVERIFY(!manager.exportCard(active, untouched).ok);
        QCOMPARE(contents(untouched), QByteArray(17, 'z'));

        QFile corrupt(backup.backup.backupPath);
        QVERIFY(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(corrupt.write("bad") == 3);
        corrupt.close();
        const auto activeHash = SavesManager::sha256File(active);
        QVERIFY(!manager.restoreBackup(backup.backup, active).ok);
        QCOMPARE(SavesManager::sha256File(active), activeHash);
    }

    void invalidActiveSafetyAndNewCard()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto invalidActive = dir.filePath("active.ps2");
        QVERIFY(makeFile(invalidActive, 37, 'x'));
        const auto source = dir.filePath("source.ps2");
        QVERIFY(makeFile(source, SavesManager::cardBytes(), 's'));
        SavesManager manager(dir.filePath("backups"));
        const auto imported = manager.importCard(source, invalidActive);
        QVERIFY2(imported.ok, qPrintable(imported.error));
        bool foundInvalid = false;
        for (const auto& entry : manager.listBackups())
            foundInvalid |= !entry.validCard && entry.size == 37;
        QVERIFY(foundInvalid);

        const auto fresh = dir.filePath("new/card.ps2");
        QVERIFY(manager.createNewCard(fresh).ok);
        QCOMPARE(QFileInfo(fresh).size(), SavesManager::cardBytes());
        QFile newCard(fresh);
        QVERIFY(newCard.open(QIODevice::ReadOnly));
        QCOMPARE(newCard.read(64), QByteArray(64, char(0xff)));
        QVERIFY(SavesManager::validateCard(fresh).ok);
        QVERIFY(!manager.createNewCard(fresh).ok);
    }

    void restoreProtectsSourceAndDefersPruning()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto card = dir.filePath("card.ps2");
        const auto active = dir.filePath("active.ps2");
        SavesManager manager(dir.filePath("backups"));
        QVector<BackupEntry> automatic;
        for (int i = 0; i < 10; ++i) {
            QVERIFY(makeFile(card, SavesManager::cardBytes(), static_cast<char>('a' + i)));
            const auto created = manager.createBackup(card, BackupReason::AutoLaunch);
            QVERIFY2(created.ok, qPrintable(created.error));
            automatic.append(created.backup);
        }
        QVERIFY(makeFile(active, SavesManager::cardBytes(), 'z'));
        const auto oldest = automatic.first();
        const auto restored = manager.restoreBackup(oldest, active);
        QVERIFY2(restored.ok, qPrintable(restored.error));
        QVERIFY(QFileInfo::exists(oldest.backupPath));
        const auto entries = manager.listBackups();
        QCOMPARE(entries.size(), 10);
        QVERIFY(std::any_of(entries.begin(), entries.end(), [&](const auto& entry) {
            return entry.id == oldest.id;
        }));
        QVERIFY(!std::any_of(entries.begin(), entries.end(), [&](const auto& entry) {
            return entry.id == automatic[1].id;
        }));
        for (qsizetype i = 2; i < automatic.size(); ++i)
            QVERIFY(std::any_of(entries.begin(), entries.end(), [&](const auto& entry) {
                return entry.id == automatic[i].id;
            }));
        QVERIFY(std::any_of(entries.begin(), entries.end(), [](const auto& entry) {
            return entry.reason == BackupReason::AutoRestore;
        }));
    }

    void malformedAndOrphanMetadataWarn()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto backupDir = dir.filePath("backups");
        QVERIFY(QDir().mkpath(backupDir));
        QVERIFY(makeFile(QDir(backupDir).filePath("20260101T000000Z-auto-launch.ps2"),
                         SavesManager::cardBytes(), 'x'));
        QFile bad(QDir(backupDir).filePath("20260101T000001Z-auto-launch.json"));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("{");
        bad.close();
        SavesManager manager(backupDir);
        QStringList warnings;
        QVERIFY(manager.listBackups(&warnings).isEmpty());
        QVERIFY(warnings.size() >= 2);
    }

    void destinationPermissionFailureKeepsExistingFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto active = dir.filePath("active.ps2");
        const auto destinationDir = dir.filePath("locked");
        QVERIFY(makeFile(active, SavesManager::cardBytes(), 'a'));
        QVERIFY(QDir().mkpath(destinationDir));
        const auto destination = QDir(destinationDir).filePath("export.ps2");
        QVERIFY(makeFile(destination, 23, 'p'));
        const auto original = contents(destination);
        SavesManager manager(dir.filePath("backups"));
        QVERIFY(QFile::setPermissions(destinationDir, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        if (QFileInfo(destinationDir).isWritable()) {
            QFile::setPermissions(destinationDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                                   QFileDevice::ExeOwner);
            QSKIP("Permission-denied behavior cannot be exercised with the current privileges");
        }
        const auto result = manager.exportCard(active, destination, true);
        QVERIFY(!result.ok);
        QCOMPARE(contents(destination), original);
        QVERIFY(QFile::setPermissions(destinationDir, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                                     QFileDevice::ExeOwner));
    }

    void folderImportAndLockContention()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto active = dir.filePath("active.ps2");
        const auto folder = dir.filePath("cards");
        QVERIFY(QDir().mkpath(folder));
        const auto card = QDir(folder).filePath("slot.MCD");
        QVERIFY(makeFile(card, SavesManager::cardBytes(), 'c'));
        SavesManager manager(dir.filePath("backups"));
        QVERIFY(manager.importCard(folder, active).ok);

        QVERIFY(QDir().mkpath(dir.filePath("empty")));
        QVERIFY(!manager.importCard(dir.filePath("empty"), active).ok);
        const auto invalidFolder = dir.filePath("invalid-only");
        QVERIFY(QDir().mkpath(invalidFolder));
        const auto invalid = QDir(invalidFolder).filePath("bad.ps2");
        QVERIFY(makeFile(invalid, 100, 'x'));
        QVERIFY(!manager.importCard(invalidFolder, active).ok);
        QVERIFY(manager.importCard(folder, active).ok); // One valid raw card; invalid candidate is ignored.
        const auto second = QDir(folder).filePath("second.ps2");
        QVERIFY(makeFile(second, SavesManager::cardBytes(), 'd'));
        QVERIFY(!manager.importCard(folder, active).ok);

        const auto lockPath = QDir(dir.filePath("backups")).filePath(".drakengard-saves.lock");
        QVERIFY(QDir().mkpath(dir.filePath("backups")));
        QLockFile lock(lockPath);
        QVERIFY(lock.tryLock(0));
        const auto blocked = manager.createBackup(active, BackupReason::AutoLaunch);
        QVERIFY(!blocked.ok);
        lock.unlock();
        QVERIFY(manager.createBackup(active, BackupReason::AutoLaunch).ok);
    }

    void symlinkAndMaliciousRestoreRejected()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto card = dir.filePath("card.ps2");
        QVERIFY(makeFile(card, SavesManager::cardBytes(), 's'));
        SavesManager manager(dir.filePath("backups"));
        const auto backup = manager.createBackup(card, BackupReason::AutoLaunch);
        QVERIFY(backup.ok);
        auto malicious = backup.backup;
        for (const auto& id : {QStringLiteral("../outside"), QStringLiteral("nested/id"),
                               dir.filePath("absolute")}) {
            malicious.id = id;
            QVERIFY(!manager.restoreBackup(malicious, dir.filePath("active.ps2")).ok);
        }
        const auto linkPath = dir.filePath("link.ps2");
        if (!QFile::link(card, linkPath) || !QFileInfo(linkPath).isSymLink()) {
            QFile::remove(linkPath);
            QSKIP("Cannot create symlinks in this environment");
        }
        QVERIFY(!SavesManager::validateCard(linkPath).ok);
        QVERIFY(!manager.exportCard(card, linkPath, true).ok);
        QVERIFY(!manager.createNewCard(linkPath).ok);
        QVERIFY(!manager.createBackup(linkPath, BackupReason::Manual).ok);
    }
};

QTEST_MAIN(SavesTest)
#include "saves_test.moc"
