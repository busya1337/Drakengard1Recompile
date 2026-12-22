#include "GameConfig.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <algorithm>

namespace launcher {
namespace {
QString clean(const QString& value) { return value; }

bool validHash(const QString& value) {
    return value.size() == 64 &&
           std::all_of(value.cbegin(), value.cend(), [](QChar c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           });
}

bool safePath(const QString& value) {
    return !value.isEmpty() && !value.contains('\n') && !value.contains('\r') &&
           !value.contains(QChar(0));
}
}

bool GameConfig::read(const QString& file, GameConfig* out, QString* error) {
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly)) {
        if (error) *error = "Cannot open Drakengard.ini: " + input.errorString();
        return false;
    }

    const QByteArray bytes = input.readAll();
    if (bytes.startsWith("\xef\xbb\xbf")) {
        if (error) *error = "UTF-8 BOM is not supported in Drakengard.ini";
        return false;
    }
    const QString text = QString::fromUtf8(bytes);
    if (text.toUtf8() != bytes) {
        if (error) *error = "Drakengard.ini is not valid UTF-8";
        return false;
    }

    GameConfig config;
    config.originalBytes = bytes;
    int start = 0;
    for (int i = 0; i < text.size(); ++i) {
        if (text[i] == '\r' && (i + 1 == text.size() || text[i + 1] != '\n')) {
            if (error) *error = "Lone CR is not supported in Drakengard.ini";
            return false;
        }
        if (text[i] == '\n') {
            const bool crlf = i > start && text[i - 1] == '\r';
            config.lines.push_back(text.mid(start, i - start - (crlf ? 1 : 0)));
            config.endings.push_back(crlf ? "\r\n" : "\n");
            start = i + 1;
        }
    }
    if (start < text.size() || text.isEmpty() || !text.endsWith('\n')) {
        config.lines.push_back(text.mid(start));
        config.endings.push_back({});
    }

    if (config.lines.size() < 10) {
        if (error) *error = "Drakengard.ini must contain ten lines";
        return false;
    }
    for (int i : {0, 1, 2, 4, 6, 8}) {
        if (!safePath(config.lines[i])) {
            if (error) *error = "Drakengard.ini has an empty or invalid path";
            return false;
        }
    }
    for (int i : {3, 5, 7, 9}) {
        if (!validHash(config.lines[i])) {
            if (error) *error = "Drakengard.ini has an invalid lowercase SHA-256";
            return false;
        }
    }
    config.initializedState = true;
    *out = config;
    return true;
}

QString GameConfig::bootElf() const { return lines.value(0); }
QString GameConfig::iso() const { return lines.value(1); }
QString GameConfig::bootPlan() const { return lines.value(2); }
QString GameConfig::bootPlanHash() const { return lines.value(3); }
QString GameConfig::hardwareState() const { return lines.value(4); }
QString GameConfig::hardwareHash() const { return lines.value(5); }
QString GameConfig::bios() const { return lines.value(6); }
QString GameConfig::biosHash() const { return lines.value(7); }
QString GameConfig::mec() const { return lines.value(8); }
QString GameConfig::mecHash() const { return lines.value(9); }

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

bool GameConfig::writeVerified(const QString& file, const QString& isoPath,
                               const QString& biosPath, const QString& biosSha,
                               const QString& mecPath, const QString& mecSha,
                               QString* error) const {
    if (!initializedState || lines.size() < 10) {
        if (error) *error = "Drakengard.ini was not loaded before saving";
        return false;
    }
    if (!safePath(isoPath) || !safePath(biosPath) || !safePath(mecPath)) {
        if (error) *error = "ISO, BIOS, and MEC paths must be non-empty and contain no line breaks or NUL";
        return false;
    }
    if (!validHash(biosSha) || !validHash(mecSha)) {
        if (error) *error = "Invalid verified hash";
        return false;
    }
    QStringList updated = lines;
    const QString dir = QFileInfo(file).absolutePath();
    updated[1] = formatPath(dir, isoPath);
    updated[6] = formatPath(dir, biosPath);
    updated[7] = biosSha;
    updated[8] = formatPath(dir, mecPath);
    updated[9] = mecSha;
    for (int i : {1, 6, 8}) {
        if (!safePath(updated[i])) {
            if (error) *error = "Formatted path is invalid";
            return false;
        }
    }

    {
        QFile current(file);
        if (!current.open(QIODevice::ReadOnly) || current.readAll() != originalBytes) {
            if (error) *error = "Drakengard.ini is missing or changed since it was read";
            return false;
        }
    }
    QByteArray data;
    for (qsizetype i = 0; i < updated.size(); ++i) {
        data += updated[i].toUtf8();
        if (i < endings.size()) data += endings[i];
    }
    QSaveFile output(file);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size() ||
        !output.commit()) {
        if (error) *error = output.errorString();
        return false;
    }
    return true;
}
}
