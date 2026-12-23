#include "LauncherController.h"
#include "Logging.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QDir>
#include <QDateTime>

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    launcher::installQtMessageLogger(QDir(QCoreApplication::applicationDirPath()).filePath("logs/launcher.log"));
    launcher::appendLog(QDir(QCoreApplication::applicationDirPath()).filePath("logs/launcher.log"),
        QString("%1 Application startup\n").arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs)).toUtf8());
    app.setApplicationName("Drakengard Launcher");
    app.setApplicationVersion("0.1.0");
    QQuickStyle::setStyle("Basic");
    launcher::LauncherController controller(QCoreApplication::applicationDirPath());
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("controller", &controller);
    engine.loadFromModule("DrakengardLauncher", "Main");
    if (engine.rootObjects().isEmpty()) {
        qCritical("Failed to load launcher QML root");
        return 1;
    }
    return app.exec();
}
