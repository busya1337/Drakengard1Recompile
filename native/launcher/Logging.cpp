#include "Logging.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QSaveFile>
#include <QtGlobal>

namespace launcher {
namespace {
QMutex mutex;
QString qtLogPath;
QtMessageHandler previousHandler = nullptr;
void qtMessageHandler(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (type >= QtWarningMsg) {
        const char* levels[] = {"debug", "warning", "critical", "fatal", "info"};
        const auto level = type == QtWarningMsg ? "warning" : type == QtCriticalMsg ? "critical" : "fatal";
        const QString line = QStringLiteral("%1 [%2] %3:%4 %5\n")
            .arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs),
                 QString::fromLatin1(level), QString::fromUtf8(context.file ? context.file : ""),
                 QString::number(context.line), message);
        appendLog(qtLogPath, line.toUtf8());
    }
    if (previousHandler) previousHandler(type, context, message);
    else {
        const auto fallback = qFormatLogMessage(type, context, message);
        fprintf(stderr, "%s\n", fallback.toLocal8Bit().constData());
    }
}
}
void appendLog(const QString& path, const QByteArray& data, qint64 maxBytes) {
    if (path.isEmpty() || maxBytes <= 0) return;
    QMutexLocker lock(&mutex);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::ReadWrite)) return;
    if (file.size() + data.size() > maxBytes) {
        const qint64 keep = maxBytes / 2;
        const qint64 start = qMax<qint64>(0, file.size() - keep);
        if (!file.seek(start)) { file.close(); return; }
        QByteArray tail = file.readAll();
        file.close();
        const QString targetPath = QFileInfo(path).canonicalFilePath();
        if (targetPath.isEmpty()) return;
        QSaveFile replacement(targetPath);
        if (!replacement.open(QIODevice::WriteOnly)) return;
        replacement.write(tail);
        replacement.write(data);
        if (replacement.size() > maxBytes) {
            replacement.cancelWriting();
            QSaveFile capped(targetPath);
            if (!capped.open(QIODevice::WriteOnly)) return;
            QByteArray combined = tail + data;
            capped.write(combined.right(static_cast<qsizetype>(maxBytes)));
            capped.commit();
            return;
        }
        replacement.commit();
        return;
    }
    file.seek(file.size());
    file.write(data);
}
QByteArray readLogTail(const QString& path, qint64 maxBytes) {
    QFile file(path);
    if (maxBytes <= 0 || !file.open(QIODevice::ReadOnly)) return {};
    if (file.size() > maxBytes) file.seek(file.size() - maxBytes);
    return file.readAll();
}
void installQtMessageLogger(const QString& logPath) {
    qtLogPath = logPath;
    previousHandler = qInstallMessageHandler(qtMessageHandler);
}
}
