#include "LauncherController.h"
#include "IniFile.h"
#include "Logging.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QDesktopServices>
#include <QUrl>
#include <QFuture>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QDateTime>
#include "DrakengardConfig.h"
#include <Qt>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <filesystem>
#include <limits>

namespace launcher {
namespace {
QString keyLabel(const QString& key) {
    if (key == "None") return "—";
    if (key == "Enter") return "Enter";
    if (key == "Backspace") return "Backspace";
    if (key == "Space") return "Пробел";
    if (key == "Escape") return "Esc";
    if (key == "LeftShift") return "Левый Shift";
    if (key == "RightShift") return "Правый Shift";
    if (key == "LeftCtrl") return "Левый Ctrl";
    if (key == "RightCtrl") return "Правый Ctrl";
    if (key == "LeftAlt") return "Левый Alt";
    if (key == "RightAlt") return "Правый Alt";
    return key;
}
QString padLabel(const QString& token) {
    if (token == "None") return "—";
    if (token == "SOUTH") return "Юг";
    if (token == "EAST") return "Восток";
    if (token == "NORTH") return "Север";
    if (token == "WEST") return "Запад";
    if (token.startsWith("DPAD_")) return token.mid(5);
    return token;
}
QString gamepadEventLabel(const QString& token) {
    if (token == "SOUTH") return QStringLiteral("Button X");
    if (token == "EAST") return QStringLiteral("Button O");
    if (token == "NORTH") return QStringLiteral("Button Triangle");
    if (token == "WEST") return QStringLiteral("Button Square");
    if (token == "L1" || token == "R1" || token == "L2" || token == "R2" ||
        token == "L3" || token == "R3") return token;
    if (token == "START") return QStringLiteral("Start");
    if (token == "SELECT") return QStringLiteral("Select");
    if (token == "DPAD_UP") return QStringLiteral("D-pad Up");
    if (token == "DPAD_DOWN") return QStringLiteral("D-pad Down");
    if (token == "DPAD_LEFT") return QStringLiteral("D-pad Left");
    if (token == "DPAD_RIGHT") return QStringLiteral("D-pad Right");
    return {};
}
std::filesystem::path fsPath(const QString& path) {
#ifdef Q_OS_WIN
    return std::filesystem::path(path.toStdWString());
#else
    const auto encoded = QFile::encodeName(path);
    return std::filesystem::path(encoded.constData());
#endif
}
QString qPath(const std::filesystem::path& path) {
#ifdef Q_OS_WIN
    return QString::fromStdWString(path.wstring());
#else
    return QFile::decodeName(path.c_str());
#endif
}
QString qsv(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}
QString bindingTokenLabel(std::string_view device, const drakengard::Binding& binding) {
    const QString raw = qsv(drakengard::bindingName(binding));
    return drakengard::isKeyboardDevice(device) ? keyLabel(raw) : padLabel(raw);
}
QString deviceLabel(std::string_view device) {
    if (drakengard::isKeyboardDevice(device)) return QStringLiteral("Клавиатура");
    const int index = drakengard::gamepadIndex(device);
    if (index >= 0) return QStringLiteral("Геймпад %1").arg(index + 1);
    return qsv(device);
}
QStringList actionContextOrder() {
    QStringList result;
    for (const auto& descriptor : drakengard::actionCatalog()) {
        const QString context = qsv(descriptor.context);
        if (!result.contains(context)) result.append(context);
    }
    return result;
}
QString saveProgressText(const SaveSlotInfo& save) {
    if (!save.valid) return {};
    static const QStringList chapterOne{
        "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12"
    };
    static const QStringList chapterTwo{
        "1", "2", "3", "4", "5", "V", "6", "7", "8", "9", "IX", "X", "XI", "XII", "XIII", "XIV"
    };
    static const QStringList chapterThree{
        "1", "2", "3", "4", "IV", "5", "6", "7", "8", "9", "IX", "X", "XI", "XII", "XIII", "XIV", "XV"
    };
    if (save.storyGroup == 0) return QStringLiteral("Глобальные флаги");
    const QStringList* verses = nullptr;
    if (save.storyGroup == 1) verses = &chapterOne;
    else if (save.storyGroup == 2) verses = &chapterTwo;
    else if (save.storyGroup == 3) verses = &chapterThree;
    const QString verse = verses && save.storySlot < static_cast<quint32>(verses->size())
        ? verses->at(static_cast<int>(save.storySlot))
        : QString::number(static_cast<quint64>(save.storySlot) + 1);
    return QStringLiteral("Глава %1 · Стих %2").arg(save.storyGroup).arg(verse);
}
QString saveDetailsText(const SaveSlotInfo& save) {
    if (!save.valid) return {};
    return QStringLiteral("Персонаж ур. %1 · Дракон ур. %2 · Оружие: %3")
        .arg(save.characterLevel).arg(save.dragonLevel).arg(save.weaponCount);
}
bool updateConfigFile(const QString& dir, QByteArray* raw,
                      const std::function<bool(drakengard::config::DrakengardConfig&)>& mutate,
                      QString* error) {
    std::string updated, detail;
    if (!drakengard::config::updateConfig(fsPath(dir), std::string(raw->constData(), static_cast<std::size_t>(raw->size())),
                                          mutate, &updated, &detail)) {
        if (error) *error = QString::fromStdString(detail);
        return false;
    }
    *raw = QByteArray(updated.data(), static_cast<qsizetype>(updated.size()));
    return true;
}
}

LauncherController::LauncherController(QString gameDir, ExpectedHashes hashes, QObject* parent)
    : QObject(parent), dir(QDir::cleanPath(std::move(gameDir))), configFile(GameConfig::configPath(dir)), expected(std::move(hashes)), game(this), kitBuild(this), pad(this) {
    gamepadLogClock.start();
    for (const QString& candidate : {dir, QFileInfo(dir).absolutePath()}) {
        if (QFileInfo::exists(QDir(candidate).filePath("manifest.json")) &&
            QFileInfo::exists(QDir(candidate).filePath("source/scripts/local_setup.py")) &&
            QFileInfo::exists(QDir(candidate).filePath("toolchain/python/python.exe"))) {
            kitRoot = candidate;
            kitInstallDir = QDir(candidate).filePath("out/Drakengard");
            break;
        }
    }
    logEvent(QString("Launcher started version %1; gameDir=%2").arg(appVersion(), dir));
    connect(&kitBuild, &QProcess::readyReadStandardOutput, this, [this] {
        handleKitBuildOutput(kitBuild.readAllStandardOutput());
    });
    connect(&kitBuild, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) failKitBuild(kitBuild.errorString());
    });
    connect(&kitBuild, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
            [this](int code, QProcess::ExitStatus exitStatus) {
        handleKitBuildOutput(kitBuild.readAllStandardOutput());
        if (!kitBuildActive) return;
        if (code != 0 || exitStatus != QProcess::NormalExit) {
            const QString output = QString::fromUtf8(kitBuildLineBuffer).trimmed();
            failKitBuild(output.isEmpty() ? QString("Код завершения %1").arg(code) : output.right(180));
            return;
        }
        const QString installedLauncher = QDir(kitInstallDir).filePath("DrakengardLauncher.exe");
        if (!QFileInfo(installedLauncher).isFile()) {
            failKitBuild("Не найден установленный DrakengardLauncher.exe.");
            return;
        }
        kitBuildActive = false;
        kitBuildFailed = false;
        kitBuildProgress = 100;
        kitBuildStatus = "Сборка завершена.";
        logEvent("Kit build succeeded: " + installedLauncher);
        emit buildChanged();
        emit installedLauncherReady(installedLauncher, kitInstallDir);
    });
    connect(&game, &Launcher::outputReceived, this, [this](const QByteArray& output) {
        appendLog(QDir(dir).filePath("logs/game.log"), output);
    });
    connect(&watcher, &QFutureWatcher<VerificationResult>::finished, this, [this] {
        const auto result = watcher.result();
        verifying = false;
        const bool current = runningGeneration == generation;
        if (current) applyVerification(result);
        else pending = true;
        if (pending) {
            pending = false; verifying = true; showCheckingRows(); startVerification();
        } else {
            emit verificationChanged();
            if (current && launchAfter && launchGeneration == runningGeneration) {
                if (result.ready) startGameAfterVerification();
                else finishLaunchError("Проверка перед запуском не пройдена.");
            }
        }
    });
    connect(&game, &Launcher::started, this, [this] { gameStartedForRefresh=true; logEvent("Game started"); launching=false; launchAfter=false; launchErr.clear(); status.clear(); emit statusChanged(); emit gameRunningChanged(); emit savesChanged(); emit gameStarted(); });
    connect(&game, &Launcher::finished, this, [this](int code, QProcess::ExitStatus state) {
        logEvent(QString("Game finished exitCode=%1 crashed=%2").arg(code).arg(state == QProcess::CrashExit));
        launching=false; launchAfter=false;
        status = state == QProcess::CrashExit ? QString("Игра завершилась с ошибкой (код %1)").arg(code) : QString("Игра завершена. Код выхода: %1").arg(code);
        emit statusChanged(); emit gameRunningChanged();
        if (gameStartedForRefresh) refreshAfterGame();
        gameStartedForRefresh=false;
        syncGamepadTarget();
        refreshSaves(); emit gameFinished(code, state == QProcess::CrashExit);
    });
    connect(&game, &Launcher::errorOccurred, this, [this](const QString& e) { if (gameStartedForRefresh) { refreshAfterGame(); gameStartedForRefresh=false; } finishLaunchError(e); });
    connect(&pad, &drakengard::GamepadInput::statusChanged, this, &LauncherController::gamepadStatusChanged);
    connect(&pad, &drakengard::GamepadInput::rawStateChanged, this, &LauncherController::gamepadRawChanged);
    connect(&pad, &drakengard::GamepadInput::rawStateChanged, this, [this] {
        handlePadRawState(pad.pressedTokens());
    });
    connect(&pad, &drakengard::GamepadInput::rawButtonPressed, this, [this](const QString& token) {
        handlePadRawButton(token, pad.pressedTokens());
    });
    connect(&pad, &drakengard::GamepadInput::actionTriggered, this, [this](auto action) {
        if (!gameActive() && !suppressPadNavigation && !captureActive)
            emit gamepadAction(static_cast<int>(action));
    });
    validConfig = GameConfig::read(configFile, &config, &errorConfig);
    logEvent(validConfig ? "Config valid" : "Config invalid: " + errorConfig);
    if (validConfig) {
        configOriginalBytes = config.rawBytes();
        controls = config.controls();
        gameVolume = config.volume() >= 0 && config.volume() <= 100 ? config.volume() : 5;
        lastNonZeroVolume = config.lastVolume() > 0 && config.lastVolume() <= 100 ? config.lastVolume() : 5;
        activeSaveSlotValue = qMax(1, config.activeSlot());
    } else {
        controlsIOError = true;
        controlError = "Не удалось прочитать config/Drakengard.ini.";
    }
    const auto profileDefaults = drakengard::ControlSettings::defaults();
    for (const auto& [name, profile] : profileDefaults.profiles)
        if (!controls.profiles.contains(name)) controls.profiles.emplace(name, profile);
    if (!controls.profiles.contains(controls.active))
        controls.active = controls.profiles.contains("default_keyboard")
            ? "default_keyboard" : profileDefaults.active;
    controls.normalizeActiveProfiles();
    savedControls = controls;
    loadActionBindingsForProfile(QString::fromStdString(controls.active));
    syncGamepadTarget();
    refreshSaves();
    if (gameVolume > 0) {
        lastNonZeroVolume = gameVolume;
    }
    if (validConfig) {
        iso=GameConfig::resolvePath(dir,config.iso()); bootElf=GameConfig::resolvePath(dir,config.bootElf());
        savedIso=iso; isDirty=false;
        verifyAsync();
    } else { verified.ready=false; emit configChanged(); }
}
bool LauncherController::debugTabVisible() const {
    const QByteArray override = qgetenv("DRAKENGARD_DEBUG_TAB");
    if (!override.isEmpty()) return override != "0";
#ifdef DRAKENGARD_CANARY_BUILD
    return true;
#elif defined(DRAKENGARD_DEBUG_BUILD)
    return true;
#else
    return false;
#endif
}
void LauncherController::logEvent(const QString& message) const {
    const auto line = QStringLiteral("%1 %2\n").arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs), message);
    appendLog(QDir(dir).filePath("logs/launcher.log"), line.toUtf8());
}
QString LauncherController::debugLog() const {
    auto launcherLog = QString::fromUtf8(readLogTail(QDir(dir).filePath("logs/launcher.log"), 256 * 1024));
    auto gameLog = QString::fromUtf8(readLogTail(QDir(dir).filePath("logs/game.log"), 512 * 1024));
    if (gameLog.isEmpty()) gameLog = "(вывод игры пока отсутствует)";
    QString result = "=== Лог лаунчера ===\n" + launcherLog + "\n=== Лог игры ===\n" + gameLog;
    const QString buildPath = QDir(dir).filePath("logs/build.log");
    if (QFileInfo::exists(buildPath))
        result += "\n=== Лог сборки ===\n" + QString::fromUtf8(readLogTail(buildPath, 512 * 1024));
    return result;
}
bool LauncherController::buildRequired() const {
    if (kitRoot.isEmpty()) return false;
#ifdef Q_OS_WIN
    return !QFileInfo(QDir(dir).filePath("Drakengard.exe")).isFile();
#else
    return !QFileInfo(QDir(dir).filePath("Drakengard")).isFile();
#endif
}
void LauncherController::maybeStartKitBuild() {
    if (autoKitBuildAttempted || !buildRequired() || kitBuildActive || gameActive() ||
        !configValid() || !ready() || isDirty) return;
    autoKitBuildAttempted = true;
    startKitBuild();
}
void LauncherController::startKitBuild() {
    if (kitRoot.isEmpty() || !buildRequired() || kitBuildActive || gameActive() ||
        !configValid() || !ready() || isDirty) return;
    autoKitBuildAttempted = true;
    kitBuildLineBuffer.clear();
    kitBuildActive = true;
    kitBuildFailed = false;
    kitBuildProgress = 0;
    kitBuildStatus = "Сборка раннера…";
    emit buildChanged();
    const QString python = QDir(kitRoot).filePath("toolchain/python/python.exe");
    const QString setup = QDir(kitRoot).filePath("source/scripts/local_setup.py");
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert("PYTHONDONTWRITEBYTECODE", "1");
    environment.insert("PYTHONUTF8", "1");
    kitBuild.setProcessEnvironment(environment);
    kitBuild.setProcessChannelMode(QProcess::MergedChannels);
    kitBuild.setWorkingDirectory(kitRoot);
    kitBuild.start(python, {setup, "--kit", kitRoot, "--iso", iso, "--install-dir", kitInstallDir});
    logEvent("Kit build started: " + kitRoot);
}
void LauncherController::failKitBuild(const QString& reason) {
    if (!kitBuildActive) return;
    kitBuildActive = false;
    kitBuildFailed = true;
    kitBuildStatus = "Сборка не удалась: " + reason;
    logEvent(kitBuildStatus);
    emit buildChanged();
}
void LauncherController::reportInstalledLauncherHandoffFailed(const QString& program) {
    kitBuildActive = false;
    kitBuildFailed = true;
    kitBuildStatus = "Не удалось открыть установленный лаунчер: " + program;
    logEvent(kitBuildStatus);
    emit buildChanged();
}
void LauncherController::handleKitBuildOutput(const QByteArray& output) {
    if (output.isEmpty()) return;
    appendLog(QDir(dir).filePath("logs/build.log"), output);
    kitBuildLineBuffer += output;
    const auto lines = kitBuildLineBuffer.split('\n');
    kitBuildLineBuffer = lines.last();
    for (int i = 0; i + 1 < lines.size(); ++i) {
        const auto json = QJsonDocument::fromJson(lines[i]).object();
        const QString stage = json.value("stage").toString().toLower();
        if (stage.isEmpty()) continue;
        const QMap<QString, int> progress{{"verify-inputs",5},{"workspace",10},{"prepare",30},
            {"translate",50},{"build",75},{"package",85},{"launcher",90},{"validate",95},{"activate",99}};
        for (auto it = progress.cbegin(); it != progress.cend(); ++it)
            if (stage.contains(it.key())) kitBuildProgress = qMax(kitBuildProgress, it.value());
        if (stage.contains("prepar")) kitBuildStatus = "Сборка: подготовка…";
        else if (stage.contains("translat")) kitBuildStatus = "Сборка: трансляция…";
        else if (stage.contains("build") || stage.contains("compile")) kitBuildStatus = "Сборка: сборка…";
        else if (stage.contains("packag")) kitBuildStatus = "Сборка: упаковка…";
        else if (stage.contains("launcher")) kitBuildStatus = "Сборка: лаунчер…";
        else if (stage.contains("verif") || stage.contains("validat")) kitBuildStatus = "Сборка: проверка…";
        else if (stage.contains("activat")) kitBuildStatus = "Сборка: активация…";
        else kitBuildStatus = "Сборка раннера…";
        emit buildChanged();
    }
}
void LauncherController::showCheckingRows() {
    verificationMessageText.clear();
    const QStringList names{"Образ игры (ISO)", "boot.elf"};
    const QStringList paths{iso,bootElf};
    fileRows.clear();
    for (int i=0;i<names.size();++i)
        fileRows.push_back(QVariantMap{{"name",names[i]},{"path",paths[i]},{"state","checking"},{"message","Проверка…"}});
}
void LauncherController::applyVerification(const VerificationResult& result) {
    if (!result.files.isEmpty() && result.files[0].state == FileState::Ok) {
        const QFileInfo info(iso);
        cachedIsoPath = QDir::cleanPath(info.absoluteFilePath()); cachedIsoSize = info.size();
        cachedIsoMtime = info.lastModified().toMSecsSinceEpoch(); cachedIsoHash = expected.iso;
    } else { cachedIsoPath.clear(); cachedIsoHash.clear(); cachedIsoSize = cachedIsoMtime = -1; }
    verified = result;
    if (!result.ready) isDirty = true;
    QStringList details;
    fileRows.clear();
    const QStringList names{"Образ игры (ISO)", "boot.elf"};
    const QStringList paths{iso, bootElf};
    for (int i = 0; i < 2; ++i) {
        const FileResult f = i < result.files.size() ? result.files[i] : FileResult{};
        if (f.state != FileState::Ok) {
            logEvent(QString("Verification failure: %1 (%2): %3").arg(f.name, f.path, f.message));
            details << QString("%1 (%2): %3").arg(f.name, f.path, f.message);
        }
        const char* state = f.state == FileState::Ok ? "ok" : f.state == FileState::Missing ? "missing" :
            f.state == FileState::Mismatch ? "mismatch" : "unsupported";
        fileRows.push_back(QVariantMap{{"name", names[i]}, {"path", paths[i]}, {"state", state}, {"message", f.message}});
    }
    verificationMessageText = details.join('\n');
    if (result.ready && !isDirty) maybeStartKitBuild();
}

