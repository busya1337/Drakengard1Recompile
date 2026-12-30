#include "GameConfig.h"

#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <algorithm>
#include <filesystem>

namespace launcher {
namespace {
std::filesystem::path fsPath(const QString& path) {
#ifdef Q_OS_WIN
    return std::filesystem::path(path.toStdWString());
#else
    const auto encoded = QFile::encodeName(path);
    return std::filesystem::path(encoded.constData());
#endif
}
QString qString(const std::string& value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}
std::string bytes(const QByteArray& value) {
    return std::string(value.constData(), static_cast<std::size_t>(value.size()));
}
bool safePath(const QString& path) {
    return !path.isEmpty() && !path.contains('\n') && !path.contains('\r') && !path.contains(QChar(0));
}
bool validUtf8Path(const std::string& value) {
    const QString decoded = qString(value);
    return safePath(decoded) && decoded.toUtf8() == QByteArray(value.data(), static_cast<qsizetype>(value.size()));
}
}

QString GameConfig::configPath(const QString& gameDir) {
    return QDir(gameDir).filePath("config/Drakengard.ini");
}

bool GameConfig::read(const QString& file, GameConfig* out, QString* error) {
    const QString gameDir = QFileInfo(file).fileName() == "Drakengard.ini" &&
        QFileInfo(file).absolutePath().endsWith("/config")
        ? QFileInfo(file).absolutePath() + "/.." : QFileInfo(file).absolutePath();
    const QString normalizedDir = QDir::cleanPath(gameDir);
    std::string detail;
    if (!drakengard::config::ensureConfig(fsPath(normalizedDir), &detail)) {
        if (error) *error = QString::fromStdString(detail);
        return false;
    }
    drakengard::config::DrakengardConfig parsed;
    std::string raw;
    if (!drakengard::config::loadConfig(fsPath(normalizedDir), &parsed, &raw, &detail)) {
        if (error) *error = QString::fromStdString(detail);
        return false;
    }
    const auto& f = parsed.firmware;
    if (!drakengard::config::hasValidFirmwareShape(parsed) ||
        !validUtf8Path(f.bootElf) || !validUtf8Path(f.iso)) {
        if (error) *error = "config/Drakengard.ini has an invalid firmware path";
        return false;
    }
    GameConfig config;
    config.value = std::move(parsed);
    config.originalBytes = QByteArray(raw.data(), static_cast<qsizetype>(raw.size()));
    config.gameDirectory = normalizedDir;
    config.initializedState = true;
    *out = std::move(config);
    return true;
}

QString GameConfig::bootElf() const { return qString(value.firmware.bootElf); }
QString GameConfig::iso() const { return qString(value.firmware.iso); }
QString GameConfig::activeCard() const { return qString(value.activeCard); }

QString GameConfig::resolvePath(const QString& dir, const QString& path) {
    if (QDir::isAbsolutePath(path) || path.startsWith("//") ||
        (path.size() > 2 && path[1] == ':' && (path[2] == '/' || path[2] == '\\')))
        return QDir::cleanPath(path);
    return QDir::cleanPath(QDir(dir).absoluteFilePath(path));
}
QString GameConfig::formatPath(const QString& dir, const QString& path) {
    QString p = QDir::cleanPath(path).replace('\\', '/');
    QString d = QDir::cleanPath(dir).replace('\\', '/');
    if (p.size() > 1 && p[1] == ':') p[0] = p[0].toUpper();
    if (d.size() > 1 && d[1] == ':') d[0] = d[0].toUpper();
    if ((p.size() > 1 && p[1] == ':') != (d.size() > 1 && d[1] == ':')) return p;
    if (p.size() > 1 && p[1] == ':') {
        if (p.left(2).compare(d.left(2), Qt::CaseInsensitive) != 0) return p;
        const QString base = d.endsWith('/') ? d : d + '/';
        return p.startsWith(base, Qt::CaseInsensitive) ? p.mid(base.size()) : p;
    }
    return QDir(d).relativeFilePath(p).replace('\\', '/');
}
bool GameConfig::writeVerified(const QString& file, const QString& isoPath, QString* error) const {
    if (!initializedState || !safePath(isoPath)) {
        if (error) *error = "Invalid verified ISO path";
        return false;
    }
    const QString gameDir = QFileInfo(file).absolutePath().endsWith("/config")
        ? QFileInfo(file).absolutePath() + "/.." : QFileInfo(file).absolutePath();
    const QString formattedIso = formatPath(QDir::cleanPath(gameDir), isoPath);
    std::string raw;
    std::string detail;
    const bool ok = drakengard::config::updateConfig(fsPath(gameDirectory), bytes(originalBytes),
        [&](drakengard::config::DrakengardConfig& updated) {
            updated.firmware.iso = formattedIso.toUtf8().toStdString();
            return true;
        }, &raw, &detail);
    if (!ok && error) *error = QString::fromStdString(detail);
    return ok;
}
}
