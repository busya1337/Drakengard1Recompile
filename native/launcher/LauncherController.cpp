#include "LauncherController.h"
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
#include <string>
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
std::filesystem::path fsPath(const QString& path) {
#ifdef Q_OS_WIN
    return std::filesystem::path(path.toStdWString());
#else
    const auto encoded = QFile::encodeName(path);
    return std::filesystem::path(encoded.constData());
#endif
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
QString graphicsUnavailableError(const LauncherController& controller) {
    if (controller.gameActive()) return "Настройки графики нельзя менять во время игры.";
    if (controller.buildActive()) return "Настройки графики нельзя менять во время сборки.";
    if (!controller.configValid()) return "Настройки графики недоступны: config/Drakengard.ini не прочитан.";
    return {};
}
}

LauncherController::LauncherController(QString gameDir, ExpectedHashes hashes, QObject* parent)
    : QObject(parent), dir(QDir::cleanPath(std::move(gameDir))), configFile(GameConfig::configPath(dir)), expected(std::move(hashes)), game(this), kitBuild(this), pad(this) {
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
    connect(&game, &Launcher::started, this, [this] { logEvent("Game started"); launching=false; launchAfter=false; launchErr.clear(); status.clear(); emit statusChanged(); emit gameRunningChanged(); emit savesChanged(); emit gameStarted(); });
    connect(&game, &Launcher::finished, this, [this](int code, QProcess::ExitStatus state) {
        logEvent(QString("Game finished exitCode=%1 crashed=%2").arg(code).arg(state == QProcess::CrashExit));
        launching=false; launchAfter=false; pad.setEnabled(true);
        status = state == QProcess::CrashExit ? QString("Игра завершилась с ошибкой (код %1)").arg(code) : QString("Игра завершена. Код выхода: %1").arg(code);
        emit statusChanged(); emit gameRunningChanged(); refreshSaves(); emit gameFinished(code, state == QProcess::CrashExit);
    });
    connect(&game, &Launcher::errorOccurred, this, [this](const QString& e) { finishLaunchError(e); });
    connect(&pad, &drakengard::GamepadInput::statusChanged, this, &LauncherController::gamepadStatusChanged);
    connect(&pad, &drakengard::GamepadInput::rawStateChanged, this, &LauncherController::gamepadRawChanged);
    connect(&pad, &drakengard::GamepadInput::rawStateChanged, this, [this] {
        handlePadRawState(pad.pressedTokens());
    });
    connect(&pad, &drakengard::GamepadInput::rawButtonPressed, this, [this](const QString& token) {
        handlePadRawButton(token, pad.pressedTokens());
    });
    connect(&pad, &drakengard::GamepadInput::actionTriggered, this, [this](auto action) {
        if (!gameActive() && !suppressPadNavigation && !(captureActive && captureType == "pad"))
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
    if (!controls.profiles.contains("default"))
        controls.profiles.emplace("default", drakengard::ControlSettings::defaults().activeProfile());
    if (!controls.profiles.contains(controls.active)) controls.active = "default";
    savedControls = controls;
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
    config=fresh;
    configOriginalBytes = fresh.rawBytes();
    activeSaveSlotValue = freshSlot;
    gameVolume = freshVolume;
    lastNonZeroVolume = freshVolume > 0 ? freshVolume : freshLastVolume;
    validConfig=true;
    errorConfig.clear();
    iso=GameConfig::resolvePath(dir,config.iso());
    bootElf=GameConfig::resolvePath(dir,config.bootElf());
    savedIso=iso; isDirty=false;
    refreshSaves();
    if (SaveManager::isSlotInUse(savesManager().slotPath(activeSaveSlotValue))) {
        finishLaunchError("Слот сохранения используется другим процессом.");
        return;
    }
    if (audioChangedState) emit audioChanged();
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
    pad.setEnabled(!game.isRunning());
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
    pad.setEnabled(!game.isRunning());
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
int LauncherController::controlDevice() const { return controls.activeProfile().device; }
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
        const QString key = QString::fromUtf8(drakengard::controlKeyName(binding.key).data(),
                                               static_cast<qsizetype>(drakengard::controlKeyName(binding.key).size()));
        const QString padToken = QString::fromUtf8(drakengard::padTokenName(binding.pad).data(),
                                                    static_cast<qsizetype>(drakengard::padTokenName(binding.pad).size()));
        rows.push_back(QVariantMap{
            {"id", i < 16 ? "button:" + QString::number(i) : "axis:" + QString::number((i - 16) / 2) + ":" + QString::number((i - 16) % 2)},
            {"label", labels[i]}, {"keyToken", key}, {"keyLabel", keyLabel(key)},
            {"padToken", padToken}, {"padLabel", padLabel(padToken)}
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
void LauncherController::selectControlProfile(const QString& name) {
    const auto it = controls.profiles.find(name.toStdString());
    if (it == controls.profiles.end() || controls.active == name.toStdString()) return;
    controls.active = name.toStdString();
    captureActive = false; captureType.clear(); captureId.clear(); controlError.clear();
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    emit controlsChanged();
}
void LauncherController::createControlProfile() {
    int number = 1;
    QString name;
    do { name = "profile" + QString::number(number++); } while (controls.profiles.contains(name.toStdString()));
    controls.profiles.emplace(name.toStdString(), controls.profiles.contains("default")
        ? controls.profiles.at("default") : drakengard::ControlSettings::defaults().activeProfile());
    controls.active = name.toStdString();
    controlsDirtyState = true; controlError.clear(); captureActive = false;
    emit controlsChanged();
}
void LauncherController::deleteControlProfile(const QString& name) {
    if (name == "default" || !controls.profiles.contains(name.toStdString())) {
        controlError = "Профиль по умолчанию нельзя удалить.";
        emit controlsChanged();
        return;
    }
    controls.profiles.erase(name.toStdString());
    if (controls.active == name.toStdString()) controls.active = "default";
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    controlError.clear(); captureActive = false; captureType.clear(); captureId.clear();
    emit controlsChanged();
}
void LauncherController::resetControlProfile() {
    auto defaults = drakengard::ControlSettings::defaults();
    controls.profiles[controls.active] = defaults.activeProfile();
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    controlError.clear(); captureActive = false; captureType.clear(); captureId.clear();
    emit controlsChanged();
}
void LauncherController::setControlDevice(int device) {
    if (device < 0 || device > 3) { controlError = "Устройство должно быть от 1 до 4."; emit controlsChanged(); return; }
    controls.profiles[controls.active].device = device;
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    controlError.clear(); emit controlsChanged();
}
void LauncherController::startCapture(const QString& bindingId, const QString& kind) {
    const auto parts = bindingId.split(':');
    bool valid = (parts.size() == 2 && parts[0] == "button" && parts[1].toInt() >= 0 && parts[1].toInt() < 16) ||
                 (parts.size() == 3 && parts[0] == "axis" && parts[1].toInt() >= 0 && parts[1].toInt() < 4 &&
                  parts[2].toInt() >= 0 && parts[2].toInt() < 2);
    if (!valid || (kind != "key" && kind != "pad")) { controlError = "Не удалось начать переназначение."; emit controlsChanged(); return; }
    deferredPadToken.clear();
    captureActive = true; captureId = bindingId; captureType = kind; controlError.clear();
    emit controlsChanged();
}
void LauncherController::captureKey(int qtKey) {
    if (!captureActive || captureType != "key") return;
    if (qtKey == Qt::Key_Shift || qtKey == Qt::Key_Control || qtKey == Qt::Key_Alt || qtKey == Qt::Key_Meta) {
        controlError = "Клавиши-модификаторы пока не поддерживаются.";
        emit controlsChanged();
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
    if (key == K::None) { controlError = "Эта клавиша не поддерживается."; emit controlsChanged(); return; }
    const auto parts = captureId.split(':');
    drakengard::Binding* binding = parts[0] == "button"
        ? &controls.profiles[controls.active].buttons[static_cast<std::size_t>(parts[1].toInt())]
        : &controls.profiles[controls.active].directions[static_cast<std::size_t>(parts[1].toInt())][static_cast<std::size_t>(parts[2].toInt())];
    binding->key = key;
    captureActive = false; captureType.clear(); captureId.clear(); controlError.clear();
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    emit controlsChanged();
}
void LauncherController::capturePadToken(const QString& token) {
    if (!captureActive || captureType != "pad") return;
    const auto parsed = drakengard::parsePadToken(token.toStdString());
    if (parsed == drakengard::PadToken::None || parsed == drakengard::PadToken::Count) {
        controlError = "Кнопка геймпада не распознана."; emit controlsChanged(); return;
    }
    const auto parts = captureId.split(':');
    drakengard::Binding* binding = parts[0] == "button"
        ? &controls.profiles[controls.active].buttons[static_cast<std::size_t>(parts[1].toInt())]
        : &controls.profiles[controls.active].directions[static_cast<std::size_t>(parts[1].toInt())][static_cast<std::size_t>(parts[2].toInt())];
    binding->pad = parsed;
    deferredPadToken.clear();
    captureActive = false; captureType.clear(); captureId.clear(); controlError.clear();
    controlsDirtyState = controls.serialize() != savedControls.serialize();
    emit controlsChanged();
}
void LauncherController::cancelCapture() {
    if (!captureActive) return;
    deferredPadToken.clear();
    captureActive = false; captureType.clear(); captureId.clear(); controlError.clear();
    emit controlsChanged();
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
bool LauncherController::saveControls() {
    if (gameActive()) { controlError = "Нельзя сохранять управление во время игры."; emit controlsChanged(); return false; }
    if (controlsIOError || !validConfig) { controlError = "Не удалось прочитать config/Drakengard.ini; сохранение заблокировано."; emit controlsChanged(); return false; }
    if (!controlConflicts().isEmpty()) { controlError = "Устраните конфликты назначений перед сохранением."; emit controlsChanged(); return false; }
    if (!controls.validate().empty()) { controlError = "Настройки управления не прошли проверку."; emit controlsChanged(); return false; }
    QString error;
    if (!updateConfigFile(dir, &configOriginalBytes, [this](auto& value) {
            value.controls = controls;
            return true;
        }, &error)) {
        controlError = "config/Drakengard.ini изменён на диске или не удалось сохранить управление: " + error;
        emit controlsChanged();
        return false;
    }
    GameConfig::read(configFile, &config, nullptr);
    configOriginalBytes = config.rawBytes();
    controlsIOError = false;
    savedControls = controls; controlsDirtyState = false; controlError.clear(); status = "Управление сохранено.";
    emit controlsChanged(); emit statusChanged(); return true;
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
bool LauncherController::setGameWindowSize(int width, int height) {
    if (gameActive() || buildActive() || !validConfig) {
        graphicsErrorText = graphicsUnavailableError(*this);
        emit graphicsChanged();
        return false;
    }
    if (!drakengard::config::validGameWindowSize(width, height)) {
        graphicsErrorText = "Недопустимый размер игрового окна.";
        emit graphicsChanged();
        return false;
    }
    if (width == config.gameWidth() && height == config.gameHeight()) {
        graphicsErrorText.clear();
        emit graphicsChanged();
        return true;
    }
    QString error;
    if (!updateConfigFile(dir, &configOriginalBytes, [=](auto& cfg) {
            cfg.gameWidth = width;
            cfg.gameHeight = height;
            return true;
        }, &error)) {
        graphicsErrorText = "Не удалось сохранить размер игрового окна: " + error;
        emit graphicsChanged();
        return false;
    }
    QString readError;
    if (!GameConfig::read(configFile, &config, &readError)) {
        graphicsErrorText = "Размер игрового окна сохранён, но не удалось перечитать config/Drakengard.ini: " + readError;
        emit graphicsChanged();
        return false;
    }
    configOriginalBytes = config.rawBytes();
    graphicsErrorText.clear();
    emit graphicsChanged();
    return true;
}
QVariantList LauncherController::gameWindowSizeOptions() const {
    const int currentWidth = config.gameWidth(), currentHeight = config.gameHeight();
    QVariantList options;
    bool matchedPreset = false;
    const struct Preset { int width, height; const char* label; } presets[] = {
        {0, 0, "Авто"}, {1280, 720, "1280×720"}, {1920, 1080, "1920×1080"}, {2560, 1440, "2560×1440"}
    };
    for (const auto& preset : presets) {
        const bool current = currentWidth == preset.width && currentHeight == preset.height;
        matchedPreset = matchedPreset || current;
        options.push_back(QVariantMap{{"width", preset.width}, {"height", preset.height},
                                      {"label", QString::fromUtf8(preset.label)}, {"current", current}});
    }
    if (!matchedPreset && drakengard::config::validGameWindowSize(currentWidth, currentHeight) &&
        !(currentWidth == 0 && currentHeight == 0)) {
        options.push_back(QVariantMap{{"width", currentWidth}, {"height", currentHeight},
                                      {"label", QStringLiteral("Другое (%1×%2)").arg(currentWidth).arg(currentHeight)},
                                      {"current", true}});
    }
    return options;
}
bool LauncherController::setGraphicsAspect(const QString& aspect) {
    if (gameActive() || buildActive() || !validConfig) {
        graphicsErrorText = graphicsUnavailableError(*this);
        emit graphicsChanged();
        return false;
    }
    if (!drakengard::config::validAspect(aspect.toStdString())) {
        graphicsErrorText = "Недопустимые пропорции.";
        emit graphicsChanged();
        return false;
    }
    if (aspect == config.aspect()) {
        graphicsErrorText.clear();
        emit graphicsChanged();
        return true;
    }
    QString error;
    if (!updateConfigFile(dir, &configOriginalBytes, [=](auto& cfg) {
            cfg.aspect = aspect.toStdString();
            return true;
        }, &error)) {
        graphicsErrorText = "Не удалось сохранить пропорции: " + error;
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
    graphicsErrorText.clear();
    emit graphicsChanged();
    return true;
}
bool LauncherController::setGpuScale(int scale) {
    if (gameActive() || buildActive() || !validConfig) {
        graphicsErrorText = graphicsUnavailableError(*this);
        emit graphicsChanged();
        return false;
    }
    if (!drakengard::config::validGpuScale(scale)) {
        graphicsErrorText = "Недопустимый внутренний масштаб GPU.";
        emit graphicsChanged();
        return false;
    }
    if (scale == config.gpuScale()) {
        graphicsErrorText.clear();
        emit graphicsChanged();
        return true;
    }
    QString error;
    if (!updateConfigFile(dir, &configOriginalBytes, [=](auto& cfg) {
            cfg.gpuScale = scale;
            return true;
        }, &error)) {
        graphicsErrorText = "Не удалось сохранить внутренний масштаб GPU: " + error;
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
    graphicsErrorText.clear();
    emit graphicsChanged();
    return true;
}
QVariantList LauncherController::aspectOptions() const {
    const QString current = config.aspect();
    return {
        QVariantMap{{"value", "16:9"}, {"label", "16:9"}, {"current", current == "16:9"}},
        QVariantMap{{"value", "4:3"}, {"label", "4:3"}, {"current", current == "4:3"}}
    };
}
QVariantList LauncherController::gpuScaleOptions() const {
    const int current = config.gpuScale();
    return {
        QVariantMap{{"value", 1}, {"label", QStringLiteral("1×")}, {"current", current == 1}},
        QVariantMap{{"value", 2}, {"label", QStringLiteral("2×")}, {"current", current == 2}}
    };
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