void LauncherController::verifyAsync() {
    if (!validConfig) return;
    ++generation;
    verifying=true;
    showCheckingRows();
    emit verificationChanged();
    if (watcher.isRunning()) { pending=true; return; }
    startVerification();
}
void LauncherController::startVerification() {
    if (!validConfig || watcher.isRunning()) { pending=true; return; }
    runningGeneration=generation;
    const auto c=config; const auto e=expected; const auto d=dir; const auto i=iso;
    VerificationInputs inputs = i==savedIso ? configVerificationInputs(c,d) : wizardVerificationInputs(c,d,i);
    if (!launchAfter) {
        inputs.cachedIsoPath = cachedIsoPath; inputs.cachedIsoSize = cachedIsoSize;
        inputs.cachedIsoMtime = cachedIsoMtime; inputs.cachedIsoHash = cachedIsoHash;
    }
    watcher.setFuture(QtConcurrent::run([e,inputs] { return verifyAndExtract(e, inputs); }));
}
void LauncherController::setSelection(QString* target,const QString& path) {
    if (gameActive()) { launchErr="Пути нельзя менять во время игры."; emit statusChanged(); return; }
    if (path.isEmpty() || path.contains('\n') || path.contains('\r') || path.contains(QChar(0))) { launchErr="Путь не должен быть пустым или содержать перевод строки."; emit statusChanged(); return; }
    const QString selected=GameConfig::resolvePath(dir,path);
    if (*target == selected) return;
    cancelLaunchIntent(); *target=selected;
    logEvent("Path selected: ISO=" + selected); isDirty=(iso!=savedIso); launchErr.clear();
    emit selectionChanged(); emit statusChanged(); verifyAsync();
}
void LauncherController::setIsoPath(const QString& p) { setSelection(&iso,p); }

