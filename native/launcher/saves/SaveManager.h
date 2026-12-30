#pragma once

#include "SaveDataParser.h"

#include <QString>
#include <QVector>

namespace launcher {

struct SaveSlotInfo {
    int slot{0};
    QString fileName, path;
    bool exists{false}, valid{false};
    quint32 playTimeSeconds{0};
    double playTimeFraction{0.0};
    quint32 storyGroup{0}, storySlot{0};
    quint32 characterExp{0}, characterLevel{0}, dragonExp{0}, dragonLevel{0}, weaponCount{0};
    QString error;
};

struct SaveManagerImportResult {
    bool ok{false};
    int slot{0};
    bool systemImported{false};
    QString error, warning;
};

struct SaveManagerExportResult {
    bool ok{false};
    QString path, error, warning;
};

class SaveManager {
public:
    explicit SaveManager(QString savesDirectory);
    QString directory() const;
    static QString slotFileName(int slot);
    QString slotPath(int slot) const;
    QString systemPath() const;
    QVector<SaveSlotInfo> listSlots() const;
    SaveSlotInfo slot(int slot) const;
    SaveGameData bestSave() const;
    SaveManagerImportResult importPs2Image(const QString& imagePath, int targetSlot,
                                           bool overwrite = false);
    SaveManagerExportResult exportPs2Image(int slot, const QString& destinationPath,
                                           bool overwrite = false);
    static bool isSlotInUse(const QString& slotPath);

private:
    QString m_directory;
};

} // namespace launcher
