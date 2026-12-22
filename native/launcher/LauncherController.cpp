#include "LauncherController.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFuture>
#include <QSettings>
#include <QtConcurrent>

namespace launcher {
LauncherController::LauncherController(QString gameDir, ExpectedHashes hashes, QObject* parent)
    : QObject(parent), dir(QDir::cleanPath(std::move(gameDir))), configFile(QDir(dir).filePath("Drakengard.ini")), expected(std::move(hashes)), game(this), pad(this) {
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
    connect(&game, &Launcher::started, this, [this] { launching=false; launchAfter=false; launchErr.clear(); status.clear(); emit statusChanged(); emit gameRunningChanged(); emit gameStarted(); });
    connect(&game, &Launcher::finished, this, [this](int code, QProcess::ExitStatus state) {
        launching=false; launchAfter=false; pad.setEnabled(true);
        status = state == QProcess::CrashExit ? QString("Игра завершилась с ошибкой (код %1)").arg(code) : QString("Игра завершена. Код выхода: %1").arg(code);
        emit statusChanged(); emit gameRunningChanged(); emit gameFinished(code, state == QProcess::CrashExit);
    });
    connect(&game, &Launcher::errorOccurred, this, [this](const QString& e) { finishLaunchError(e); });
    connect(&pad, &drakengard::GamepadInput::statusChanged, this, &LauncherController::gamepadStatusChanged);
    connect(&pad, &drakengard::GamepadInput::actionTriggered, this, [this](auto action) { if (!gameActive()) emit gamepadAction(static_cast<int>(action)); });
    validConfig = GameConfig::read(configFile, &config, &errorConfig);
    if (validConfig) {
        iso=GameConfig::resolvePath(dir,config.iso()); bios=GameConfig::resolvePath(dir,config.bios()); mec=GameConfig::resolvePath(dir,config.mec());
        savedIso=iso; savedBios=bios; savedMec=mec;
        hashRepairNeeded=config.biosHash()!=expected.bios || config.mecHash()!=expected.mec;
        isDirty=hashRepairNeeded;
        verifyAsync();
    } else { verified.ready=false; emit configChanged(); }
}
void LauncherController::showCheckingRows() {
    const QStringList names{"Образ игры (ISO)", "BIOS", "MEC", "boot.elf", "boot-plan.bin", "hardware-state.bin"};
    const QStringList paths{iso,bios,mec,
        validConfig ? GameConfig::resolvePath(dir,config.bootElf()) : QString(),
        validConfig ? GameConfig::resolvePath(dir,config.bootPlan()) : QString(),
        validConfig ? GameConfig::resolvePath(dir,config.hardwareState()) : QString()};
    fileRows.clear();
    for (int i=0;i<names.size();++i)
        fileRows.push_back(QVariantMap{{"name",names[i]},{"path",paths[i]},{"state","checking"},{"message","Проверка…"}});
}
void LauncherController::applyVerification(const VerificationResult& result) {
    verified = result;
    const QStringList names{"Образ игры (ISO)", "BIOS", "MEC", "boot.elf", "boot-plan.bin", "hardware-state.bin"};
    const QStringList paths{iso,bios,mec,
        GameConfig::resolvePath(dir,config.bootElf()),
        GameConfig::resolvePath(dir,config.bootPlan()),
        GameConfig::resolvePath(dir,config.hardwareState())};
    fileRows.clear();
    for (int i=0; i<6; ++i) {
        FileResult f = i < result.files.size() ? result.files[i] : FileResult{};
        if (i == 1 || i == 2 || i == 4 || i == 5) {
            const QString prefix = i == 1 ? "BIOS" : i == 2 ? "MEC" :
                                   i == 4 ? "boot-plan config hash" : "hardware-state config hash";
            for (const auto& core : result.files)
                if (core.name.startsWith(prefix) &&
                    core.state != FileState::Ok) f = core;
        }
        QString stateName;
        switch (f.state) { case FileState::Ok: stateName="ok"; break; case FileState::Missing: stateName="missing"; break; case FileState::Mismatch: stateName="mismatch"; break; case FileState::UnsupportedProfile: stateName="unsupported"; break; }
        fileRows.push_back(QVariantMap{{"name",names[i]},{"path",paths[i]},{"state",stateName},{"message",f.message}});
    }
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
    const auto c=config; const auto e=expected; const auto d=dir; const auto i=iso, b=bios, m=mec;
    const bool saved = i==savedIso && b==savedBios && m==savedMec && !hashRepairNeeded;
    const VerificationInputs inputs = saved ? configVerificationInputs(c,d) : wizardVerificationInputs(c,d,i,b,m);
    watcher.setFuture(QtConcurrent::run([e,inputs] {
        return verifyFiles(e, inputs);
    }));
}
void LauncherController::setSelection(QString* target,const QString& path) {
    if (path.isEmpty() || path.contains('\n') || path.contains('\r') || path.contains(QChar(0))) { launchErr="Путь не должен быть пустым или содержать перевод строки."; emit statusChanged(); return; }
    const QString selected=GameConfig::resolvePath(dir,path);
    if (*target == selected) return;
    cancelLaunchIntent();
    *target=selected; isDirty=(iso!=savedIso || bios!=savedBios || mec!=savedMec || hashRepairNeeded); launchErr.clear(); emit selectionChanged(); emit statusChanged(); verifyAsync();
}
void LauncherController::setIsoPath(const QString& p) { setSelection(&iso,p); }
void LauncherController::setBiosPath(const QString& p) {
    if (p.isEmpty() || p.contains('\n') || p.contains('\r') || p.contains(QChar(0))) { launchErr="Путь не должен быть пустым или содержать перевод строки."; emit statusChanged(); return; }
    const QString selected=GameConfig::resolvePath(dir,p);
    const QString found=discoverMec(selected);
    if (selected==bios && found==mec) return;
    cancelLaunchIntent();
    bios=selected; mec=found; isDirty=(iso!=savedIso || bios!=savedBios || mec!=savedMec || hashRepairNeeded);
    launchErr.clear(); emit selectionChanged(); emit statusChanged(); verifyAsync();
}
void LauncherController::setMecPath(const QString& p) { setSelection(&mec,p); }
void LauncherController::verifyNow() { if (!verifying && !watcher.isRunning()) verifyAsync(); }
bool LauncherController::saveConfig() {
    if (!expected.complete() || !ready() || !isDirty) return false;
    QString error;
    if (!config.writeVerified(configFile,iso,bios,expected.bios,mec,expected.mec,&error)) { launchErr=error; emit statusChanged(); return false; }
    if (!GameConfig::read(configFile,&config,&error)) { launchErr=error; emit statusChanged(); return false; }
    iso=GameConfig::resolvePath(dir,config.iso()); bios=GameConfig::resolvePath(dir,config.bios()); mec=GameConfig::resolvePath(dir,config.mec());
    savedIso=iso; savedBios=bios; savedMec=mec; isDirty=false; hashRepairNeeded=false;
    verifying=false; pending=false; ++generation;
    applyVerification(verified);
    status="Профиль сохранён."; launchErr.clear();
    emit selectionChanged(); emit configChanged(); emit verificationChanged(); emit statusChanged(); emit saved(); return true;
}
void LauncherController::launchGame() {
    if (gameActive()) return;
    if (!ready()) { finishLaunchError(verifying?"Проверка файлов ещё выполняется.":"Файлы игры не готовы."); return; }
    if (isDirty && !saveConfig()) {
        finishLaunchError(launchErr.isEmpty()?"Не удалось сохранить проверенный профиль.":launchErr); return;
    }
    launching=true;
    pad.setEnabled(false);
    emit gameRunningChanged();
    QFile snapshotFile(configFile);
    if (!snapshotFile.open(QIODevice::ReadOnly)) { finishLaunchError("Не удалось прочитать Drakengard.ini перед запуском."); return; }
    launchConfigSnapshot=snapshotFile.readAll();
    if (snapshotFile.error() != QFileDevice::NoError) { finishLaunchError("Не удалось прочитать Drakengard.ini перед запуском."); return; }
    GameConfig fresh;
    QString error;
    if (!GameConfig::read(configFile, &fresh, &error)) { finishLaunchError(error); return; }
    QFile checkSnapshot(configFile);
    if (!checkSnapshot.open(QIODevice::ReadOnly) || checkSnapshot.readAll() != launchConfigSnapshot) {
        finishLaunchError("Drakengard.ini изменён во время проверки; повторите запуск.");
        return;
    }
    config=fresh;
    validConfig=true;
    errorConfig.clear();
    iso=GameConfig::resolvePath(dir,config.iso());
    bios=GameConfig::resolvePath(dir,config.bios());
    mec=GameConfig::resolvePath(dir,config.mec());
    savedIso=iso; savedBios=bios; savedMec=mec;
    hashRepairNeeded=config.biosHash()!=expected.bios || config.mecHash()!=expected.mec;
    isDirty=hashRepairNeeded;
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
        if (!saveConfig()) {
            finishLaunchError(launchErr.isEmpty()?"Не удалось сохранить проверенный профиль.":launchErr);
            return;
        }
        QFile savedConfig(configFile);
        if (!savedConfig.open(QIODevice::ReadOnly)) {
            finishLaunchError("Drakengard.ini изменён во время проверки; повторите запуск.");
            return;
        }
        launchConfigSnapshot=savedConfig.readAll();
        if (savedConfig.error() != QFileDevice::NoError) {
            finishLaunchError("Drakengard.ini изменён во время проверки; повторите запуск.");
            return;
        }
    }
#ifdef Q_OS_WIN
    constexpr auto platform=Platform::Windows;
#else
    constexpr auto platform=Platform::Linux;
#endif
    const auto plan=buildLaunchPlan(platform,dir,[](const QString& k){ return qEnvironmentVariable(k.toUtf8().constData()); });
    if (!plan.error.isEmpty()) { finishLaunchError(plan.error); return; }
    QFile currentConfig(configFile);
    if (!currentConfig.open(QIODevice::ReadOnly) || currentConfig.readAll() != launchConfigSnapshot) {
        finishLaunchError("Drakengard.ini изменён во время проверки; повторите запуск.");
        return;
    }
    if (!game.start(plan,verified) && !game.isRunning())
        finishLaunchError("Не удалось запустить игровой процесс.");
}
void LauncherController::finishLaunchError(const QString& message) {
    launchAfter=false;
    launching=false;
    pad.setEnabled(!game.isRunning());
    launchErr=message;
    status=message;
    emit statusChanged();
    emit gameRunningChanged();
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
}
void LauncherController::openBrowser(const QString& mode,const QString& start) {
    if (mode!="iso"&&mode!="bios"&&mode!="mec") return;
    pickerMode=mode; pickerOpen=true; QString selected=start;
    if (selected.isEmpty()) selected=mode=="iso"?iso:mode=="bios"?bios:mec;
    QFileInfo fi(selected); pickerPath=fi.isDir()?fi.absoluteFilePath():fi.absolutePath();
    if (pickerPath.isEmpty()||!QFileInfo(pickerPath).isDir()) pickerPath=QDir::homePath();
    if (pickerPath.isEmpty()||!QFileInfo(pickerPath).isDir()) pickerPath=QDir::rootPath();
    refreshBrowser(); emit browserChanged();
}
void LauncherController::refreshBrowser() {
    entries.clear(); pickerError.clear(); roots=false;
    if (pickerPath.isEmpty() || !QFileInfo(pickerPath).isDir()) {
        roots=true;
#ifdef Q_OS_WIN
        for (const auto& d : QDir::drives()) entries.push_back(QVariantMap{{"name",d.absoluteFilePath()},{"path",d.absoluteFilePath()},{"isDir",true}});
#else
        pickerPath="/"; entries.push_back(QVariantMap{{"name","/"},{"path","/"},{"isDir",true}});
#endif
        emit browserChanged(); return;
    }
    QDir d(pickerPath);
    if (!d.isReadable()) pickerError="Нет доступа к папке.";
    QFileInfoList list=d.entryInfoList(QDir::Dirs|QDir::Files|QDir::NoDotAndDotDot|QDir::Readable, QDir::DirsFirst|QDir::Name|QDir::IgnoreCase);
    for (const auto& fi:list) {
        if (!fi.isDir()) {
            const auto ext=fi.suffix().toLower();
            if ((pickerMode=="iso"&&ext!="iso")||(pickerMode=="bios"&&ext!="bin")||(pickerMode=="mec"&&ext!="mec")) continue;
        }
        entries.push_back(QVariantMap{{"name",fi.fileName()},{"path",fi.absoluteFilePath()},{"isDir",fi.isDir()}});
    }
    emit browserChanged();
}
void LauncherController::browserEnter(int n) {
    if (n<0||n>=entries.size()) return;
    const auto entry=entries[n].toMap(); const QString p=entry["path"].toString();
    if (entry["isDir"].toBool()) { pickerPath=p; refreshBrowser(); return; }
    if (pickerMode=="iso") setIsoPath(p); else if (pickerMode=="bios") setBiosPath(p); else setMecPath(p);
    pickerOpen=false; emit browserChanged();
}
void LauncherController::browserUp() {
    if (roots) return;
    const QDir current(pickerPath);
    if (current.isRoot()) {
#ifdef Q_OS_WIN
        pickerPath.clear(); roots=true; refreshBrowser();
#endif
        return;
    }
    pickerPath=current.absoluteFilePath(".."); refreshBrowser();
}
void LauncherController::browserSetPath(const QString& p) { if (p.contains('\n')||p.contains('\r')||p.contains(QChar(0))) {pickerError="Некорректный путь.";emit browserChanged();return;} if (QFileInfo(p).isDir()) pickerPath=QDir::cleanPath(p); else {pickerError="Папка не найдена.";emit browserChanged();return;} refreshBrowser(); }
void LauncherController::browserCancel(){pickerOpen=false;emit browserChanged();}
void LauncherController::browserRefresh(){refreshBrowser();}
void LauncherController::saveUiGeometry(int w,int h){
    if (!QDir(dir).mkpath("config")) { launchErr="Не удалось создать папку config для настроек интерфейса."; emit statusChanged(); return; }
    QSettings s(QDir(dir).filePath("config/launcher.ini"),QSettings::IniFormat);s.setValue("window/width",w);s.setValue("window/height",h);s.sync();
    if (s.status()!=QSettings::NoError) { launchErr="Не удалось сохранить размер окна."; emit statusChanged(); }
}
QVariantList LauncherController::loadUiGeometry()const{QSettings s(QDir(dir).filePath("config/launcher.ini"),QSettings::IniFormat);return {s.value("window/width",1280),s.value("window/height",800)};}
void LauncherController::triggerGamepadAction(int a){if (!gameActive()) emit gamepadAction(a);}
}
