#pragma once
#include <QString>
#include <QVector>
namespace launcher { class GameConfig; }
namespace launcher {
struct ExpectedHashes {
 QString elf, iso, bios, bootPlan, hardwareState, mec;
 bool complete() const;
};
ExpectedHashes defaultExpectedHashes();
enum class FileState { Ok, Missing, Mismatch, UnsupportedProfile };
struct FileResult { QString name, path, message; FileState state; };
struct VerificationResult { QVector<FileResult> files; bool ready = false; };
struct VerificationInputs {
 QString iso, bios, mec, bootElf, bootPlan, hardwareState;
 QString bootPlanHash, hardwareStateHash, biosHash, mecHash;
 bool checkSelectedHashes = true;
};
QString sha256File(const QString& path, QString* error = nullptr);
QString discoverMec(const QString& biosPath);
VerificationInputs configVerificationInputs(const GameConfig& config, const QString& gameDir);
VerificationInputs wizardVerificationInputs(const GameConfig& config, const QString& gameDir,
                                             const QString& iso, const QString& bios,
                                             const QString& mec);
VerificationResult verifyFiles(const ExpectedHashes& expected, const VerificationInputs& inputs);
}
