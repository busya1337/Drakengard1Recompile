#pragma once

#include "DrakengardConfig.h"

#include <QByteArray>
#include <QString>

namespace launcher {
class GameConfig {
public:
    static bool read(const QString& file, GameConfig* out, QString* error);
    bool writeVerified(const QString& file, const QString& iso, QString* error) const;
    QString bootElf() const;
    QString iso() const;
    int volume() const { return value.volume; }
    int lastVolume() const { return value.lastVolume; }
    int liveScale() const { return value.liveScale; }
    int gameWidth() const { return value.gameWidth; }
    int gameHeight() const { return value.gameHeight; }
    QString aspect() const { return QString::fromStdString(value.aspect); }
    int gpuScale() const { return value.gpuScale; }
    int windowWidth() const { return value.windowWidth; }
    int windowHeight() const { return value.windowHeight; }
    double mouseSensitivity() const { return value.mouse.sensitivity; }
    bool mouseInvertX() const { return value.mouse.invertX; }
    bool mouseInvertY() const { return value.mouse.invertY; }
    double mouseCenterRate() const { return value.mouse.centerRate; }
    bool testMenuEnabled() const { return value.debug.testMenu; }
    QString activeCard() const;
    int activeSlot() const { return value.activeSlot; }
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
