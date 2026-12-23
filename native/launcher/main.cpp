#include "LauncherController.h"
#include "Logging.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QDir>
#include <QDateTime>
#include <QProcess>
#include <QTimer>

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    launcher::installQtMessageLogger(QDir(QCoreApplication::applicationDirPath()).filePath("logs/launcher.log"));
    launcher::appendLog(QDir(QCoreApplication::applicationDirPath()).filePath("logs/launcher.log"),
        QString("%1 Application startup\n").arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs)).toUtf8());
    app.setApplicationName("Drakengard Launcher");
    app.setApplicationVersion("0.1.0");
    QQuickStyle::setStyle("Basic");
    launcher::LauncherController controller(QCoreApplication::applicationDirPath());
    QObject::connect(&controller, &launcher::LauncherController::installedLauncherReady, &app,
        [&app, &controller](const QString& program, const QString& directory) {
            if (QProcess::startDetached(program, {}, directory))
                QTimer::singleShot(0, &app, &QCoreApplication::quit);
            else {
                controller.reportInstalledLauncherHandoffFailed(program);
                qWarning("Could not start installed launcher: %s", qPrintable(program));
            }
        });
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("controller", &controller);
    engine.loadFromModule("DrakengardLauncher", "Main");
    if (engine.rootObjects().isEmpty()) {
        qCritical("Failed to load launcher QML root");
        return 1;
    }
    return app.exec();
}