void LauncherController::verifyNow() {
    if (gameActive()) { launchErr="Проверку нельзя запускать во время игры."; emit statusChanged(); return; }
    if (!verifying && !watcher.isRunning()) verifyAsync();
}
bool LauncherController::saveConfig() {
    if (gameActive()) { launchErr="Настройки нельзя сохранять во время игры."; emit statusChanged(); return false; }
    return writeConfigNow();
}
bool LauncherController::writeConfigNow() {
    if (!expected.complete() || !ready() || !isDirty) { logEvent("saveConfig failed: profile not ready or unchanged"); return false; }
    QString error;
    if (!config.writeVerified(configFile,iso,&error)) { logEvent("saveConfig failed: " + error); launchErr=error; emit statusChanged(); return false; }
    if (!GameConfig::read(configFile,&config,&error)) { logEvent("saveConfig failed: " + error); launchErr=error; emit statusChanged(); return false; }
    configOriginalBytes = config.rawBytes();
    iso=GameConfig::resolvePath(dir,config.iso()); bootElf=GameConfig::resolvePath(dir,config.bootElf());
    savedIso=iso; isDirty=false;
    verifying=false; pending=false; ++generation;
    applyVerification(verified);
    status="Профиль сохранён."; launchErr.clear();
    logEvent("saveConfig succeeded"); emit selectionChanged(); emit configChanged(); emit verificationChanged(); emit statusChanged(); emit saved();
    maybeStartKitBuild();
    return true;
}
void LauncherController::launchGame() {
    if (buildRequired()) {
        launchErr = kitBuildActive ? "Дождитесь завершения сборки." : "Сначала дождитесь сборки раннера.";
        emit statusChanged();
        return;
    }
    if (gameActive()) return;
    refreshSaves();
    if (SaveManager::isSlotInUse(savesManager().slotPath(activeSaveSlotValue))) {
        finishLaunchError("Слот сохранения используется другим процессом.");
        return;
    }
    if (!ready()) { finishLaunchError(verifying?"Проверка файлов ещё выполняется.":"Файлы игры не готовы."); return; }
    if (isDirty && !saveConfig()) {
        finishLaunchError(launchErr.isEmpty()?"Не удалось сохранить проверенный профиль.":launchErr); return;
    }
    launching=true;
    pad.setEnabled(false);
    emit gameRunningChanged();
    emit savesChanged();
    QFile snapshotFile(configFile);
    if (!snapshotFile.open(QIODevice::ReadOnly)) { finishLaunchError("Не удалось прочитать config/Drakengard.ini перед запуском."); return; }
    launchConfigSnapshot=snapshotFile.readAll();
    if (snapshotFile.error() != QFileDevice::NoError) { finishLaunchError("Не удалось прочитать config/Drakengard.ini перед запуском."); return; }
    GameConfig fresh;
    QString error;
    if (!GameConfig::read(configFile, &fresh, &error)) { finishLaunchError(error); return; }
    QFile checkSnapshot(configFile);
    if (!checkSnapshot.open(QIODevice::ReadOnly) || checkSnapshot.readAll() != launchConfigSnapshot) {
        finishLaunchError("config/Drakengard.ini изменён во время проверки; повторите запуск.");
        return;
    }
    const int freshSlot = qMax(1, fresh.activeSlot());
    const int freshVolume = fresh.volume() >= 0 && fresh.volume() <= 100 ? fresh.volume() : 5;
    const int freshLastVolume = fresh.lastVolume() > 0 && fresh.lastVolume() <= 100
        ? fresh.lastVolume() : 5;
    const bool audioChangedState = gameVolume != freshVolume ||
        lastNonZeroVolume != (freshVolume > 0 ? freshVolume : freshLastVolume);
    const bool perfOverlayChanged = config.perfOverlay() != fresh.perfOverlay();
    config=fresh;
    configOriginalBytes = fresh.rawBytes();
    activeSaveSlotValue = freshSlot;
    gameVolume = freshVolume;
    lastNonZeroVolume = freshVolume > 0 ? freshVolume : freshLastVolume;
    validConfig=true;
    errorConfig.clear();
    const bool graphicsChangedState = perfOverlayChanged || !graphicsErrorText.isEmpty();
    graphicsErrorText.clear();
    iso=GameConfig::resolvePath(dir,config.iso());
    bootElf=GameConfig::resolvePath(dir,config.bootElf());
    savedIso=iso; isDirty=false;
    refreshSaves();
    if (SaveManager::isSlotInUse(savesManager().slotPath(activeSaveSlotValue))) {
        finishLaunchError("Слот сохранения используется другим процессом.");
        return;
    }
    if (audioChangedState) emit audioChanged();
    if (graphicsChangedState) emit graphicsChanged();
    emit selectionChanged();
    emit configChanged();
    launchAfter=true;
    launchGeneration=++generation;
    verifying=true;
    showCheckingRows();
    emit verificationChanged();
    if (watcher.isRunning()) pending=true;
    else startVerification();
}
void LauncherController::startGameAfterVerification() {
    if (!launchAfter || !launching || game.isRunning()) return;
    launchAfter=false;
    if (isDirty) {
        if (!writeConfigNow()) {
            finishLaunchError(launchErr.isEmpty()?"Не удалось сохранить проверенный профиль.":launchErr);
            return;
        }
        QFile savedConfig(configFile);
        if (!savedConfig.open(QIODevice::ReadOnly)) {
            finishLaunchError("config/Drakengard.ini изменён во время проверки; повторите запуск.");
            return;
        }
        launchConfigSnapshot=savedConfig.readAll();
        configOriginalBytes = launchConfigSnapshot;
        if (savedConfig.error() != QFileDevice::NoError) {
            finishLaunchError("config/Drakengard.ini изменён во время проверки; повторите запуск.");
            return;
        }
    }
    const auto saves = savesManager();
    if (SaveManager::isSlotInUse(saves.slotPath(activeSaveSlotValue))) {
        finishLaunchError("Слот сохранения используется другим процессом.");
        return;
    }
#ifdef Q_OS_WIN
    constexpr auto platform=Platform::Windows;
#else
    constexpr auto platform=Platform::Linux;
#endif
    auto launchPlan = buildLaunchPlan(platform,dir,[](const QString& k){ return qEnvironmentVariable(k.toUtf8().constData()); });
    if (!launchPlan.error.isEmpty()) { finishLaunchError(launchPlan.error); return; }
    launchPlan.environment.insert("DRAKENGARD_NATIVE_SAVE_DIR", QDir(dir).filePath("saves"));
    launchPlan.environment.insert("DRAKENGARD_SAVE_SLOT", QString::number(activeSaveSlotValue));
    launchPlan.unsetEnvironment.append("DRAKENGARD_MEMORY_CARD");
    launchPlan.unsetEnvironment.append("DRAKENGARD_READ_ONLY_MEMORY_CARD");
    QFile currentConfig(configFile);
    if (!currentConfig.open(QIODevice::ReadOnly) || currentConfig.readAll() != launchConfigSnapshot) {
        finishLaunchError("config/Drakengard.ini изменён во время проверки; повторите запуск.");
        return;
    }
    appendLog(QDir(dir).filePath("logs/game.log"), QString("\n=== Game session %1 ===\n").arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs)).toUtf8());
    logEvent("Launch start: " + launchPlan.program);
    if (!game.start(launchPlan,verified) && !game.isRunning())
        finishLaunchError("Не удалось запустить игровой процесс.");
}
void LauncherController::finishLaunchError(const QString& message) {
    logEvent("Launch failed: " + message);
    launchAfter=false;
    launching=false;
    syncGamepadTarget();
    launchErr=message;
    status=message;
    emit statusChanged();
    emit gameRunningChanged();
    emit savesChanged();
    emit gameFailed(message);
}
void LauncherController::cancelLaunchIntent() {
    if (!launchAfter) return;
    launchAfter=false;
    launching=false;
    syncGamepadTarget();
    status="Запуск отменён: изменён выбранный путь.";
    emit statusChanged();
    emit gameRunningChanged();
    emit savesChanged();
}
void LauncherController::openBrowser(const QString& mode, const QString& start) {
    if (gameActive()) { launchErr="Выбор файлов недоступен во время игры."; emit statusChanged(); return; }
    if (mode!="iso"&&mode!="importPs2"&&mode!="exportPs2Folder") return;
    if (pickerOpen) return;
    pickerMode = mode;
    pickerOpen = true;
    QString selected = start;
    if (selected.isEmpty()) selected = mode=="iso" ? iso : QString();
    QFileInfo fi(selected);
    QString folder = fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
    if (folder.isEmpty() || !QFileInfo(folder).isDir()) folder = QDir::homePath();
    if (folder.isEmpty() || !QFileInfo(folder).isDir()) folder = QDir::rootPath();
    const bool folderMode = mode == "exportPs2Folder";
    const QString title = mode=="iso" ? "Выбор ISO" : mode=="importPs2" ? "Импорт сохранения из .ps2" : "Экспорт .ps2 в папку";
    const QString filter = mode=="iso" ? "*.iso *.ISO" : "*.ps2 *.PS2";
    emit pickerRequested(mode, QUrl::fromLocalFile(folder), title,
                         folderMode ? QStringList() : QStringList{filter}, folderMode);
    emit browserChanged();
}
void LauncherController::applyPickedPath(const QString& mode, const QUrl& url) {
    if (!pickerOpen || mode != pickerMode) return;
    if (url.isLocalFile()) {
        const QString path = url.toLocalFile();
        if (mode=="iso") setIsoPath(path);
        else if (mode=="importPs2") importPs2Save(path);
        else if (mode=="exportPs2Folder") exportActiveSlotToPs2(path);
    }
    pickerOpen=false;
    emit browserChanged();
}
void LauncherController::browserCancel() { pickerOpen=false; emit browserChanged(); }
QStringList LauncherController::controlProfiles() const {
    QStringList names;
    for (const auto& [name, profile] : controls.profiles) { Q_UNUSED(profile); names.push_back(QString::fromStdString(name)); }
    return names;
}
QString LauncherController::activeControlProfile() const { return QString::fromStdString(controls.active); }
QString LauncherController::controlDevice() const { return QString::fromStdString(controls.activeProfile().device); }
QString LauncherController::controlDeviceLabel() const {
    return deviceLabel(controls.activeProfile().device);
}
QString LauncherController::controlDeviceType() const {
    return drakengard::isKeyboardDevice(controls.activeProfile().device) ? QStringLiteral("keyboard") : QStringLiteral("gamepad");
}
QString LauncherController::controlCaptureKind() const {
    return drakengard::isKeyboardDevice(controls.activeProfile().device) ? QStringLiteral("key") : QStringLiteral("pad");
}
QVariantList LauncherController::controlProfileOptions() const {
    QVariantList rows;
    for (const auto& [name, profile] : controls.profiles) {
        rows.push_back(QVariantMap{
            {"id", QString::fromStdString(name)},
            {"device", QString::fromStdString(profile.device)},
            {"type", drakengard::isKeyboardDevice(profile.device) ? QStringLiteral("keyboard") : QStringLiteral("gamepad")},
            {"deviceLabel", deviceLabel(profile.device)}
        });
    }
    return rows;
}
QVariantList LauncherController::inputDeviceOptions() const {
    std::set<int> gamepads;
    const auto collect = [&](const std::string& device) {
        const int index = drakengard::gamepadIndex(device);
        if (index >= 0) gamepads.insert(index);
    };
    for (const auto& [name, profile] : controls.profiles) { Q_UNUSED(name); collect(profile.device); }
    const auto defaults = drakengard::ControlSettings::defaults();
    for (const auto& [name, profile] : defaults.profiles) { Q_UNUSED(name); collect(profile.device); }
    collect(controls.activeProfile().device);
    QVariantList rows;
    rows.push_back(QVariantMap{{"id", "keyboard"}, {"label", "Клавиатура"}});
    for (const int index : gamepads)
        rows.push_back(QVariantMap{{"id", "gamepad" + QString::number(index)},
                                   {"label", QStringLiteral("Геймпад %1").arg(index + 1)}});
    return rows;
}
QVariantList LauncherController::defaultControlProfileOptions() const {
    const auto defaults = drakengard::ControlSettings::defaults();
    QStringList order;
    if (defaults.profiles.contains("default_keyboard")) order.push_back("default_keyboard");
    for (const auto& [name, profile] : defaults.profiles) {
        Q_UNUSED(profile);
        const QString id = QString::fromStdString(name);
        if (id != "default_keyboard") order.push_back(id);
    }
    QVariantList rows;
    for (const QString& id : order) {
        const auto it = defaults.profiles.find(id.toStdString());
        if (it == defaults.profiles.end()) continue;
        QString label = id;
        label.replace('_', ' ');
        rows.push_back(QVariantMap{{"id", id}, {"label", label}, {"device", QString::fromStdString(it->second.device)}});
    }
    return rows;
}
bool LauncherController::controlProfileDeletable() const {
    const auto defaults = drakengard::ControlSettings::defaults();
    return controls.profiles.contains(controls.active) && !defaults.profiles.contains(controls.active);
}
QStringList LauncherController::controlConflicts() const {
    QStringList all;
    for (const auto& [name, profile] : controls.profiles) {
        auto copy = controls;
        copy.active = name;
        for (const auto& conflict : copy.findConflicts())
            all.push_back(QString::fromStdString(name) + ": " + QString::fromStdString(conflict));
    }
    return all;
}
QVariantList LauncherController::controlBindings() const {
    QVariantList rows;
    const auto& profile = controls.activeProfile();
    const QStringList labels{
        "Выбор", "L3", "R3", "Старт", "Вверх", "Вправо", "Вниз", "Влево",
        "L2", "R2", "L1", "R1", "Треугольник", "Круг", "Крест", "Квадрат",
        "Левый стик X−", "Левый стик X+", "Левый стик Y−", "Левый стик Y+",
        "Правый стик X−", "Правый стик X+", "Правый стик Y−", "Правый стик Y+"
    };
    for (int i = 0; i < 24; ++i) {
        const drakengard::Binding& binding = i < 16 ? profile.buttons[static_cast<std::size_t>(i)]
            : profile.directions[static_cast<std::size_t>((i - 16) / 2)][static_cast<std::size_t>((i - 16) % 2)];
        const QString token = qsv(drakengard::bindingName(binding));
        rows.push_back(QVariantMap{
            {"id", i < 16 ? "button:" + QString::number(i) : "axis:" + QString::number((i - 16) / 2) + ":" + QString::number((i - 16) % 2)},
            {"label", labels[i]}, {"token", token},
            {"tokenLabel", bindingTokenLabel(profile.device, binding)}
        });
    }
    return rows;
}
QVariantList LauncherController::perfOverlayOptions() const {
    const struct Option { const char* value; const char* label; const char* description; } options[] = {
        {"off", "Выкл", "Без оверлея"},
        {"simple", "Простой — FPS и время кадра", "Компактный FPS и время кадра"},
        {"detailed", "Подробный — тайминги UI/графика/график", "Подробные тайминги UI/графика и график"},
        {"profiler", "Профайлер — CPU/GPU/native/latch",
         "Расширенная разбивка фаз; включает дорогие счётчики и добавляет накладные расходы"},
    };
    const QString current = perfOverlay();
    QVariantList rows;
    for (const auto& option : options) {
        const QString value = QString::fromUtf8(option.value);
        rows.push_back(QVariantMap{
            {"value", value}, {"label", QString::fromUtf8(option.label)},
            {"description", QString::fromUtf8(option.description)}, {"current", current == value}
        });
    }
    return rows;
}
QVariantList LauncherController::controlAxes() const {
    QVariantList rows;
    static const QStringList labels{"Левый стик X", "Левый стик Y", "Правый стик X", "Правый стик Y"};
    const auto& profile = controls.activeProfile();
    for (int i = 0; i < 4; ++i) {
        const auto& axis = profile.axes[static_cast<std::size_t>(i)];
        rows.push_back(QVariantMap{{"index", i}, {"label", labels[i]}, {"deadzone", axis.deadzone},
                                   {"sensitivity", axis.sensitivity}, {"invert", axis.invert}});
    }
    return rows;
}
QString LauncherController::actionBindingsFilePath(const QString& profile) const {
    return qPath(drakengard::actionBindingsPath(
        fsPath(QDir(dir).filePath("config")), profile.toStdString()));
}

