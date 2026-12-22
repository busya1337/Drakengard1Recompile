#pragma once
#include <QString>
#include <QByteArray>
#include <QStringList>
#include <QVector>
namespace launcher {
class GameConfig {
public:
 static bool read(const QString& file, GameConfig* out, QString* error);
 bool writeVerified(const QString& file, const QString& iso, const QString& bios,
                    const QString& biosHash, const QString& mec, const QString& mecHash,
                    QString* error) const;
 QString bootElf() const; QString iso() const; QString bootPlan() const; QString bootPlanHash() const;
 QString hardwareState() const; QString hardwareHash() const; QString bios() const; QString biosHash() const;
 QString mec() const; QString mecHash() const;
 bool initialized() const { return initializedState; }
 static QString resolvePath(const QString& gameDir, const QString& path);
 static QString formatPath(const QString& gameDir, const QString& path);
private:
 QStringList lines;
 QVector<QByteArray> endings;
 QByteArray originalBytes;
 bool initializedState = false;
};
}
