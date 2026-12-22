#pragma once
#include "GameConfig.h"
#include "Launcher.h"
#include "Verification.h"
#include "input/GamepadInput.h"
#include <QObject>
#include <QFutureWatcher>
#include <QByteArray>
#include <QVariantList>
#include <QSettings>

namespace launcher {
class LauncherController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString gameDir READ gameDir CONSTANT)
    Q_PROPERTY(bool configValid READ configValid NOTIFY configChanged)
    Q_PROPERTY(QString configError READ configError NOTIFY configChanged)
    Q_PROPERTY(QString isoPath READ isoPath NOTIFY selectionChanged)
    Q_PROPERTY(QString biosPath READ biosPath NOTIFY selectionChanged)
    Q_PROPERTY(QString mecPath READ mecPath NOTIFY selectionChanged)
    Q_PROPERTY(QVariantList files READ files NOTIFY verificationChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY verificationChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY verificationChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY selectionChanged)
    Q_PROPERTY(bool gameRunning READ gameRunning NOTIFY gameRunningChanged)
    Q_PROPERTY(bool gameActive READ gameActive NOTIFY gameRunningChanged)
    Q_PROPERTY(QString launchError READ launchError NOTIFY statusChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusChanged)
    Q_PROPERTY(QString gamepadStatus READ gamepadStatus NOTIFY gamepadStatusChanged)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(bool browserOpen READ browserOpen NOTIFY browserChanged)
    Q_PROPERTY(QString browserMode READ browserMode NOTIFY browserChanged)
    Q_PROPERTY(QString browserPath READ browserPath NOTIFY browserChanged)
    Q_PROPERTY(QVariantList browserEntries READ browserEntries NOTIFY browserChanged)
    Q_PROPERTY(QString browserError READ browserError NOTIFY browserChanged)
    Q_PROPERTY(bool browserAtRoots READ browserAtRoots NOTIFY browserChanged)
public:
    explicit LauncherController(QString gameDir, ExpectedHashes expected = defaultExpectedHashes(), QObject* parent = nullptr);
    QString gameDir() const { return dir; }
    bool configValid() const { return validConfig; }
    QString configError() const { return errorConfig; }
    QString isoPath() const { return iso; }
    QString biosPath() const { return bios; }
    QString mecPath() const { return mec; }
    QVariantList files() const { return fileRows; }
    bool busy() const { return verifying; }
    bool ready() const { return verified.ready && !verifying; }
    bool dirty() const { return isDirty; }
    bool gameRunning() const { return game.isRunning(); }
    bool gameActive() const { return launching || game.isRunning(); }
    QString launchError() const { return launchErr; }
    QString statusMessage() const { return status; }
    QString gamepadStatus() const { return pad.statusText(); }
    QString appVersion() const { return "0.1.0"; }
    bool browserOpen() const { return pickerOpen; }
    QString browserMode() const { return pickerMode; }
    QString browserPath() const { return pickerPath; }
    QVariantList browserEntries() const { return entries; }
    QString browserError() const { return pickerError; }
    bool browserAtRoots() const { return roots; }
    Q_INVOKABLE void setIsoPath(const QString& path);
    Q_INVOKABLE void setBiosPath(const QString& path);
    Q_INVOKABLE void setMecPath(const QString& path);
    Q_INVOKABLE void verifyNow();
    Q_INVOKABLE bool saveConfig();
    Q_INVOKABLE void launchGame();
    Q_INVOKABLE void openBrowser(const QString& mode, const QString& startPath = {});
    Q_INVOKABLE void browserEnter(int index);
    Q_INVOKABLE void browserUp();
    Q_INVOKABLE void browserSetPath(const QString& path);
    Q_INVOKABLE void browserCancel();
    Q_INVOKABLE void browserRefresh();
    Q_INVOKABLE void saveUiGeometry(int w, int h);
    Q_INVOKABLE QVariantList loadUiGeometry() const;
    Q_INVOKABLE void triggerGamepadAction(int action);
signals:
    void configChanged();
    void selectionChanged();
    void verificationChanged();
    void statusChanged();
    void gameRunningChanged();
    void gameStarted();
    void gameFinished(int exitCode, bool crashed);
    void gameFailed(const QString& message);
    void gamepadStatusChanged();
    void gamepadAction(int action);
    void saved();
    void browserChanged();
private:
    void verifyAsync();
    void startVerification();
    void showCheckingRows();
    void applyVerification(const VerificationResult& result);
    void finishLaunchError(const QString& message);
    void startGameAfterVerification();
    void cancelLaunchIntent();
    void refreshBrowser();
    void setSelection(QString* target, const QString& path);
    QString dir, configFile, iso, bios, mec, savedIso, savedBios, savedMec;
    QByteArray launchConfigSnapshot;
    ExpectedHashes expected;
    GameConfig config;
    bool validConfig = false, verifying = false, pending = false, isDirty = false;
    bool hashRepairNeeded = false, launching = false, launchAfter = false;
    QString errorConfig, launchErr, status;
    VerificationResult verified;
    QVariantList fileRows;
    quint64 generation = 0;
    quint64 runningGeneration = 0;
    quint64 launchGeneration = 0;
    QFutureWatcher<VerificationResult> watcher;
    Launcher game;
    drakengard::GamepadInput pad;
    bool pickerOpen = false, roots = false;
    QString pickerMode, pickerPath, pickerError;
    QVariantList entries;
};
}
