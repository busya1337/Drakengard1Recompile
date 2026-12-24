#pragma once

#include "DrakengardConfig.h"

#include <QByteArray>
#include <QString>

namespace launcher {
class GameConfig {
public:
    static bool read(const QString& file, GameConfig* out, QString* error);
    bool writeVerified(const QString& file, const QString& iso, const QString& bios,
                       const QString& biosHash, const QString& mec, const QString& mecHash,
                       QString* error) const;
    QString bootElf() const;
    QString iso() const;
    QString bootPlan() const;
    QString bootPlanHash() const;
    QString hardwareState() const;
    QString hardwareHash() const;
    QString bios() const;
    QString biosHash() const;
    QString mec() const;
    QString mecHash() const;
    int volume() const { return value.volume; }
    int lastVolume() const { return value.lastVolume; }
    int liveScale() const { return value.liveScale; }
    int windowWidth() const { return value.windowWidth; }
    int windowHeight() const { return value.windowHeight; }
    QString activeCard() const;
    const drakengard::ControlSettings& controls() const { return value.controls; }
    const QByteArray& rawBytes() const { return originalBytes; }
    bool initialized() const { return initializedState; }
    static QString configPath(const QString& gameDir);
    static QString resolvePath(const QString& gameDir, const QString& path);
    static QString formatPath(const QString& gameDir, const QString& path);
private:
    drakengard::config::DrakengardConfig value;
    QByteArray originalBytes;
    QString gameDirectory;
    bool initializedState = false;
};
}
