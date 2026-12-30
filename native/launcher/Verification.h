#pragma once
#include <QString>
#include <QVector>
namespace launcher { class GameConfig; }
namespace launcher {
struct ExpectedHashes {
 QString elf, iso;
 bool complete() const;
};
ExpectedHashes defaultExpectedHashes();
enum class FileState { Ok, Missing, Mismatch, UnsupportedProfile };
struct FileResult { QString name, path, message; FileState state; };
struct VerificationResult { QVector<FileResult> files; bool ready = false; };
struct VerificationInputs {
 QString iso, bootElf, gameDir;
 QString cachedIsoPath, cachedIsoHash;
 qint64 cachedIsoSize = -1, cachedIsoMtime = -1;
};
QString sha256File(const QString& path, QString* error = nullptr);
VerificationInputs configVerificationInputs(const GameConfig& config, const QString& gameDir);
VerificationInputs wizardVerificationInputs(const GameConfig& config, const QString& gameDir,
                                               const QString& iso);
VerificationResult verifyFiles(const ExpectedHashes& expected, const VerificationInputs& inputs);
bool extractElfFromIso(const QString& isoPath, const QString& destinationPath,
                       const QString& expectedElfSha256, QString* error = nullptr);
VerificationResult verifyAndExtract(const ExpectedHashes& expected, const VerificationInputs& inputs);
}
