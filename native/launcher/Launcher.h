#pragma once
#include <QObject>
#include <QProcess>
#include <QMap>
#include <QStringList>
#include "Verification.h"
namespace launcher {
enum class Platform { Windows, Linux };
struct LaunchPlan { QString program; QStringList args; QString workingDirectory; QString error; bool nativeUnverified=false; QMap<QString, QString> environment; QStringList unsetEnvironment; };
using EnvLookup = std::function<QString(const QString&)>;
LaunchPlan buildLaunchPlan(Platform platform,const QString& gameDir,const EnvLookup& env);
class Launcher:public QObject {
 Q_OBJECT
public: explicit Launcher(QObject* parent=nullptr); bool start(const LaunchPlan& plan,const VerificationResult& verification);
 bool isRunning()const;
signals: void started(); void finished(int exitCode,QProcess::ExitStatus status); void errorOccurred(const QString& message); void outputReceived(const QByteArray& output);
private: QProcess process;
};
}
