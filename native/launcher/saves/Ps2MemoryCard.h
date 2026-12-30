#pragma once
#include <QByteArray>
#include <QString>
namespace launcher {
struct Ps2CardExtract {
    bool ok{false};
    QByteArray gameSave;
    QByteArray systemSave;
    bool hasSystem{false};
    QString error;
};
class Ps2MemoryCard {
public:
    static Ps2CardExtract readImage(const QString& imagePath);
    static Ps2CardExtract readImageBytes(const QByteArray& image);
    static QByteArray buildImage(const QByteArray& gameSave, const QByteArray& systemSave = {}, QString* error = nullptr);
};
}
