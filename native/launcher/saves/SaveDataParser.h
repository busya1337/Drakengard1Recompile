#pragma once
#include <QByteArray>
#include <QString>
namespace launcher {
struct SaveGameData {
    bool found{false};
    bool valid{false};
    quint32 playTimeSeconds{0};
    double playTimeFraction{0.0};
    QString error;
};
class SaveDataParser {
public:
    static SaveGameData parseGameSave(const QByteArray& blob);
    static SaveGameData parseSlotFile(const QString& path);
    static SaveGameData parseSavesDirectory(const QString& savesDir);
};
}
