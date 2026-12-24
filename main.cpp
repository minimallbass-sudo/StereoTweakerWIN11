#include <QApplication>
#include <QFont>
#include <QIcon>
#include <QFileInfo>
#include "MainWindow.h"
#include "AppLogger.h"
#include "NativeModEngine.h"
#include "StereoTalkEngine.h"
#include <QSystemTrayIcon>
#include <QSettings>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("StereoTweaker");
    app.setOrganizationName("StereoTipLab");
    app.setApplicationVersion("1.2.2");
    AppLogger::init();
    app.setFont(QFont("Segoe UI Variable", 10));
    app.setQuitOnLastWindowClosed(false);

    const QString appDir = QCoreApplication::applicationDirPath();
    if (QFileInfo::exists(appDir + "/assets/app.ico")) {
        app.setWindowIcon(QIcon(appDir + "/assets/app.ico"));
    } else if (QFileInfo::exists(appDir + "/assets/app.png")) {
        app.setWindowIcon(QIcon(appDir + "/assets/app.png"));
    }

    // Автоматически применяем сохранённые встроенные модули (если включены)
    NativeModEngine::applySavedModsOnStartup();

    MainWindow window;
    const bool argMin = app.arguments().contains("--minimized");
    const bool appMin = QSettings("StereoTipLab", "StereoTweaker").value("App/StartMinimized", false).toBool();
    const bool startMin = argMin || appMin || StereoTalkEngine::loadSettings().startMinimized;
    if (!startMin || !QSystemTrayIcon::isSystemTrayAvailable()) {
        window.show();
    }

    return app.exec();
}