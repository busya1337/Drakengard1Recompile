#pragma once
#include "GameConfig.h"
#include "Launcher.h"
#include "Verification.h"
#include "ControlSettings.h"
#include "ActionBindings.h"
#include "input/GamepadInput.h"
#include "saves/SaveManager.h"
#include <QObject>
#include <QFutureWatcher>
#include <QByteArray>
#include <QElapsedTimer>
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
    Q_PROPERTY(QString gamepadSourceLabel READ gamepadSourceLabel NOTIFY gamepadStatusChanged)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    Q_PROPERTY(bool browserOpen READ browserOpen NOTIFY browserChanged)
    Q_PROPERTY(QStringList controlProfiles READ controlProfiles NOTIFY controlsChanged)
    Q_PROPERTY(QString activeControlProfile READ activeControlProfile NOTIFY controlsChanged)
    Q_PROPERTY(QString controlDevice READ controlDevice NOTIFY controlsChanged)
    Q_PROPERTY(QString controlDeviceLabel READ controlDeviceLabel NOTIFY controlsChanged)
    Q_PROPERTY(QString controlDeviceType READ controlDeviceType NOTIFY controlsChanged)
    Q_PROPERTY(QString controlCaptureKind READ controlCaptureKind NOTIFY controlsChanged)
    Q_PROPERTY(QVariantList controlProfileOptions READ controlProfileOptions NOTIFY controlsChanged)
    Q_PROPERTY(QVariantList inputDeviceOptions READ inputDeviceOptions NOTIFY controlsChanged)
    Q_PROPERTY(QVariantList defaultControlProfileOptions READ defaultControlProfileOptions NOTIFY controlsChanged)
    Q_PROPERTY(bool controlProfileDeletable READ controlProfileDeletable NOTIFY controlsChanged)
    Q_PROPERTY(bool controlsDirty READ controlsDirty NOTIFY controlsChanged)
    Q_PROPERTY(QStringList controlConflicts READ controlConflicts NOTIFY controlsChanged)
    Q_PROPERTY(QString controlsError READ controlsError NOTIFY controlsChanged)
    Q_PROPERTY(QVariantList controlBindings READ controlBindings NOTIFY controlsChanged)
    Q_PROPERTY(QVariantList controlAxes READ controlAxes NOTIFY controlsChanged)
    Q_PROPERTY(QVariantList actionContexts READ actionContexts NOTIFY actionBindingsChanged)
    Q_PROPERTY(QString activeActionContext READ activeActionContext NOTIFY actionBindingsChanged)
    Q_PROPERTY(QString activeActionContextLabel READ activeActionContextLabel NOTIFY actionBindingsChanged)
    Q_PROPERTY(QVariantList actionBindings READ actionBindings NOTIFY actionBindingsChanged)
    Q_PROPERTY(QVariantList actionBindingSections READ actionBindingSections NOTIFY actionBindingsChanged)
    Q_PROPERTY(bool actionBindingsDirty READ actionBindingsDirty NOTIFY actionBindingsChanged)
    Q_PROPERTY(QStringList actionBindingConflicts READ actionBindingConflicts NOTIFY actionBindingsChanged)
    Q_PROPERTY(QString actionBindingsError READ actionBindingsError NOTIFY actionBindingsChanged)
    Q_PROPERTY(QString actionBindingsMessage READ actionBindingsMessage NOTIFY actionBindingsChanged)
    Q_PROPERTY(bool capturing READ capturing NOTIFY controlsChanged)
    Q_PROPERTY(QString captureKind READ captureKind NOTIFY controlsChanged)
    Q_PROPERTY(QString captureBindingId READ captureBindingId NOTIFY controlsChanged)
    Q_PROPERTY(QStringList gamepadPressedTokens READ gamepadPressedTokens NOTIFY gamepadRawChanged)
    Q_PROPERTY(bool gamepadConnected READ gamepadConnected NOTIFY gamepadStatusChanged)
    Q_PROPERTY(double gamepadLeftX READ gamepadLeftX NOTIFY gamepadRawChanged)
    Q_PROPERTY(double gamepadLeftY READ gamepadLeftY NOTIFY gamepadRawChanged)
    Q_PROPERTY(double gamepadRightX READ gamepadRightX NOTIFY gamepadRawChanged)
    Q_PROPERTY(double gamepadRightY READ gamepadRightY NOTIFY gamepadRawChanged)
    Q_PROPERTY(double gamepadLeftTrigger READ gamepadLeftTrigger NOTIFY gamepadRawChanged)
    Q_PROPERTY(double gamepadRightTrigger READ gamepadRightTrigger NOTIFY gamepadRawChanged)
    Q_PROPERTY(QVariantList gamepadEventLog READ gamepadEventLog NOTIFY gamepadLogChanged)
    Q_PROPERTY(int volume READ volume NOTIFY audioChanged)
    Q_PROPERTY(bool muted READ muted NOTIFY audioChanged)
    Q_PROPERTY(QString audioError READ audioError NOTIFY audioChanged)
    Q_PROPERTY(int activeSaveSlot READ activeSaveSlot NOTIFY savesChanged)
    Q_PROPERTY(QString activeSaveSlotName READ activeSaveSlotName NOTIFY savesChanged)
    Q_PROPERTY(QString activeSaveSlotInfo READ activeSaveSlotInfo NOTIFY savesChanged)
    Q_PROPERTY(bool activeSaveSlotValid READ activeSaveSlotValid NOTIFY savesChanged)
    Q_PROPERTY(QString activeSaveSlotProgress READ activeSaveSlotProgress NOTIFY savesChanged)
    Q_PROPERTY(QString activeSaveSlotDetails READ activeSaveSlotDetails NOTIFY savesChanged)
    Q_PROPERTY(QVariantList saveSlots READ saveSlots NOTIFY savesChanged)
    Q_PROPERTY(double mouseSensitivity READ mouseSensitivity NOTIFY mouseChanged)
    Q_PROPERTY(bool mouseInvertX READ mouseInvertX NOTIFY mouseChanged)
    Q_PROPERTY(bool mouseInvertY READ mouseInvertY NOTIFY mouseChanged)
    Q_PROPERTY(double mouseCenterRate READ mouseCenterRate NOTIFY mouseChanged)
    Q_PROPERTY(QString mouseError READ mouseError NOTIFY mouseChanged)
    Q_PROPERTY(QString perfOverlay READ perfOverlay NOTIFY graphicsChanged)
    Q_PROPERTY(QVariantList perfOverlayOptions READ perfOverlayOptions NOTIFY graphicsChanged)
    Q_PROPERTY(QString graphicsError READ graphicsError NOTIFY graphicsChanged)
    Q_PROPERTY(bool testMenuEnabled READ testMenuEnabled NOTIFY debugSettingsChanged)
    Q_PROPERTY(QString debugSettingsError READ debugSettingsError NOTIFY debugSettingsChanged)
    Q_PROPERTY(QString savesError READ savesError NOTIFY savesChanged)
    Q_PROPERTY(QString savesMessage READ savesMessage NOTIFY savesChanged)
    Q_PROPERTY(QString savesFolderPath READ savesFolderPath NOTIFY savesChanged)
    Q_PROPERTY(bool importChoiceOpen READ importChoiceOpen NOTIFY savesChanged)
    Q_PROPERTY(bool importChoiceCanCreateNew READ importChoiceCanCreateNew NOTIFY savesChanged)
    Q_PROPERTY(int importChoiceCurrentSlot READ activeSaveSlot NOTIFY savesChanged)
    Q_PROPERTY(int importChoiceNewSlot READ importChoiceNewSlot NOTIFY savesChanged)
    Q_PROPERTY(QString savePlayTime READ savePlayTime NOTIFY savesChanged)
    Q_PROPERTY(quint32 savePlayTimeSeconds READ savePlayTimeSeconds NOTIFY savesChanged)
    Q_PROPERTY(QString saveDataMessage READ saveDataMessage NOTIFY savesChanged)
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
    QString gamepadSourceLabel() const { return pad.sourceLabel(); }
    QString appVersion() const { return "0.1.0"; }
    bool browserOpen() const { return pickerOpen; }
    QStringList controlProfiles() const;
    QString activeControlProfile() const;
    QString controlDevice() const;
    QString controlDeviceLabel() const;
    QString controlDeviceType() const;
    QString controlCaptureKind() const;
    QVariantList controlProfileOptions() const;
    QVariantList inputDeviceOptions() const;
    QVariantList defaultControlProfileOptions() const;
    bool controlProfileDeletable() const;
    bool controlsDirty() const { return controlsDirtyState || !pendingBindingsRemovals.isEmpty(); }
    QStringList controlConflicts() const;
    QString controlsError() const { return controlError; }
    QVariantList controlBindings() const;
    QVariantList controlAxes() const;
    QVariantList actionContexts() const;
    QString activeActionContext() const { return actionContextId; }
    QString activeActionContextLabel() const;
    QVariantList actionBindings() const;
    QVariantList actionBindingSections() const;
    bool actionBindingsDirty() const { return actionBindingsDirtyState; }
    QStringList actionBindingConflicts() const;
    QString actionBindingsError() const { return actionBindingsErrorText; }
    QString actionBindingsMessage() const { return actionBindingsMessageText; }
    bool capturing() const { return captureActive; }
    QString captureKind() const { return captureType; }
    QString captureBindingId() const { return captureId; }
    QStringList gamepadPressedTokens() const { return pad.pressedTokens(); }
    bool gamepadConnected() const { return pad.connected(); }
    double gamepadLeftX() const { return pad.leftX(); }
    double gamepadLeftY() const { return pad.leftY(); }
    double gamepadRightX() const { return pad.rightX(); }
    double gamepadRightY() const { return pad.rightY(); }
    double gamepadLeftTrigger() const { return pad.leftTrigger(); }
    double gamepadRightTrigger() const { return pad.rightTrigger(); }
    QVariantList gamepadEventLog() const { return gamepadEventLogRows; }
    int volume() const { return gameVolume; }
    bool muted() const { return gameVolume == 0; }
    QString audioError() const { return audioErrorText; }
    int activeSaveSlot() const { return activeSaveSlotValue; }
    QString activeSaveSlotName() const;
    QString activeSaveSlotInfo() const { return activeSaveSlotInfoText; }
    bool activeSaveSlotValid() const { return activeSaveSlotValidValue; }
    QString activeSaveSlotProgress() const { return activeSaveSlotProgressText; }
    QString activeSaveSlotDetails() const { return activeSaveSlotDetailsText; }
    QVariantList saveSlots() const { return saveSlotRows; }
    double mouseSensitivity() const { return config.mouseSensitivity(); }
    bool mouseInvertX() const { return config.mouseInvertX(); }
    bool mouseInvertY() const { return config.mouseInvertY(); }
    double mouseCenterRate() const { return config.mouseCenterRate(); }
    QString mouseError() const { return mouseErrorText; }
    QString perfOverlay() const { return config.perfOverlay(); }
    QVariantList perfOverlayOptions() const;
    QString graphicsError() const { return graphicsErrorText; }
    bool testMenuEnabled() const { return config.testMenuEnabled(); }
    QString debugSettingsError() const { return debugSettingsErrorText; }
    QString savesError() const { return savesErrorText; }
    QString savesMessage() const { return savesMessageText; }
    QString savesFolderPath() const { return savesFolder; }
    bool importChoiceOpen() const { return importChoiceOpenValue; }
    bool importChoiceCanCreateNew() const { return importChoiceCanCreateNewValue; }
    int importChoiceNewSlot() const { return importChoiceNewSlotValue; }
    QString savePlayTime() const { return savePlayTimeText; }
    quint32 savePlayTimeSeconds() const { return savePlayTimeSecondsValue; }
    QString saveDataMessage() const { return saveDataMessageText; }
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
    Q_INVOKABLE void refreshGamepad();
    Q_INVOKABLE void clearGamepadEventLog();
    Q_INVOKABLE void selectControlProfile(const QString& name);
    Q_INVOKABLE void createControlProfile(const QString& baseProfile);
    Q_INVOKABLE void deleteControlProfile(const QString& name);
    Q_INVOKABLE void resetControlProfile();
    Q_INVOKABLE void resetControlAxes();
    Q_INVOKABLE void setControlDevice(const QString& device);
    Q_INVOKABLE void stepControlDevice(int delta);
    Q_INVOKABLE void startCapture(const QString& bindingId, const QString& kind);
    Q_INVOKABLE void captureKey(int qtKey);
    Q_INVOKABLE void capturePadToken(const QString& token);
    Q_INVOKABLE void cancelCapture();
    Q_INVOKABLE void adjustAxisDeadzone(int axis, bool up);
    Q_INVOKABLE void adjustAxisSensitivity(int axis, bool up);
    Q_INVOKABLE void setAxisInvert(int axis, bool invert);
    Q_INVOKABLE bool saveControls();
    Q_INVOKABLE bool saveInputSettings();
    Q_INVOKABLE bool selectActionContext(const QString& contextId);
    Q_INVOKABLE void cycleActionContext(int delta);
    Q_INVOKABLE void resetActionBindings();
    Q_INVOKABLE bool saveActionBindings();
    Q_INVOKABLE void setVolume(int value);
    Q_INVOKABLE void setMuted(bool muted);
    Q_INVOKABLE bool setMouseSettings(double sensitivity, bool invertX, bool invertY, double centerRate);
    Q_INVOKABLE bool setPerfOverlay(const QString& level);
    Q_INVOKABLE bool setTestMenuEnabled(bool enabled);
    Q_INVOKABLE void refreshSaves();
    Q_INVOKABLE bool setActiveSaveSlot(int slot);
    Q_INVOKABLE bool importPs2Save(QString sourcePath);
    Q_INVOKABLE bool acceptImportChoice(bool newSlot);
    Q_INVOKABLE void cancelImportChoice();
    Q_INVOKABLE bool exportActiveSlotToPs2(QString folder);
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
    void actionBindingsChanged();
    void gamepadRawChanged();
    void gamepadLogChanged();
    void audioChanged();
    void mouseChanged();
    void graphicsChanged();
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
    SaveManager savesManager() const;
    QString actionBindingsFilePath(const QString& profile) const;
    void loadActionBindingsForProfile(const QString& profile);
    void syncGamepadTarget();
    void refreshAfterGame();
    bool actionBindingsAllowProfileChange();
    bool preflightControlsSave(QString* error);
    bool preflightActionBindingsSave(QString* error);
    bool writeControlsFile(QString* error);
    bool writeActionBindingsFile(QString* error);
    void finalizeActionBindingsSuccess(bool clearsControlError);
    bool flushPendingBindingsRemovals();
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
    drakengard::ActionBindings actionBindingsData;
    QString actionBindingsProfile, actionBindingsBaselineText, actionBindingsErrorText, actionBindingsMessageText;
    QByteArray actionBindingsBaselineBytes;
    bool actionBindingsBaselineExists = false, actionBindingsIOError = false, actionBindingsDirtyState = false;
    QString actionContextId, captureActionId, captureActionContext;
    QStringList pendingBindingsRemovals;
    int gameVolume = 5, lastNonZeroVolume = 5;
    QString audioErrorText;
    QString mouseErrorText, debugSettingsErrorText, graphicsErrorText;
    ExpectedHashes expected;
    GameConfig config;
    bool validConfig = false, verifying = false, pending = false, isDirty = false;
    bool launching = false, launchAfter = false, gameStartedForRefresh = false;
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
    QElapsedTimer gamepadLogClock;
    QStringList gamepadLogPreviousTokens;
    QVariantList gamepadEventLogRows;
    bool pickerOpen = false;
    QString pickerMode;
    QString savesErrorText, savesMessageText, savesFolder, activeSaveSlotInfoText;
    QString activeSaveSlotProgressText, activeSaveSlotDetailsText;
    QString savePlayTimeText, saveDataMessageText;
    quint32 savePlayTimeSecondsValue = 0;
    int activeSaveSlotValue = 1;
    bool importChoiceOpenValue = false;
    bool importChoiceCanCreateNewValue = false;
    int importChoiceNewSlotValue = 0;
    QString importChoiceSourcePath;
    bool activeSaveSlotValidValue = false;
    QVariantList saveSlotRows;
};
}
