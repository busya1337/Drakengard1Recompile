#include "Launcher.h"
#include <QFileInfo>
#include <QStandardPaths>
#include <QDir>
#include <QProcessEnvironment>
namespace launcher {
LaunchPlan buildLaunchPlan(Platform p,const QString& dir,const EnvLookup& env){
 LaunchPlan x;x.workingDirectory=QFileInfo(dir).absoluteFilePath();
 const bool native=p==Platform::Linux&&env("DRAKENGARD_LAUNCHER_NATIVE")=="1";
 const QString exe=QDir(x.workingDirectory).filePath(p==Platform::Windows||!native?"Drakengard.exe":"Drakengard");
 if(!QFileInfo(exe).isFile()){x.error="Game executable is missing: "+exe;return x;}
 if(p==Platform::Linux&&!native){x.program=QStandardPaths::findExecutable("wine");if(x.program.isEmpty()){x.error="Wine was not found; install Wine or explicitly enable the unverified native launcher.";return x;}x.args={QFileInfo(exe).absoluteFilePath()};}
 else{x.program=QFileInfo(exe).absoluteFilePath();x.nativeUnverified=native;}
 return x;
}
Launcher::Launcher(QObject* parent):QObject(parent){connect(&process,&QProcess::started,this,&Launcher::started);connect(&process,&QProcess::finished,this,&Launcher::finished);connect(&process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError){emit errorOccurred(process.errorString());});}
bool Launcher::isRunning()const{return process.state()!=QProcess::NotRunning;}
bool Launcher::start(const LaunchPlan& plan,const VerificationResult& v){
 if(isRunning()){emit errorOccurred("A game process is already running.");return false;}
 if(!v.ready){emit errorOccurred("Game verification is not ready; launch refused.");return false;}
 if(!plan.error.isEmpty()||plan.program.isEmpty()){emit errorOccurred(plan.error.isEmpty()?"Launch plan is empty.":plan.error);return false;}
  auto environment=QProcessEnvironment::systemEnvironment();
  for(const auto& key:plan.unsetEnvironment)environment.remove(key);
  for(auto it=plan.environment.cbegin();it!=plan.environment.cend();++it)environment.insert(it.key(),it.value());
  process.setProcessEnvironment(environment);process.setWorkingDirectory(plan.workingDirectory);process.start(plan.program,plan.args);return true;
}
}
