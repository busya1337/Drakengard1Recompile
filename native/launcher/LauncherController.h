#pragma once
#include "GameConfig.h"
#include "Launcher.h"
#include "Verification.h"
#include "ControlSettings.h"
#include "input/GamepadInput.h"
#include "saves/SavesManager.h"
#include <QObject>
#include <QFutureWatcher>
#include <QByteArray>
#include <QStringList>
#include <QUrl>
#include <QVariantList>

class UiSmokeTest;

namespace launcher {
class LauncherController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString gameDir READ gameDir CONSTANT)
    Q_PROPERTY(bool debugTabVisible READ debugTabVisible CONSTANT)
    Q_PROPERTY(bool buildRequired READ buildRequired NOTIFY buildChanged)
    Q_PROPERTY(bool buildActive READ buildActive NOTIFY buildChanged)
    Q_PROPERTY(bool buildFailed READ buildFailed NOTIFY buildChanged)
    Q_PROPERTY(QString buildStatus READ buildStatus NOTIFY buildChanged)
    Q_PROPERTY(int buildProgress READ buildProgress NOTIFY buildChanged)
    Q_PROPERTY(bool configValid READ configValid NOTIFY configChanged)
    Q_PROPERTY(QString configError READ configError NOTIFY configChanged)
    Q_PROPERTY(QString isoPath READ isoPath NOTIFY selectionChanged)
    Q_PROPERTY(QVariantList files READ files NOTIFY verificationChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY verificationChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY verificationChanged)
    Q_PROPERTY(QString verificationMessage READ verificationMessage NOTIFY verificationChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY selectionChanged)
    Q_PROPERTY(bool gameRunning READ gameRunning NOTIFY gameRunningChanged)
    Q_PROPERTY(bool gameActive READ gameActive NOTIFY gameRunningChanged)
    Q_PROPERTY(QString launchError READ launchError NOTIFY statusChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusChanged)
    Q_PROPERTY(QString gamepadStatus READ gamepadStatus NOTIFY gamepadStatusChanged)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(bool browserOpen READ browserOpen NOTIFY browserChanged)
    Q_PROPERTY(QStringList controlProfiles READ controlProfiles NOTIFY controlsChanged)
    Q_PROPERTY(QString activeControlProfile READ activeControlProfile NOTIFY controlsChanged)
    Q_PROPERTY(int controlDevice READ controlDevice NOTIFY controlsChanged)
    Q_PROPERTY(bool controlsDirty READ controlsDirty NOTIFY controlsChanged)
    Q_PROPERTY(QStringList controlConflicts READ controlConflicts NOTIFY controlsChanged)
    Q_PROPERTY(QString controlsError READ controlsError NOTIFY controlsChanged)
    Q_PROPERTY(QVariantList controlBindings READ controlBindings NOTIFY controlsChanged)
    Q_PROPERTY(QVariantList controlAxes READ controlAxes NOTIFY controlsChanged)
    Q_PROPERTY(bool capturing READ capturing NOTIFY controlsChanged)
    Q_PROPERTY(QString captureKind READ captureKind NOTIFY controlsChanged)
    Q_PROPERTY(QString captureBindingId READ captureBindingId NOTIFY controlsChanged)
    Q_PROPERTY(QStringList gamepadPressedTokens READ gamepadPressedTokens NOTIFY gamepadRawChanged)
    Q_PROPERTY(double gamepadLeftX READ gamepadLeftX NOTIFY gamepadRawChanged)
    Q_PROPERTY(double gamepadLeftY READ gamepadLeftY NOTIFY gamepadRawChanged)
    Q_PROPERTY(double gamepadRightX READ gamepadRightX NOTIFY gamepadRawChanged)
    Q_PROPERTY(double gamepadRightY READ gamepadRightY NOTIFY gamepadRawChanged)
    Q_PROPERTY(int volume READ volume NOTIFY audioChanged)
    Q_PROPERTY(bool muted READ muted NOTIFY audioChanged)
    Q_PROPERTY(QString audioError READ audioError NOTIFY audioChanged)
    Q_PROPERTY(double mouseSensitivity READ mouseSensitivity NOTIFY mouseChanged)
    Q_PROPERTY(bool mouseInvertX READ mouseInvertX NOTIFY mouseChanged)
    Q_PROPERTY(bool mouseInvertY READ mouseInvertY NOTIFY mouseChanged)
    Q_PROPERTY(double mouseCenterRate READ mouseCenterRate NOTIFY mouseChanged)
    Q_PROPERTY(QString mouseError READ mouseError NOTIFY mouseChanged)
    Q_PROPERTY(bool testMenuEnabled READ testMenuEnabled NOTIFY debugSettingsChanged)
    Q_PROPERTY(QString debugSettingsError READ debugSettingsError NOTIFY debugSettingsChanged)
    Q_PROPERTY(QString activeCardPath READ activeCardPath NOTIFY savesChanged)
    Q_PROPERTY(QString activeCardName READ activeCardName NOTIFY savesChanged)
    Q_PROPERTY(QString activeCardInfo READ activeCardInfo NOTIFY savesChanged)
    Q_PROPERTY(bool cardValid READ cardValid NOTIFY savesChanged)
    Q_PROPERTY(QString cardError READ cardError NOTIFY savesChanged)
    Q_PROPERTY(bool cardInUse READ cardInUse NOTIFY savesChanged)
    Q_PROPERTY(QVariantList backupEntries READ backupEntries NOTIFY savesChanged)
    Q_PROPERTY(QStringList backupWarnings READ backupWarnings NOTIFY savesChanged)
    Q_PROPERTY(QString savesError READ savesError NOTIFY savesChanged)
    Q_PROPERTY(QString savesMessage READ savesMessage NOTIFY savesChanged)
    Q_PROPERTY(QString savesFolderPath READ savesFolderPath NOTIFY savesChanged)
