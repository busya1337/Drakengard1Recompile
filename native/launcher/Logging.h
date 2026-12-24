#pragma once
#include <QByteArray>
#include <QString>

namespace launcher {
void appendLog(const QString& path, const QByteArray& data, qint64 maxBytes = 2 * 1024 * 1024);
QByteArray readLogTail(const QString& path, qint64 maxBytes);
void installQtMessageLogger(const QString& logPath);
}