void LauncherController::syncGamepadTarget() {
    const int index = drakengard::gamepadIndex(controls.activeProfile().device);
    if (index < 0) {
        pad.setEnabled(false);
        return;
    }
    pad.setTargetIndex(index);
    pad.setEnabled(!gameActive());
}

void LauncherController::refreshAfterGame() {
    GameConfig refreshed;
    QString error;
    validConfig = GameConfig::read(configFile, &refreshed, &error);
    if (validConfig) {
        config = std::move(refreshed);
        configOriginalBytes = config.rawBytes();
        controls = config.controls();
        const auto defaults = drakengard::ControlSettings::defaults();
        for (const auto& [name, profile] : defaults.profiles)
            if (!controls.profiles.contains(name)) controls.profiles.emplace(name, profile);
        if (!controls.profiles.contains(controls.active))
            controls.active = controls.profiles.contains("default_keyboard")
                ? "default_keyboard" : defaults.active;
        controls.normalizeActiveProfiles();
        savedControls = controls;
        controlsIOError = false;
        controlError.clear();
        gameVolume = config.volume() >= 0 && config.volume() <= 100 ? config.volume() : 5;
        lastNonZeroVolume = config.lastVolume() > 0 && config.lastVolume() <= 100 ? config.lastVolume() : 5;
        activeSaveSlotValue = qMax(1, config.activeSlot());
        iso = GameConfig::resolvePath(dir, config.iso());
        bootElf = GameConfig::resolvePath(dir, config.bootElf());
        savedIso = iso;
        isDirty = false;
        errorConfig.clear();
    } else {
        errorConfig = error;
        controlsIOError = true;
        controlError = error;
    }
    controlsDirtyState = false;
    pendingBindingsRemovals.clear();
    captureActive = false;
    captureType.clear();
    captureId.clear();
    captureActionId.clear();
    captureActionContext.clear();
    deferredPadToken.clear();
    suppressPadNavigation = false;
    actionBindingsDirtyState = false;
    actionBindingsIOError = false;
    mouseErrorText.clear();
    debugSettingsErrorText.clear();
    loadActionBindingsForProfile(QString::fromStdString(controls.active));
    syncGamepadTarget();
    emit configChanged();
    emit controlsChanged();
    emit actionBindingsChanged();
    emit mouseChanged();
    emit debugSettingsChanged();
}

void LauncherController::loadActionBindingsForProfile(const QString& profile) {
    actionBindingsProfile = profile;
    actionBindingsErrorText.clear();
    actionBindingsMessageText.clear();
    actionBindingsIOError = false;
    actionBindingsBaselineExists = false;
    actionBindingsBaselineBytes.clear();
    if (!captureActionId.isEmpty()) {
        captureActive = false;
        captureType.clear();
        captureId.clear();
        captureActionId.clear();
        captureActionContext.clear();
        emit controlsChanged();
    }
    const QString profileStd = profile;
    const auto profileIt = controls.profiles.find(profileStd.toStdString());
    const std::string device = profileIt != controls.profiles.end()
        ? profileIt->second.device : controls.activeProfile().device;
    const QString path = actionBindingsFilePath(profile);
    const QString shown = QDir(dir).relativeFilePath(path);
    const auto defaultsForProfile = [&] {
        actionBindingsData = profileIt != controls.profiles.end()
            ? drakengard::ActionBindings::fromProfile(profileStd.toStdString(), profileIt->second)
            : drakengard::ActionBindings::defaults(profileStd.toStdString(), device);
        actionBindingsData.profile = profileStd.toStdString();
        actionBindingsData.device = device;
        actionBindingsBaselineText = QString::fromStdString(actionBindingsData.serialize());
        actionBindingsDirtyState = false;
    };
    const auto finishLoad = [&] {
        if (!actionContextOrder().contains(actionContextId))
            actionContextId = actionContextOrder().value(0);
        emit actionBindingsChanged();
    };
    const QFileInfo configInfo(QDir(dir).filePath("config"));
    if (configInfo.isSymLink() || (configInfo.exists() && !configInfo.isDir())) {
        defaultsForProfile();
        actionBindingsIOError = true;
        actionBindingsErrorText = QStringLiteral("Каталог config недоступен для файлов привязок.");
        finishLoad();
        return;
    }
    const QFileInfo info(path);
    if (info.isSymLink()) {
        defaultsForProfile();
        actionBindingsIOError = true;
        actionBindingsErrorText = QStringLiteral("Файл привязок действий «%1» является символической ссылкой.").arg(shown);
        finishLoad();
        return;
    }
    if (!info.exists()) {
        defaultsForProfile();
        finishLoad();
        return;
    }
    if (!info.isFile()) {
        defaultsForProfile();
        actionBindingsIOError = true;
        actionBindingsErrorText = QStringLiteral("Файл привязок действий «%1» не является обычным файлом.").arg(shown);
        finishLoad();
        return;
    }
    actionBindingsBaselineExists = true;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        defaultsForProfile();
        actionBindingsIOError = true;
        actionBindingsErrorText = QStringLiteral("Не удалось прочитать файл привязок действий «%1»: %2")
            .arg(shown, file.errorString());
        finishLoad();
        return;
    }
    const QByteArray raw = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        defaultsForProfile();
        actionBindingsIOError = true;
        actionBindingsErrorText = QStringLiteral("Не удалось прочитать файл привязок действий «%1»: %2")
            .arg(shown, file.errorString());
        finishLoad();
        return;
    }
    actionBindingsBaselineBytes = raw;
    std::string error;
    auto parsed = drakengard::ActionBindings::parse(
        std::string_view(raw.constData(), static_cast<std::size_t>(raw.size())),
        profileStd.toStdString(), device, &error);
    const auto validation = parsed.validate();
    if (!error.empty() || !validation.empty()) {
        defaultsForProfile();
        actionBindingsIOError = true;
        const QString detail = !error.empty() ? QString::fromStdString(error)
            : QString::fromStdString(validation.front());
        actionBindingsErrorText = QStringLiteral("Не удалось прочитать привязки действий «%1»: %2").arg(shown, detail);
        finishLoad();
        return;
    }
    parsed.profile = profileStd.toStdString();
    parsed.device = device;
    actionBindingsData = std::move(parsed);
    actionBindingsBaselineText = QString::fromStdString(actionBindingsData.serialize());
    actionBindingsDirtyState = false;
    finishLoad();
}

bool LauncherController::actionBindingsAllowProfileChange() {
    if (!actionBindingsDirtyState) return true;
    const QString message = QStringLiteral(
        "Сохраните изменения в разделе «Действия» перед сменой или удалением профиля.");
    actionBindingsErrorText = message;
    controlError = message;
    emit actionBindingsChanged();
    emit controlsChanged();
    return false;
}

QVariantList LauncherController::actionContexts() const {
    QVariantList rows;
    for (const auto& descriptor : drakengard::actionCatalog()) {
        const QString id = qsv(descriptor.context);
        int found = -1;
        for (int i = 0; i < rows.size(); ++i) {
            if (rows.at(i).toMap().value("id").toString() == id) { found = i; break; }
        }
        if (found < 0) {
            rows.push_back(QVariantMap{{"id", id}, {"label", qsv(descriptor.contextLabel)}, {"count", 1}});
        } else {
            auto row = rows.at(found).toMap();
            row["count"] = row.value("count").toInt() + 1;
            rows[found] = row;
        }
    }
    return rows;
}

QString LauncherController::activeActionContextLabel() const {
    for (const auto& descriptor : drakengard::actionCatalog()) {
        if (qsv(descriptor.context) == actionContextId) return qsv(descriptor.contextLabel);
    }
    return actionContextId;
}

QVariantList LauncherController::actionBindings() const {
    QVariantList rows;
    const auto& device = controls.activeProfile().device;
    for (const auto& descriptor : drakengard::actionCatalog()) {
        if (qsv(descriptor.context) != actionContextId) continue;
        const auto binding = actionBindingsData.binding(descriptor.context, descriptor.id);
        const QString token = qsv(drakengard::bindingName(binding));
        const QString outputToken = qsv(drakengard::padTokenName(descriptor.output));
        rows.push_back(QVariantMap{
            {"id", qsv(descriptor.id)},
            {"context", qsv(descriptor.context)},
            {"contextLabel", qsv(descriptor.contextLabel)},
            {"label", qsv(descriptor.label)},
            {"outputToken", outputToken},
            {"outputLabel", padLabel(outputToken)},
            {"token", token},
            {"tokenLabel", bindingTokenLabel(device, binding)}
        });
    }
    return rows;
}

QVariantList LauncherController::actionBindingSections() const {
    QVariantList sections;
    int index = 0;
    const auto& device = controls.activeProfile().device;
    for (const auto& descriptor : drakengard::actionCatalog()) {
        const QString context = qsv(descriptor.context);
        int sectionIndex = -1;
        for (int i = 0; i < sections.size(); ++i) {
            if (sections.at(i).toMap().value("id").toString() == context) { sectionIndex = i; break; }
        }
        const auto binding = actionBindingsData.binding(descriptor.context, descriptor.id);
        const QString token = qsv(drakengard::bindingName(binding));
        const QString outputToken = qsv(drakengard::padTokenName(descriptor.output));
        const QVariantMap action{
            {"index", index++},
            {"id", qsv(descriptor.id)},
            {"context", context},
            {"contextLabel", qsv(descriptor.contextLabel)},
            {"label", qsv(descriptor.label)},
            {"outputToken", outputToken},
            {"outputLabel", padLabel(outputToken)},
            {"token", token},
            {"tokenLabel", bindingTokenLabel(device, binding)}
        };
        if (sectionIndex < 0) {
            sectionIndex = sections.size();
            sections.push_back(QVariantMap{
                {"id", context},
                {"label", qsv(descriptor.contextLabel)},
                {"actions", QVariantList{}}
            });
        }
        auto section = sections.at(sectionIndex).toMap();
        auto actions = section.value("actions").toList();
        actions.push_back(action);
        section["actions"] = actions;
        sections[sectionIndex] = section;
    }
    return sections;
}

QStringList LauncherController::actionBindingConflicts() const {
    QStringList result;
    for (const auto& conflict : actionBindingsData.findConflicts())
        result.push_back(QString::fromStdString(conflict));
    return result;
}

bool LauncherController::selectActionContext(const QString& contextId) {
    if (captureActive) return false;
    if (!actionContextOrder().contains(contextId)) return false;
    if (actionContextId == contextId) return true;
    actionContextId = contextId;
    emit actionBindingsChanged();
    return true;
}

void LauncherController::cycleActionContext(int delta) {
    if (captureActive || delta == 0) return;
    const QStringList contexts = actionContextOrder();
    if (contexts.isEmpty()) return;
    int index = contexts.indexOf(actionContextId);
    if (index < 0) index = 0;
    index = (index + delta) % contexts.size();
    if (index < 0) index += contexts.size();
    actionContextId = contexts.at(index);
    emit actionBindingsChanged();
}

void LauncherController::resetActionBindings() {
    const bool hadError = actionBindingsIOError || !actionBindingsErrorText.isEmpty();
    const bool clearsControlError = !actionBindingsErrorText.isEmpty() &&
        controlError == actionBindingsErrorText;
    if (clearsControlError) controlError.clear();
    const auto& activeProfile = controls.activeProfile();
    actionBindingsData = drakengard::ActionBindings::defaults(controls.active, activeProfile.device);
    actionBindingsData.profile = controls.active;
    actionBindingsData.device = activeProfile.device;
    actionBindingsIOError = false;
    actionBindingsErrorText.clear();
    actionBindingsMessageText.clear();
    actionBindingsDirtyState = hadError ||
        QString::fromStdString(actionBindingsData.serialize()) != actionBindingsBaselineText;
    emit actionBindingsChanged();
    if (clearsControlError) emit controlsChanged();
}