public:
    explicit LauncherController(QString gameDir, ExpectedHashes expected = defaultExpectedHashes(), QObject* parent = nullptr);
    QString gameDir() const { return dir; }
    bool debugTabVisible() const;
    bool buildRequired() const;
    bool buildActive() const { return kitBuildActive; }
    bool buildFailed() const { return kitBuildFailed; }
    QString buildStatus() const { return kitBuildStatus; }
    int buildProgress() const { return kitBuildProgress; }
    bool configValid() const { return validConfig; }
    QString configError() const { return errorConfig; }
    QString isoPath() const { return iso; }
    QVariantList files() const { return fileRows; }
    bool busy() const { return verifying; }
    bool ready() const { return verified.ready && !verifying; }
    QString verificationMessage() const { return verificationMessageText; }
    bool dirty() const { return isDirty; }
    bool gameRunning() const { return game.isRunning(); }
    bool gameActive() const { return launching || game.isRunning(); }
    QString launchError() const { return launchErr; }
    QString statusMessage() const { return status; }
    QString gamepadStatus() const { return pad.statusText(); }
    QString appVersion() const { return "0.1.0"; }
    bool browserOpen() const { return pickerOpen; }
    QStringList controlProfiles() const;
    QString activeControlProfile() const;
    int controlDevice() const;
    bool controlsDirty() const { return controlsDirtyState; }
    QStringList controlConflicts() const;
    QString controlsError() const { return controlError; }
    QVariantList controlBindings() const;
    QVariantList controlAxes() const;
    bool capturing() const { return captureActive; }
    QString captureKind() const { return captureType; }
    QString captureBindingId() const { return captureId; }
    QStringList gamepadPressedTokens() const { return pad.pressedTokens(); }
    double gamepadLeftX() const { return pad.leftX(); }
    double gamepadLeftY() const { return pad.leftY(); }
    double gamepadRightX() const { return pad.rightX(); }
    double gamepadRightY() const { return pad.rightY(); }
    int volume() const { return gameVolume; }
    bool muted() const { return gameVolume == 0; }
    QString audioError() const { return audioErrorText; }
    double mouseSensitivity() const { return config.mouseSensitivity(); }
    bool mouseInvertX() const { return config.mouseInvertX(); }
    bool mouseInvertY() const { return config.mouseInvertY(); }
    double mouseCenterRate() const { return config.mouseCenterRate(); }
    QString mouseError() const { return mouseErrorText; }
    bool testMenuEnabled() const { return config.testMenuEnabled(); }
    QString debugSettingsError() const { return debugSettingsErrorText; }
    QString activeCardPath() const { return activeCard; }
    QString activeCardName() const;
    QString activeCardInfo() const { return cardInfoText; }
    bool cardValid() const { return cardIsValid; }
    QString cardError() const { return cardErrorText; }
    bool cardInUse() const { return gameActive() || cardIsLocked; }
    QVariantList backupEntries() const { return backupRows; }
    QStringList backupWarnings() const { return backupWarningRows; }
    QString savesError() const { return savesErrorText; }
    QString savesMessage() const { return savesMessageText; }
    QString savesFolderPath() const { return savesFolder; }
    Q_INVOKABLE void setIsoPath(const QString& path);
    Q_INVOKABLE void verifyNow();
    Q_INVOKABLE bool saveConfig();
    Q_INVOKABLE QString debugLog() const;
    Q_INVOKABLE void startKitBuild();
    void reportInstalledLauncherHandoffFailed(const QString& program);
    Q_INVOKABLE void launchGame();
    Q_INVOKABLE void openBrowser(const QString& mode, const QString& startPath = {});
    Q_INVOKABLE void applyPickedPath(const QString& mode, const QUrl& url);
    Q_INVOKABLE void browserCancel();
    Q_INVOKABLE void saveUiGeometry(int w, int h);
    Q_INVOKABLE QVariantList loadUiGeometry() const;
    Q_INVOKABLE void triggerGamepadAction(int action);
    Q_INVOKABLE void selectControlProfile(const QString& name);
    Q_INVOKABLE void createControlProfile();
    Q_INVOKABLE void deleteControlProfile(const QString& name);
    Q_INVOKABLE void resetControlProfile();
    Q_INVOKABLE void setControlDevice(int device);
    Q_INVOKABLE void startCapture(const QString& bindingId, const QString& kind);
    Q_INVOKABLE void captureKey(int qtKey);
    Q_INVOKABLE void capturePadToken(const QString& token);
    Q_INVOKABLE void cancelCapture();
    Q_INVOKABLE void adjustAxisDeadzone(int axis, bool up);
    Q_INVOKABLE void adjustAxisSensitivity(int axis, bool up);
    Q_INVOKABLE void setAxisInvert(int axis, bool invert);
    Q_INVOKABLE bool saveControls();
    Q_INVOKABLE void setVolume(int value);
    Q_INVOKABLE void setMuted(bool muted);
    Q_INVOKABLE bool setMouseSettings(double sensitivity, bool invertX, bool invertY, double centerRate);
    Q_INVOKABLE bool setTestMenuEnabled(bool enabled);
    Q_INVOKABLE void refreshSaves();
    Q_INVOKABLE bool setActiveCard(QString path);
    Q_INVOKABLE bool createNewCard();
    Q_INVOKABLE bool createManualBackup(QString name);
    Q_INVOKABLE bool restoreBackup(QString id);
    Q_INVOKABLE bool deleteBackup(QString id);
    Q_INVOKABLE bool importCardFromPath(QString source);
    Q_INVOKABLE bool exportCardToFolder(QString folder);
    Q_INVOKABLE bool openSavesFolder();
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
    void pickerRequested(const QString& mode, const QUrl& startFolder, const QString& title, const QStringList& nameFilters, bool folderMode);
    void controlsChanged();
    void gamepadRawChanged();
    void audioChanged();
    void mouseChanged();
    void debugSettingsChanged();
    void savesChanged();
    void buildChanged();
    void installedLauncherReady(const QString& program, const QString& directory);
