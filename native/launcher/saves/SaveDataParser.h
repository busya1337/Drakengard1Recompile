#pragma once
#include <QByteArray>
#include <QString>
namespace launcher {
struct SaveGameData {
    bool found{false};
    bool valid{false};
    quint32 playTimeSeconds{0};
    double playTimeFraction{0.0};
    quint32 storyGroup{0}, storySlot{0};
    quint32 characterExp{0}, characterLevel{0};
    quint32 dragonExp{0}, dragonLevel{0};
    quint32 weaponCount{0};
    QString error;
};
class SaveDataParser {
public:
    static SaveGameData parseGameSave(const QByteArray& blob);
    static bool validateSystemSave(const QByteArray& blob, QString* error = nullptr);
    static SaveGameData parseSlotFile(const QString& path);
    static SaveGameData parseSavesDirectory(const QString& savesDir);
};
}