bool LauncherController::preflightActionBindingsSave(QString* error) {
    const auto fail = [&](const QString& message) {
        if (error) *error = message;
        return false;
    };
    if (gameActive())
        return fail(QStringLiteral("Нельзя сохранять привязки действий во время игры."));
    if (!validConfig)
        return fail(QStringLiteral("Не удалось прочитать config/Drakengard.ini; сохранение привязок действий заблокировано."));
    if (actionBindingsIOError)
        return fail(actionBindingsErrorText.isEmpty()
            ? QStringLiteral("Файл привязок действий недоступен для чтения; сохранение заблокировано.")
            : actionBindingsErrorText);
    const QString profile = QString::fromStdString(controls.active);
    if (actionBindingsProfile != profile) loadActionBindingsForProfile(profile);
    if (actionBindingsIOError)
        return fail(actionBindingsErrorText);
    actionBindingsData.profile = profile.toStdString();
    actionBindingsData.device = controls.activeProfile().device;
    const auto conflicts = actionBindingsData.findConflicts();
    if (!conflicts.empty()) {
        QStringList details;
        for (const auto& conflict : conflicts) details.push_back(QString::fromStdString(conflict));
        return fail(QStringLiteral("Устраните конфликты привязок действий перед сохранением: ")
            + details.join(QStringLiteral("; ")));
    }
    const auto validation = actionBindingsData.validate();
    if (!validation.empty()) {
        QStringList details;
        for (const auto& validationError : validation) details.push_back(QString::fromStdString(validationError));
        return fail(QStringLiteral("Привязки действий не прошли проверку: ")
            + details.join(QStringLiteral("; ")));
    }
    const QFileInfo configInfo(QDir(dir).filePath("config"));
    if (configInfo.isSymLink() || (configInfo.exists() && !configInfo.isDir()))
        return fail(QStringLiteral("Каталог config недоступен для файлов привязок."));
    const QString path = actionBindingsFilePath(profile);
    const QString shown = QDir(dir).relativeFilePath(path);
    const QFileInfo info(path);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
        return fail(QStringLiteral("Файл привязок действий «%1» не является обычным файлом.").arg(shown));
    if (actionBindingsBaselineExists) {
        if (!info.exists() || !info.isFile())
            return fail(QStringLiteral("Файл привязок действий «%1» изменён на диске; перезапустите лаунчер, чтобы загрузить текущий файл.").arg(shown));
        QFile current(path);
        if (!current.open(QIODevice::ReadOnly) || current.error() != QFileDevice::NoError)
            return fail(QStringLiteral("Не удалось проверить файл привязок действий «%1».").arg(shown));
        const QByteArray bytes = current.readAll();
        if (current.error() != QFileDevice::NoError || bytes != actionBindingsBaselineBytes)
            return fail(QStringLiteral("Файл привязок действий «%1» изменён на диске; перезапустите лаунчер, чтобы загрузить текущий файл.").arg(shown));
    } else if (info.exists() || info.isSymLink()) {
        return fail(QStringLiteral("Файл привязок действий «%1» изменён на диске; перезапустите лаунчер, чтобы загрузить текущий файл.").arg(shown));
    }
    return true;
}
bool LauncherController::writeActionBindingsFile(QString* error) {
    const QString profile = QString::fromStdString(controls.active);
    const QString path = actionBindingsFilePath(profile);
    const QString shown = QDir(dir).relativeFilePath(path);
    std::string detail;
    if (!actionBindingsData.saveFile(fsPath(path), &detail)) {
        if (error) *error = QStringLiteral("Не удалось сохранить привязки действий «%1»: %2")
            .arg(shown, QString::fromStdString(detail));
        return false;
    }
    return true;
}
void LauncherController::finalizeActionBindingsSuccess(bool clearsControlError) {
    const std::string serialized = actionBindingsData.serialize();
    actionBindingsBaselineExists = true;
    actionBindingsBaselineBytes = QByteArray(serialized.data(), static_cast<qsizetype>(serialized.size()));
    actionBindingsBaselineText = QString::fromStdString(serialized);
    actionBindingsDirtyState = false;
    actionBindingsIOError = false;
    actionBindingsErrorText.clear();
    if (clearsControlError) controlError.clear();
    const QString shown = QDir(dir).relativeFilePath(
        actionBindingsFilePath(QString::fromStdString(controls.active)));
    actionBindingsMessageText = QStringLiteral("Привязки действий сохранены: %1").arg(shown);
}
bool LauncherController::saveActionBindings() {
    auto fail = [&](const QString& message) {
        actionBindingsErrorText = message;
        actionBindingsMessageText.clear();
        emit actionBindingsChanged();
        return false;
    };
    QString error;
    if (!preflightActionBindingsSave(&error)) return fail(error);
    const bool clearsControlError = !actionBindingsErrorText.isEmpty() &&
        controlError == actionBindingsErrorText;
    if (!writeActionBindingsFile(&error)) return fail(error);
    finalizeActionBindingsSuccess(clearsControlError);
    if (clearsControlError) emit controlsChanged();
    emit actionBindingsChanged();
    return true;
}