private:
    friend class ::UiSmokeTest; // Lets UI tests drive raw token transitions without hardware.
    void handlePadRawButton(const QString& token, const QStringList& pressed);
    void handlePadRawState(const QStringList& pressed);
    void verifyAsync();
    void startVerification();
    bool writeConfigNow();
    void showCheckingRows();
    void applyVerification(const VerificationResult& result);
    void finishLaunchError(const QString& message);
    void logEvent(const QString& message) const;
    void startGameAfterVerification();
    void cancelLaunchIntent();
    void setSelection(QString* target, const QString& path);
    bool persistLastVolume(int value);
    bool savesMutationAllowed();
    bool persistActiveCard(const QString& path);
    bool isManagedBackupPath(const QString& path) const;
    SavesManager savesManager() const;
    void maybeStartKitBuild();
    void failKitBuild(const QString& reason);
    void handleKitBuildOutput(const QByteArray& output);
    QString dir, configFile, iso, bootElf, savedIso;
    QByteArray launchConfigSnapshot;
    drakengard::ControlSettings controls = drakengard::ControlSettings::defaults();
    drakengard::ControlSettings savedControls = drakengard::ControlSettings::defaults();
    bool controlsDirtyState = false;
    bool controlsIOError = false, suppressPadNavigation = false;
    QString deferredPadToken;
    QByteArray configOriginalBytes;
    QString controlError, captureType, captureId;
    bool captureActive = false;
    int gameVolume = 5, lastNonZeroVolume = 5;
    QString audioErrorText;
    QString mouseErrorText, debugSettingsErrorText;
    ExpectedHashes expected;
    GameConfig config;
    bool validConfig = false, verifying = false, pending = false, isDirty = false;
    bool launching = false, launchAfter = false;
    QString errorConfig, launchErr, status, verificationMessageText;
    VerificationResult verified;
    QVariantList fileRows;
    quint64 generation = 0;
    quint64 runningGeneration = 0;
    quint64 launchGeneration = 0;
    QFutureWatcher<VerificationResult> watcher;
    Launcher game;
    QProcess kitBuild;
    QString kitRoot, kitInstallDir, kitBuildStatus;
    QByteArray kitBuildLineBuffer;
    bool kitBuildActive = false, kitBuildFailed = false, autoKitBuildAttempted = false;
    int kitBuildProgress = 0;
    QString cachedIsoPath, cachedIsoHash;
    qint64 cachedIsoSize = -1, cachedIsoMtime = -1;
    drakengard::GamepadInput pad;
    bool pickerOpen = false;
    QString pickerMode;
    QString activeCard, cardInfoText, cardErrorText, savesErrorText, savesMessageText, savesFolder;
    bool cardIsValid = false, cardIsLocked = false;
    QVariantList backupRows;
    QStringList backupWarningRows;
};
}
