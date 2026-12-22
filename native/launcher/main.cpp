#include "LauncherController.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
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