void LauncherController::selectControlProfile(const QString& name) {
    const auto it = controls.profiles.find(name.toStdString());
    if (it == controls.profiles.end() || controls.active == name.toStdString()) return;
    if (!actionBindingsAllowProfileChange()) return;
    controls.setActiveProfile(name.toStdString());
    captureActive = false; captureType.clear(); captureId.clear(); controlError.clear();
    captureActionId.clear(); captureActionContext.clear();
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    loadActionBindingsForProfile(QString::fromStdString(controls.active));
    syncGamepadTarget();
    emit controlsChanged();
}
void LauncherController::createControlProfile(const QString& baseProfile) {
    const auto defaults = drakengard::ControlSettings::defaults();
    const std::string base = baseProfile.toStdString();
    if (!defaults.profiles.contains(base)) {
        controlError = "Не удалось создать профиль из выбранного профиля по умолчанию.";
        emit controlsChanged();
        return;
    }
    if (!actionBindingsAllowProfileChange()) return;
    int number = 1;
    QString name;
    for (;;) {
        name = "profile" + QString::number(number++);
        const QFileInfo info(actionBindingsFilePath(name));
        if (!controls.profiles.contains(name.toStdString()) && !info.exists() && !info.isSymLink() &&
                !pendingBindingsRemovals.contains(name))
            break;
    }
    const auto baseIt = controls.profiles.find(base);
    const auto profile = baseIt != controls.profiles.end() ? baseIt->second : defaults.profiles.at(base);
    controls.profiles.emplace(name.toStdString(), profile);
    controls.setActiveProfile(name.toStdString());
    controlsDirtyState = true;
    controlError.clear();
    captureActive = false; captureType.clear(); captureId.clear();
    captureActionId.clear(); captureActionContext.clear();
    deferredPadToken.clear();
    actionBindingsProfile = name;
    actionBindingsIOError = false;
    actionBindingsBaselineExists = false;
    actionBindingsBaselineBytes.clear();
    actionBindingsBaselineText.clear();
    const QString basePath = actionBindingsFilePath(baseProfile);
    const QFileInfo baseInfo(basePath);
    bool loaded = false;
    if (baseInfo.exists() && baseInfo.isFile() && !baseInfo.isSymLink()) {
        std::string error;
        drakengard::ActionBindings loadedBindings;
        if (loadedBindings.loadFile(fsPath(basePath), base, profile.device, &error)) {
            actionBindingsData = std::move(loadedBindings);
            loaded = true;
        }
    }
    if (!loaded)
        actionBindingsData = drakengard::ActionBindings::fromProfile(name.toStdString(), profile);
    actionBindingsData.profile = name.toStdString();
    actionBindingsData.device = profile.device;
    actionBindingsErrorText.clear();
    actionBindingsMessageText.clear();
    actionBindingsDirtyState = true;
    syncGamepadTarget();
    if (actionContextId.isEmpty() || !actionContextOrder().contains(actionContextId))
        actionContextId = actionContextOrder().value(0);
    emit controlsChanged();
    emit actionBindingsChanged();
}
void LauncherController::deleteControlProfile(const QString& name) {
    const auto defaults = drakengard::ControlSettings::defaults();
    if (defaults.profiles.contains(name.toStdString()) || !controls.profiles.contains(name.toStdString())) {
        controlError = "Профиль по умолчанию нельзя удалить.";
        emit controlsChanged();
        return;
    }
    if (!actionBindingsAllowProfileChange()) return;
    if (!drakengard::validControlProfileName(name.toStdString())) {
        controlError = "Некорректное имя профиля для файла привязок.";
        emit controlsChanged();
        return;
    }
    const QFileInfo configInfo(QDir(dir).filePath("config"));
    if (configInfo.isSymLink() || (configInfo.exists() && !configInfo.isDir())) {
        controlError = QStringLiteral("Каталог config недоступен для файлов привязок; профиль не удалён.");
        emit controlsChanged();
        return;
    }
    const QString bindingsPath = actionBindingsFilePath(name);
    const QFileInfo bindingsInfo(bindingsPath);
    if (bindingsInfo.isSymLink() || (bindingsInfo.exists() && !bindingsInfo.isFile())) {
        controlError = QStringLiteral("Файл привязок действий «%1» не является обычным файлом; профиль не удалён.")
            .arg(QDir(dir).relativeFilePath(bindingsPath));
        emit controlsChanged();
        return;
    }
    if (bindingsInfo.exists() && !pendingBindingsRemovals.contains(name))
        pendingBindingsRemovals.push_back(name);
    const bool wasActive = controls.active == name.toStdString();
    controls.profiles.erase(name.toStdString());
    if (controls.activeKeyboard == name.toStdString()) controls.activeKeyboard.clear();
    if (controls.activeGamepad == name.toStdString()) controls.activeGamepad.clear();
    if (wasActive) {
        controls.active = controls.profiles.contains("default_keyboard")
            ? "default_keyboard" : defaults.active;
    }
    controls.normalizeActiveProfiles();
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    controlError.clear(); captureActive = false; captureType.clear(); captureId.clear();
    captureActionId.clear(); captureActionContext.clear();
    if (wasActive) {
        loadActionBindingsForProfile(QString::fromStdString(controls.active));
    }
    syncGamepadTarget();
    emit controlsChanged();
}
void LauncherController::resetControlProfile() {
    auto profile = drakengard::ControlSettings::defaultProfile(controls.activeProfile().device);
    profile.axes = controls.activeProfile().axes;
    controls.profiles[controls.active] = profile;
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    const bool hadActionCapture = captureActive && !captureActionId.isEmpty();
    controlError.clear(); captureActive = false; captureType.clear(); captureId.clear();
    deferredPadToken.clear();
    if (hadActionCapture) {
        captureActionId.clear();
        captureActionContext.clear();
        actionBindingsErrorText.clear();
        emit actionBindingsChanged();
    }
    emit controlsChanged();
}
void LauncherController::resetControlAxes() {
    controls.profiles[controls.active].axes =
        drakengard::ControlSettings::defaultProfile(controls.activeProfile().device).axes;
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    controlError.clear();
    emit controlsChanged();
}
void LauncherController::setControlDevice(const QString& device) {
    const std::string next = device.toStdString();
    if (!drakengard::validInputDevice(next)) {
        controlError = "Некорректное устройство ввода.";
        emit controlsChanged();
        return;
    }
    if (controls.activeProfile().device == next) {
        syncGamepadTarget();
        controlError.clear();
        emit controlsChanged();
        return;
    }
    if (!actionBindingsAllowProfileChange()) return;
    const std::string active = controls.active;
    auto profile = drakengard::ControlSettings::defaultProfile(next);
    profile.axes = controls.activeProfile().axes;
    controls.profiles[active] = profile;
    controls.setActiveProfile(active);
    controls.normalizeActiveProfiles();
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    captureActive = false; captureType.clear(); captureId.clear();
    captureActionId.clear(); captureActionContext.clear();
    deferredPadToken.clear();
    controlError.clear();
    actionBindingsProfile = QString::fromStdString(active);
    actionBindingsData = drakengard::ActionBindings::defaults(active, next);
    actionBindingsData.profile = active;
    actionBindingsData.device = next;
    actionBindingsIOError = false;
    actionBindingsErrorText.clear();
    actionBindingsMessageText.clear();
    actionBindingsDirtyState = true;
    syncGamepadTarget();
    emit controlsChanged();
    emit actionBindingsChanged();
}
void LauncherController::stepControlDevice(int delta) {
    if (delta == 0) return;
    const auto options = inputDeviceOptions();
    if (options.isEmpty()) return;
    const QString current = controlDevice();
    int index = -1;
    for (int i = 0; i < options.size(); ++i) {
        if (options.at(i).toMap().value("id").toString() == current) { index = i; break; }
    }
    if (index < 0) index = 0;
    else {
        index = (index + delta) % options.size();
        if (index < 0) index += options.size();
    }
    setControlDevice(options.at(index).toMap().value("id").toString());
}
void LauncherController::startCapture(const QString& bindingId, const QString& kind) {
    const bool actionBinding = bindingId.startsWith("action:");
    const QString expectedKind = controlCaptureKind();
    if (actionBinding) {
        if ((kind != "key" && kind != "pad") || kind != expectedKind) {
            actionBindingsErrorText = "Тип ввода не соответствует устройству профиля.";
            actionBindingsMessageText.clear();
            emit actionBindingsChanged();
            return;
        }
        const QString actionId = bindingId.mid(7);
        const drakengard::ActionDescriptor* found = nullptr;
        for (const auto& descriptor : drakengard::actionCatalog()) {
            if (qsv(descriptor.id) == actionId) { found = &descriptor; break; }
        }
        if (!found) {
            actionBindingsErrorText = "Не удалось начать переназначение действия.";
            actionBindingsMessageText.clear();
            emit actionBindingsChanged();
            return;
        }
        deferredPadToken.clear();
        captureActive = true; captureId = bindingId; captureType = kind;
        captureActionId = actionId; captureActionContext = qsv(found->context);
        controlError.clear(); actionBindingsErrorText.clear(); actionBindingsMessageText.clear();
        emit controlsChanged();
        emit actionBindingsChanged();
        return;
    }
    if ((kind != "key" && kind != "pad") || kind != expectedKind) {
        controlError = "Тип ввода не соответствует устройству профиля.";
        emit controlsChanged();
        return;
    }
    const auto parts = bindingId.split(':');
    bool valid = (parts.size() == 2 && parts[0] == "button" && parts[1].toInt() >= 0 && parts[1].toInt() < 16) ||
                 (parts.size() == 3 && parts[0] == "axis" && parts[1].toInt() >= 0 && parts[1].toInt() < 4 &&
                  parts[2].toInt() >= 0 && parts[2].toInt() < 2);
    if (!valid) { controlError = "Не удалось начать переназначение."; emit controlsChanged(); return; }
    deferredPadToken.clear();
    captureActive = true; captureId = bindingId; captureType = kind; controlError.clear();
    captureActionId.clear(); captureActionContext.clear();
    emit controlsChanged();
}
void LauncherController::captureKey(int qtKey) {
    if (!captureActive || captureType != "key") return;
    const bool actionScope = !captureActionId.isEmpty();
    const auto fail = [&](const QString& message) {
        if (actionScope) {
            actionBindingsErrorText = message;
            actionBindingsMessageText.clear();
            emit actionBindingsChanged();
        } else {
            controlError = message;
        }
        emit controlsChanged();
    };
    if (qtKey == Qt::Key_Shift || qtKey == Qt::Key_Control || qtKey == Qt::Key_Alt || qtKey == Qt::Key_Meta) {
        fail("Клавиши-модификаторы пока не поддерживаются.");
        return;
    }
    using K = drakengard::ControlKey;
    K key = K::None;
    if (qtKey >= Qt::Key_A && qtKey <= Qt::Key_Z) key = static_cast<K>(static_cast<int>(K::A) + qtKey - Qt::Key_A);
    else if (qtKey >= Qt::Key_0 && qtKey <= Qt::Key_9) key = static_cast<K>(static_cast<int>(K::Num0) + qtKey - Qt::Key_0);
    else switch (qtKey) {
    case Qt::Key_Up: key=K::Up; break; case Qt::Key_Down: key=K::Down; break;
    case Qt::Key_Left: key=K::Left; break; case Qt::Key_Right: key=K::Right; break;
    case Qt::Key_Return: case Qt::Key_Enter: key=K::Enter; break; case Qt::Key_Backspace: key=K::Backspace; break;
    case Qt::Key_Tab: key=K::Tab; break; case Qt::Key_Space: key=K::Space; break; case Qt::Key_Escape: key=K::Escape; break;
    case Qt::Key_F1: key=K::F1; break; case Qt::Key_F2: key=K::F2; break; case Qt::Key_F3: key=K::F3; break;
    case Qt::Key_F4: key=K::F4; break; case Qt::Key_F5: key=K::F5; break; case Qt::Key_F6: key=K::F6; break;
    case Qt::Key_F7: key=K::F7; break; case Qt::Key_F8: key=K::F8; break; case Qt::Key_F9: key=K::F9; break;
    case Qt::Key_F10: key=K::F10; break; case Qt::Key_F11: key=K::F11; break; case Qt::Key_F12: key=K::F12; break;
    case Qt::Key_Insert: key=K::Insert; break; case Qt::Key_Delete: key=K::Delete; break;
    case Qt::Key_Home: key=K::Home; break; case Qt::Key_End: key=K::End; break;
    case Qt::Key_PageUp: key=K::PageUp; break; case Qt::Key_PageDown: key=K::PageDown; break;
    case Qt::Key_Minus: key=K::Minus; break; case Qt::Key_Equal: key=K::Equal; break;
    case Qt::Key_BracketLeft: key=K::LeftBracket; break; case Qt::Key_BracketRight: key=K::RightBracket; break;
    case Qt::Key_Backslash: key=K::Backslash; break; case Qt::Key_Semicolon: key=K::Semicolon; break;
    case Qt::Key_Apostrophe: key=K::Apostrophe; break; case Qt::Key_Comma: key=K::Comma; break;
    case Qt::Key_Period: key=K::Period; break; case Qt::Key_Slash: key=K::Slash; break; case Qt::Key_QuoteLeft: key=K::Grave; break;
    default: break;
    }
    if (key == K::None) { fail("Эта клавиша не поддерживается."); return; }
    if (drakengard::isReservedControlKey(key)) {
        fail("Клавиши F8, F9, F10 и F11 зарезервированы системными функциями.");
        return;
    }
    if (actionScope) {
        auto binding = drakengard::Binding{key};
        if (!actionBindingsData.setBinding(
                captureActionContext.toStdString(), captureActionId.toStdString(), binding)) {
            fail("Не удалось изменить привязку действия.");
            return;
        }
        actionBindingsErrorText.clear();
        actionBindingsMessageText.clear();
        actionBindingsDirtyState = QString::fromStdString(actionBindingsData.serialize()) != actionBindingsBaselineText;
        captureActive = false; captureType.clear(); captureId.clear();
        captureActionId.clear(); captureActionContext.clear();
        emit controlsChanged();
        emit actionBindingsChanged();
        return;
    }
    const auto parts = captureId.split(':');
    drakengard::Binding* binding = parts[0] == "button"
        ? &controls.profiles[controls.active].buttons[static_cast<std::size_t>(parts[1].toInt())]
        : &controls.profiles[controls.active].directions[static_cast<std::size_t>(parts[1].toInt())][static_cast<std::size_t>(parts[2].toInt())];
    *binding = drakengard::Binding{key};
    captureActive = false; captureType.clear(); captureId.clear(); controlError.clear();
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    emit controlsChanged();
}
void LauncherController::capturePadToken(const QString& token) {
    if (!captureActive || captureType != "pad") return;
    const bool actionScope = !captureActionId.isEmpty();
    const auto fail = [&](const QString& message) {
        if (actionScope) {
            actionBindingsErrorText = message;
            actionBindingsMessageText.clear();
            emit actionBindingsChanged();
        } else {
            controlError = message;
        }
        emit controlsChanged();
    };
    const auto parsed = drakengard::parsePadToken(token.toStdString());
    if (parsed == drakengard::PadToken::None || parsed == drakengard::PadToken::Count) {
        fail("Кнопка геймпада не распознана.");
        return;
    }
    if (actionScope) {
        auto binding = drakengard::Binding{parsed};
        if (!actionBindingsData.setBinding(
                captureActionContext.toStdString(), captureActionId.toStdString(), binding)) {
            fail("Не удалось изменить привязку действия.");
            return;
        }
        deferredPadToken.clear();
        actionBindingsErrorText.clear();
        actionBindingsMessageText.clear();
        actionBindingsDirtyState = QString::fromStdString(actionBindingsData.serialize()) != actionBindingsBaselineText;
        captureActive = false; captureType.clear(); captureId.clear();
        captureActionId.clear(); captureActionContext.clear();
        emit controlsChanged();
        emit actionBindingsChanged();
        return;
    }
    const auto parts = captureId.split(':');
    drakengard::Binding* binding = parts[0] == "button"
        ? &controls.profiles[controls.active].buttons[static_cast<std::size_t>(parts[1].toInt())]
        : &controls.profiles[controls.active].directions[static_cast<std::size_t>(parts[1].toInt())][static_cast<std::size_t>(parts[2].toInt())];
    *binding = drakengard::Binding{parsed};
    deferredPadToken.clear();
    captureActive = false; captureType.clear(); captureId.clear(); controlError.clear();
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    emit controlsChanged();
}
void LauncherController::cancelCapture() {
    if (!captureActive) return;
    const bool actionScope = !captureActionId.isEmpty();
    deferredPadToken.clear();
    captureActive = false; captureType.clear(); captureId.clear();
    captureActionId.clear(); captureActionContext.clear();
    controlError.clear();
    if (actionScope) actionBindingsErrorText.clear();
    emit controlsChanged();
    if (actionScope) emit actionBindingsChanged();
}
void LauncherController::handlePadRawButton(const QString& token, const QStringList& pressed) {
    if (!captureActive || captureType != "pad") return;
    if (token == "START" || token == "SELECT") {
        if (deferredPadToken.isEmpty()) deferredPadToken = token;
        return;
    }
    deferredPadToken.clear();
    capturePadToken(token);
    suppressPadNavigation = !pressed.isEmpty();
}
void LauncherController::handlePadRawState(const QStringList& pressed) {
    bool logChanged = false;
    const auto appendLog = [&](const QString& token, const QString& value) {
        const qint64 ms = gamepadLogClock.isValid() ? gamepadLogClock.elapsed() : 0;
        const QString time = QStringLiteral("%1:%2.%3")
            .arg(ms / 60000, 2, 10, QChar('0'))
            .arg((ms / 1000) % 60, 2, 10, QChar('0'))
            .arg(ms % 1000, 3, 10, QChar('0'));
        gamepadEventLogRows.push_back(QVariantMap{
            {"time", time},
            {"device", pad.sourceLabel()},
            {"event", gamepadEventLabel(token)},
            {"value", value}
        });
        logChanged = true;
    };
    for (const QString& token : pressed) {
        if (gamepadEventLabel(token).isEmpty()) continue;
        if (!gamepadLogPreviousTokens.contains(token)) appendLog(token, QStringLiteral("Pressed"));
    }
    for (const QString& token : gamepadLogPreviousTokens) {
        if (gamepadEventLabel(token).isEmpty()) continue;
        if (!pressed.contains(token)) appendLog(token, QStringLiteral("Released"));
    }
    while (gamepadEventLogRows.size() > 200) gamepadEventLogRows.removeFirst();
    gamepadLogPreviousTokens = pressed;
    if (logChanged) emit gamepadLogChanged();
    if (captureActive && captureType == "pad" && !deferredPadToken.isEmpty()) {
        if (pressed.contains("START") && pressed.contains("SELECT")) {
            deferredPadToken.clear();
            cancelCapture();
            suppressPadNavigation = true;
        } else if (!pressed.contains(deferredPadToken)) {
            const auto token = deferredPadToken;
            deferredPadToken.clear();
            capturePadToken(token);
            suppressPadNavigation = !pressed.isEmpty();
        }
    }
    if (suppressPadNavigation && pressed.isEmpty()) suppressPadNavigation = false;
}
void LauncherController::adjustAxisDeadzone(int axis, bool up) {
    if (axis < 0 || axis >= 4) return;
    auto& value = controls.profiles[controls.active].axes[static_cast<std::size_t>(axis)].deadzone;
    value = std::clamp(std::round((value + (up ? 0.05 : -0.05)) * 100.0) / 100.0, 0.0, 1.0);
    controlsDirtyState = controls.serialize() != savedControls.serialize(); emit controlsChanged();
}
void LauncherController::adjustAxisSensitivity(int axis, bool up) {
    if (axis < 0 || axis >= 4) return;
    auto& value = controls.profiles[controls.active].axes[static_cast<std::size_t>(axis)].sensitivity;
    value = std::clamp(std::round((value + (up ? 0.1 : -0.1)) * 10.0) / 10.0, 0.1, 4.0);
    controlsDirtyState = controls.serialize() != savedControls.serialize(); emit controlsChanged();
}
void LauncherController::setAxisInvert(int axis, bool invert) {
    if (axis < 0 || axis >= 4) return;
    controls.profiles[controls.active].axes[static_cast<std::size_t>(axis)].invert = invert;
    controlsDirtyState = controls.serialize() != savedControls.serialize(); emit controlsChanged();
}
bool LauncherController::preflightControlsSave(QString* error) {
    const auto fail = [&](const QString& message) {
        if (error) *error = message;
        return false;
    };
    if (gameActive()) return fail(QStringLiteral("Нельзя сохранять управление во время игры."));
    if (controlsIOError || !validConfig)
        return fail(QStringLiteral("Не удалось прочитать config/Drakengard.ini; сохранение заблокировано."));
    if (!controlConflicts().isEmpty())
        return fail(QStringLiteral("Устраните конфликты назначений перед сохранением."));
    if (!controls.validate().empty())
        return fail(QStringLiteral("Настройки управления не прошли проверку."));
    const QFileInfo info(configFile);
    if (info.isSymLink() || (info.exists() && !info.isFile()))
        return fail(QStringLiteral("config/Drakengard.ini не является обычным файлом."));
    QFile file(configFile);
    if (!info.exists() || !file.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("Не удалось прочитать config/Drakengard.ini."));
    const QByteArray disk = file.readAll();
    if (file.error() != QFileDevice::NoError)
        return fail(QStringLiteral("Не удалось прочитать config/Drakengard.ini: %1").arg(file.errorString()));
    if (disk != configOriginalBytes)
        return fail(QStringLiteral("config/Drakengard.ini изменён на диске; перезапустите лаунчер, чтобы загрузить текущий файл."));
    return true;
}
bool LauncherController::writeControlsFile(QString* error) {
    QString detail;
    if (!updateConfigFile(dir, &configOriginalBytes, [this](auto& value) {
            value.controls = controls;
            return true;
        }, &detail)) {
        if (error) *error = QStringLiteral("config/Drakengard.ini изменён на диске или не удалось сохранить управление: %1").arg(detail);
        return false;
    }
    return true;
}
bool LauncherController::flushPendingBindingsRemovals() {
    if (pendingBindingsRemovals.isEmpty()) return true;
    const bool hadPending = !pendingBindingsRemovals.isEmpty();
    QStringList remaining;
    QString failure;
    for (const QString& profile : pendingBindingsRemovals) {
        if (controls.profiles.contains(profile.toStdString())) continue;
        const QString path = actionBindingsFilePath(profile);
        const QFileInfo info(path);
        if (!info.exists() && !info.isSymLink()) continue;
        if (info.isSymLink() || !info.isFile()) {
            remaining.push_back(profile);
            if (failure.isEmpty())
                failure = QStringLiteral("Не удалось удалить файл привязок действий «%1»: путь не является обычным файлом.")
                    .arg(QDir(dir).relativeFilePath(path));
            continue;
        }
        if (!QFile::remove(path)) {
            remaining.push_back(profile);
            if (failure.isEmpty())
                failure = QStringLiteral("Не удалось удалить файл привязок действий «%1». Проверьте права доступа и повторите сохранение.")
                    .arg(QDir(dir).relativeFilePath(path));
        }
    }
    pendingBindingsRemovals = remaining;
    if (!failure.isEmpty()) {
        controlError = failure;
        return false;
    }
    if (hadPending && controlError.startsWith(QStringLiteral("Не удалось удалить файл привязок действий")))
        controlError.clear();
    return true;
}
bool LauncherController::saveControls() {
    QString error;
    if (!preflightControlsSave(&error)) {
        controlError = error;
        emit controlsChanged();
        return false;
    }
    if (!writeControlsFile(&error)) {
        controlError = error;
        emit controlsChanged();
        return false;
    }
    GameConfig::read(configFile, &config, nullptr);
    configOriginalBytes = config.rawBytes();
    controlsIOError = false;
    savedControls = controls; controlsDirtyState = false; controlError.clear(); status = "Управление сохранено.";
    const bool removalsOk = flushPendingBindingsRemovals();
    if (!removalsOk) controlsDirtyState = true;
    emit controlsChanged(); emit statusChanged();
    return removalsOk;
}
bool LauncherController::saveInputSettings() {
    if (gameActive()) {
        controlError = QStringLiteral("Нельзя сохранять управление во время игры.");
        actionBindingsErrorText = QStringLiteral("Нельзя сохранять привязки действий во время игры.");
        actionBindingsMessageText.clear();
        emit controlsChanged();
        emit actionBindingsChanged();
        return false;
    }
    if (!controlsDirtyState && !actionBindingsDirtyState) {
        if (!pendingBindingsRemovals.isEmpty()) {
            const bool removalsOk = flushPendingBindingsRemovals();
            if (!removalsOk) controlsDirtyState = true;
            emit controlsChanged();
            return removalsOk;
        }
        return true;
    }
    QString controlsError;
    if (controlsDirtyState && !preflightControlsSave(&controlsError)) {
        controlError = controlsError;
        emit controlsChanged();
        return false;
    }
    QString bindingsError;
    if (actionBindingsDirtyState && !preflightActionBindingsSave(&bindingsError)) {
        actionBindingsErrorText = bindingsError;
        actionBindingsMessageText.clear();
        emit actionBindingsChanged();
        return false;
    }

    const QByteArray configBytesBefore = configOriginalBytes;
    const GameConfig gameConfigBefore = config;
    const drakengard::ControlSettings savedControlsBefore = savedControls;
    const bool controlsDirtyBefore = controlsDirtyState;
    const bool controlsIOErrorBefore = controlsIOError;
    const QString controlErrorBefore = controlError;
    const bool bindingsDirtyBefore = actionBindingsDirtyState;
    const bool bindingsIOErrorBefore = actionBindingsIOError;
    const bool clearsBindingsControlError = !actionBindingsErrorText.isEmpty() &&
        controlError == actionBindingsErrorText;
    const bool writeControlsNeeded = controlsDirtyState;
    const bool writeBindingsNeeded = actionBindingsDirtyState;

    if (writeControlsNeeded && !writeControlsFile(&controlsError)) {
        controlError = controlsError;
        emit controlsChanged();
        return false;
    }
    if (writeBindingsNeeded && !writeActionBindingsFile(&bindingsError)) {
        actionBindingsErrorText = bindingsError;
        actionBindingsMessageText.clear();
        if (writeControlsNeeded) {
            std::string detail;
            const std::string oldBytes(configBytesBefore.constData(), static_cast<std::size_t>(configBytesBefore.size()));
            const bool restored = drakengard::config::writeAtomic(fsPath(configFile), oldBytes, &detail);
            if (!restored)
                controlError = QStringLiteral("Не удалось восстановить config/Drakengard.ini после ошибки сохранения привязок действий: %1")
                    .arg(QString::fromStdString(detail));
            else
                controlError = controlErrorBefore;
            configOriginalBytes = configBytesBefore;
            config = gameConfigBefore;
            savedControls = savedControlsBefore;
            controlsDirtyState = controlsDirtyBefore;
            controlsIOError = controlsIOErrorBefore;
        }
        actionBindingsDirtyState = bindingsDirtyBefore;
        actionBindingsIOError = bindingsIOErrorBefore;
        emit controlsChanged();
        emit actionBindingsChanged();
        return false;
    }

    if (writeControlsNeeded) {
        GameConfig::read(configFile, &config, nullptr);
        configOriginalBytes = config.rawBytes();
        controlsIOError = false;
        savedControls = controls;
        controlsDirtyState = false;
        controlError.clear();
        status = "Управление сохранено.";
    }
    if (writeBindingsNeeded)
        finalizeActionBindingsSuccess(clearsBindingsControlError && !writeControlsNeeded);
    bool removalsOk = true;
    if (!pendingBindingsRemovals.isEmpty())
        removalsOk = flushPendingBindingsRemovals();
    if (!removalsOk) controlsDirtyState = true;
    emit controlsChanged();
    if (writeBindingsNeeded) emit actionBindingsChanged();
    if (writeControlsNeeded) emit statusChanged();
    return removalsOk;
}
void LauncherController::refreshGamepad() {
    pad.refresh();
}
void LauncherController::clearGamepadEventLog() {
    if (gamepadEventLogRows.isEmpty()) return;
    gamepadEventLogRows.clear();
    emit gamepadLogChanged();
}
void LauncherController::setVolume(int value) {
    if (gameActive()) { audioErrorText = "Громкость нельзя менять во время игры."; emit audioChanged(); return; }
    value = std::clamp(value, 0, 100);
    const int remembered = value > 0 ? value : lastNonZeroVolume;
    QString error;
    if (!updateConfigFile(dir, &configOriginalBytes, [=](auto& cfg) {
            cfg.volume = value;
            cfg.lastVolume = remembered;
            return true;
        }, &error)) {
        audioErrorText = "Не удалось сохранить config/Drakengard.ini: " + error;
        emit audioChanged();
        return;
    }
    gameVolume = value;
    lastNonZeroVolume = remembered;
    GameConfig::read(configFile, &config, nullptr);
    configOriginalBytes = config.rawBytes();
    audioErrorText.clear(); emit audioChanged();
}
void LauncherController::setMuted(bool value) {
    if (gameActive()) { audioErrorText = "Громкость нельзя менять во время игры."; emit audioChanged(); return; }
    if (value == muted()) return;
    if (value && !persistLastVolume(lastNonZeroVolume > 0 ? lastNonZeroVolume : 5)) { emit audioChanged(); return; }
    setVolume(value ? 0 : (lastNonZeroVolume > 0 ? lastNonZeroVolume : 5));
}
bool LauncherController::setMouseSettings(double sensitivity, bool invertX, bool invertY, double centerRate) {
    if (gameActive() || !validConfig) {
        mouseErrorText = gameActive() ? "Настройки мыши нельзя менять во время игры."
                                      : "Настройки мыши недоступны: config/Drakengard.ini не прочитан.";
        emit mouseChanged();
        return false;
    }
    QString error;
    if (!updateConfigFile(dir, &configOriginalBytes, [=](auto& cfg) {
            cfg.mouse.sensitivity = static_cast<float>(sensitivity);
            cfg.mouse.invertX = invertX;
            cfg.mouse.invertY = invertY;
            cfg.mouse.centerRate = static_cast<float>(centerRate);
            return true;
        }, &error)) {
        mouseErrorText = "Не удалось сохранить настройки мыши: " + error;
        emit mouseChanged();
        return false;
    }
    GameConfig::read(configFile, &config, nullptr);
    configOriginalBytes = config.rawBytes();
    mouseErrorText.clear();
    emit mouseChanged();
    return true;
}
bool LauncherController::setPerfOverlay(const QString& level) {
    if (gameActive() || buildActive() || !validConfig) {
        graphicsErrorText = gameActive() ? "Настройки графики нельзя менять во время игры."
            : buildActive() ? "Настройки графики нельзя менять во время сборки."
            : "Настройки графики недоступны: config/Drakengard.ini не прочитан.";
        emit graphicsChanged();
        return false;
    }
    const std::string value = level.toStdString();
    if (!drakengard::config::validPerfOverlay(value)) {
        graphicsErrorText = "Недопустимый уровень оверлея производительности.";
        emit graphicsChanged();
        return false;
    }
    if (config.perfOverlay() == level) {
        graphicsErrorText.clear();
        emit graphicsChanged();
        return true;
    }
    QString error;
    if (!updateConfigFile(dir, &configOriginalBytes, [=](auto& cfg) {
            cfg.perfOverlay = value;
            return true;
        }, &error)) {
        graphicsErrorText = "Не удалось сохранить уровень оверлея производительности: " + error;
        emit graphicsChanged();
        return false;
    }
    QString readError;
    if (!GameConfig::read(configFile, &config, &readError)) {
        graphicsErrorText = "Настройки сохранены, но не удалось перечитать config/Drakengard.ini: " + readError;
        emit graphicsChanged();
        return false;
    }
    configOriginalBytes = config.rawBytes();
    if (config.perfOverlay() != level) {
        graphicsErrorText = "Настройки сохранены, но config/Drakengard.ini содержит другое значение оверлея: " + config.perfOverlay();
        emit graphicsChanged();
        return false;
    }
    graphicsErrorText.clear();
    emit graphicsChanged();
    return true;
}
bool LauncherController::setTestMenuEnabled(bool enabled) {
    if (gameActive() || !validConfig) {
        debugSettingsErrorText = gameActive() ? "Настройку тестового меню нельзя менять во время игры."
            : "Настройка тестового меню недоступна: config/Drakengard.ini не прочитан.";
        emit debugSettingsChanged();
        return false;
    }
    QString error;
    if (!updateConfigFile(dir, &configOriginalBytes, [=](auto& cfg) {
            cfg.debug.testMenu = enabled;
            return true;
        }, &error)) {
        debugSettingsErrorText = "Не удалось сохранить настройку тестового меню: " + error;
        emit debugSettingsChanged();
        return false;
    }
    GameConfig::read(configFile, &config, nullptr);
    configOriginalBytes = config.rawBytes();
    debugSettingsErrorText.clear();
    emit debugSettingsChanged();
    return true;
}
bool LauncherController::persistLastVolume(int value) {
    QString error;
    if (!updateConfigFile(dir, &configOriginalBytes, [=](auto& cfg) {
            cfg.lastVolume = value;
            return true;
        }, &error)) {
        audioErrorText = "Не удалось сохранить config/Drakengard.ini: " + error;
        return false;
    }
    lastNonZeroVolume = value;
    audioErrorText.clear();
    return true;
}
void LauncherController::saveUiGeometry(int w,int h){
    if (w < 320 || w > 16384) w = 1280;
    if (h < 240 || h > 16384) h = 800;
    QString error;
    if (!updateConfigFile(dir, &configOriginalBytes, [=](auto& cfg) {
            cfg.windowWidth = w; cfg.windowHeight = h; return true;
        }, &error)) { launchErr="Не удалось сохранить размер окна: " + error; emit statusChanged(); }
    else { GameConfig::read(configFile, &config, nullptr); configOriginalBytes=config.rawBytes(); }
}
QVariantList LauncherController::loadUiGeometry()const{
    const int width = validConfig && config.windowWidth() >= 320 && config.windowWidth() <= 16384
        ? config.windowWidth() : 1280;
    const int height = validConfig && config.windowHeight() >= 240 && config.windowHeight() <= 16384
        ? config.windowHeight() : 800;
    return {width, height};
}
void LauncherController::triggerGamepadAction(int a){
    if (!gameActive() && !suppressPadNavigation && !(captureActive && captureType == "pad"))
        emit gamepadAction(a);
}
SaveManager LauncherController::savesManager() const {
    return SaveManager(QDir(dir).filePath("saves"));
}
QString LauncherController::activeSaveSlotName() const {
    return SaveManager::slotFileName(activeSaveSlotValue);
}
bool LauncherController::setActiveSaveSlot(int slot) {
    if (gameActive()) {
        savesErrorText = QStringLiteral("Нельзя менять слот во время игры.");
        emit savesChanged();
        return false;
    }
    if (slot < 1) {
        savesErrorText = QStringLiteral("Номер слота должен быть положительным.");
        emit savesChanged();
        return false;
    }
    if (!validConfig) {
        savesErrorText = QStringLiteral("Не удалось прочитать config/Drakengard.ini.");
        emit savesChanged();
        return false;
    }
    QString error;
    if (!updateConfigFile(dir, &configOriginalBytes, [slot](auto& cfg) {
            cfg.activeSlot = slot;
            return true;
        }, &error)) {
        savesErrorText = QStringLiteral("Не удалось сохранить выбранный слот: ") + error;
        emit savesChanged();
        return false;
    }
    GameConfig updated;
    if (!GameConfig::read(configFile, &updated, &error) || updated.activeSlot() != slot) {
        savesErrorText = QStringLiteral("Не удалось проверить выбранный слот: ") + error;
        emit savesChanged();
        return false;
    }
    config = updated;
    configOriginalBytes = config.rawBytes();
    activeSaveSlotValue = slot;
    savesErrorText.clear();
    savesMessageText = QStringLiteral("Активный слот: %1.").arg(activeSaveSlotName());
    refreshSaves();
    return true;
}
void LauncherController::refreshSaves() {
    auto manager = savesManager();
    savesFolder = manager.directory();
    saveSlotRows.clear();
    auto slotInfos = manager.listSlots();
    const auto activeIt = std::find_if(slotInfos.begin(), slotInfos.end(), [this](const auto& item) {
        return item.slot == activeSaveSlotValue;
    });
    if (activeIt == slotInfos.end()) slotInfos.push_back(manager.slot(activeSaveSlotValue));
    std::sort(slotInfos.begin(), slotInfos.end(), [](const auto& left, const auto& right) {
        return left.slot < right.slot;
    });
    for (const auto& item : slotInfos) {
        const QString time = item.valid
            ? QStringLiteral("%1:%2:%3").arg(item.playTimeSeconds / 3600)
                .arg(item.playTimeSeconds % 3600 / 60, 2, 10, QChar('0'))
                .arg(item.playTimeSeconds % 60, 2, 10, QChar('0'))
            : QString();
        const QString state = item.valid ? time : item.exists ? QStringLiteral("повреждён") : QStringLiteral("нет сохранения");
        const QString progress = saveProgressText(item);
        const QString details = saveDetailsText(item);
        saveSlotRows.push_back(QVariantMap{{"slot", item.slot}, {"fileName", item.fileName},
            {"path", item.path}, {"exists", item.exists}, {"valid", item.valid},
            {"active", item.slot == activeSaveSlotValue}, {"playTime", time}, {"stateText", state},
            {"progressText", progress}, {"detailsText", details}});
    }
    const auto active = manager.slot(activeSaveSlotValue);
    activeSaveSlotValidValue = active.valid;
    activeSaveSlotProgressText = saveProgressText(active);
    activeSaveSlotDetailsText = saveDetailsText(active);
    activeSaveSlotInfoText = active.valid
        ? QStringLiteral("%1:%2:%3").arg(active.playTimeSeconds / 3600)
            .arg(active.playTimeSeconds % 3600 / 60, 2, 10, QChar('0'))
            .arg(active.playTimeSeconds % 60, 2, 10, QChar('0'))
        : active.exists ? QStringLiteral("повреждён") : QStringLiteral("нет сохранения");
    const auto data = manager.bestSave();
    savePlayTimeText.clear();
    savePlayTimeSecondsValue = 0;
    if (data.valid) {
        savePlayTimeSecondsValue = data.playTimeSeconds;
        savePlayTimeText = QStringLiteral("%1:%2:%3").arg(data.playTimeSeconds / 3600)
            .arg(data.playTimeSeconds % 3600 / 60, 2, 10, QChar('0'))
            .arg(data.playTimeSeconds % 60, 2, 10, QChar('0'));
        saveDataMessageText.clear();
    } else if (data.found) {
        saveDataMessageText = QStringLiteral("сохранение повреждено");
    } else {
        saveDataMessageText = data.error.isEmpty()
            ? QStringLiteral("сохранений пока нет") : data.error;
    }
    emit savesChanged();
}
bool LauncherController::importPs2Save(QString sourcePath) {
    if (gameActive()) {
        savesErrorText = QStringLiteral("Нельзя импортировать сохранение во время игры.");
        emit savesChanged();
        return false;
    }
    auto manager = savesManager();
    if (manager.slot(activeSaveSlotValue).exists) {
        importChoiceSourcePath = std::move(sourcePath);
        int maxSlot = activeSaveSlotValue;
        for (const auto& item : manager.listSlots())
            maxSlot = qMax(maxSlot, item.slot);
        importChoiceCanCreateNewValue = maxSlot < std::numeric_limits<int>::max();
        importChoiceNewSlotValue = importChoiceCanCreateNewValue ? maxSlot + 1 : 0;
        importChoiceOpenValue = true;
        savesErrorText.clear();
        savesMessageText.clear();
        emit savesChanged();
        return true;
    }
    const auto result = manager.importPs2Image(sourcePath, activeSaveSlotValue, false);
    savesErrorText = result.ok ? QString() : result.error
        + (result.warning.isEmpty() ? QString() : QStringLiteral(" ") + result.warning);
    savesMessageText = result.ok
        ? QStringLiteral("Сохранение импортировано в слот %1.").arg(activeSaveSlotName())
            + (result.warning.isEmpty() ? QString() : " " + result.warning)
        : QString();
    refreshSaves();
    return result.ok;
}
bool LauncherController::acceptImportChoice(bool newSlot) {
    if (!importChoiceOpenValue || gameActive() || (newSlot && !importChoiceCanCreateNewValue)) return false;
    const int targetSlot = newSlot ? importChoiceNewSlotValue : activeSaveSlotValue;
    const auto result = savesManager().importPs2Image(importChoiceSourcePath, targetSlot, !newSlot);
    importChoiceOpenValue = false;
    importChoiceCanCreateNewValue = false;
    importChoiceSourcePath.clear();
    savesErrorText = result.ok ? QString() : result.error
        + (result.warning.isEmpty() ? QString() : QStringLiteral(" ") + result.warning);
    savesMessageText = result.ok
        ? QStringLiteral("Сохранение импортировано в слот %1.").arg(SaveManager::slotFileName(targetSlot))
            + (result.warning.isEmpty() ? QString() : " " + result.warning)
        : QString();
    refreshSaves();
    return result.ok;
}
void LauncherController::cancelImportChoice() {
    if (!importChoiceOpenValue) return;
    importChoiceOpenValue = false;
    importChoiceCanCreateNewValue = false;
    importChoiceSourcePath.clear();
    savesErrorText.clear();
    savesMessageText.clear();
    emit savesChanged();
}
bool LauncherController::exportActiveSlotToPs2(QString folder) {
    if (gameActive()) {
        savesErrorText = QStringLiteral("Нельзя экспортировать сохранение во время игры.");
        emit savesChanged();
        return false;
    }
    if (!QDir().mkpath(folder) || !QFileInfo(folder).isDir()) {
        savesErrorText = QStringLiteral("Не удалось открыть папку экспорта.");
        emit savesChanged();
        return false;
    }
    const QString base = QStringLiteral("slot%1-%2").arg(activeSaveSlotValue, 2, 10, QChar('0'))
        .arg(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss"));
    QString destination = QDir(folder).filePath(base + ".ps2");
    for (int suffix = 1; QFileInfo(destination).exists() || QFileInfo(destination).isSymLink(); ++suffix)
        destination = QDir(folder).filePath(base + QStringLiteral("-%1.ps2").arg(suffix));
    const auto result = savesManager().exportPs2Image(activeSaveSlotValue, destination, false);
    savesErrorText = result.ok ? QString() : result.error
        + (result.warning.isEmpty() ? QString() : QStringLiteral(" ") + result.warning);
    savesMessageText = result.ok
        ? QStringLiteral("Сохранение экспортировано: %1").arg(result.path)
            + (result.warning.isEmpty() ? QString() : " " + result.warning)
        : QString();
    refreshSaves();
    return result.ok;
}
bool LauncherController::openSavesFolder() {
    savesFolder = QDir(dir).filePath("saves");
    if (!QDir().mkpath(savesFolder)) { savesErrorText = QStringLiteral("Не удалось создать папку сохранений."); emit savesChanged(); return false; }
    QDesktopServices::openUrl(QUrl::fromLocalFile(savesFolder));
    emit savesChanged(); return true;
}

}
