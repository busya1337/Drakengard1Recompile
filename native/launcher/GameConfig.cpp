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
bool validHash(const QString& value) {
    return value.size() == 64 && std::all_of(value.cbegin(), value.cend(), [](QChar c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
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
    const QStringList paths{qString(f.bootElf), qString(f.iso), qString(f.bootPlan),
                            qString(f.hardwareState), qString(f.bios), qString(f.mec)};
    const QStringList hashes{qString(f.bootPlanSha256), qString(f.hardwareStateSha256),
                             qString(f.biosSha256), qString(f.mecSha256)};
    if (!drakengard::config::hasValidFirmwareShape(parsed) ||
        std::any_of(paths.cbegin(), paths.cend(), [](const QString& path) { return !safePath(path); }) ||
        !validUtf8Path(f.bootElf) || !validUtf8Path(f.iso) || !validUtf8Path(f.bootPlan) ||
        !validUtf8Path(f.hardwareState) || !validUtf8Path(f.bios) || !validUtf8Path(f.mec) ||
        std::any_of(hashes.cbegin(), hashes.cend(), [](const QString& hash) { return !validHash(hash); })) {
        if (error) *error = "config/Drakengard.ini has an invalid firmware path or lowercase SHA-256";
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
QString GameConfig::bootPlan() const { return qString(value.firmware.bootPlan); }
QString GameConfig::bootPlanHash() const { return qString(value.firmware.bootPlanSha256); }
QString GameConfig::hardwareState() const { return qString(value.firmware.hardwareState); }
QString GameConfig::hardwareHash() const { return qString(value.firmware.hardwareStateSha256); }
QString GameConfig::bios() const { return qString(value.firmware.bios); }
QString GameConfig::biosHash() const { return qString(value.firmware.biosSha256); }
QString GameConfig::mec() const { return qString(value.firmware.mec); }
QString GameConfig::mecHash() const { return qString(value.firmware.mecSha256); }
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
bool GameConfig::writeVerified(const QString& file, const QString& isoPath, const QString& biosPath,
                               const QString& biosSha, const QString& mecPath, const QString& mecSha,
                               QString* error) const {
    if (!initializedState || !safePath(isoPath) || !safePath(biosPath) || !safePath(mecPath) ||
        !validHash(biosSha) || !validHash(mecSha)) {
        if (error) *error = "Invalid verified firmware paths or hashes";
        return false;
    }
    const QString gameDir = QFileInfo(file).absolutePath().endsWith("/config")
        ? QFileInfo(file).absolutePath() + "/.." : QFileInfo(file).absolutePath();
    const QString formattedIso = formatPath(QDir::cleanPath(gameDir), isoPath);
    const QString formattedBios = formatPath(QDir::cleanPath(gameDir), biosPath);
    const QString formattedMec = formatPath(QDir::cleanPath(gameDir), mecPath);
    std::string raw;
    std::string detail;
    const bool ok = drakengard::config::updateConfig(fsPath(gameDirectory), bytes(originalBytes),
        [&](drakengard::config::DrakengardConfig& updated) {
            updated.firmware.iso = formattedIso.toUtf8().toStdString();
            updated.firmware.bios = formattedBios.toUtf8().toStdString();
            updated.firmware.biosSha256 = biosSha.toStdString();
            updated.firmware.mec = formattedMec.toUtf8().toStdString();
            updated.firmware.mecSha256 = mecSha.toStdString();
            return true;
        }, &raw, &detail);
    if (!ok && error) *error = QString::fromStdString(detail);
    return ok;
}
}
