#pragma once
#include <QObject>
#include <QString>

class QWidget;

struct AppUpdateInfo {
    bool valid = false;
    bool hasUpdate = false;
    QString currentVersion;
    QString remoteVersion;
    QString tagName;
    QString title;
    QString releaseNotes;
    QString htmlUrl;
    QString installerUrl;
    QString portableUrl;
    qint64 installerSize = 0;
    qint64 portableSize = 0;
    QString errorText;
};

// Автоматическая проверка, загрузка и тихая установка обновлений StereoTweaker Win2027 с автоперезапуском
class AppUpdater : public QObject {
    Q_OBJECT
public:
    static bool isAutoCheckEnabled();
    static void setAutoCheckEnabled(bool enabled);

    // Сравнение версий формата MAJOR.MINOR.PATCH (>0 если remote новее current)
    static int compareVersions(const QString& remoteVer, const QString& currentVer);

    // Асинхронная проверка обновлений на GitHub Releases:
    // silentIfUpToDate = true  -> при старте (ничего не показывает, если актуально или версия пропущена)
    // silentIfUpToDate = false -> ручная проверка по кнопке (показывает результат в любом случае)
    static void checkForUpdatesAsync(QWidget* parent, bool silentIfUpToDate);

    // Показать окно с предложением обновить и кнопкой «⬇ Обновить сейчас» (скачивание + установка + перезапуск)
    static void showUpdateDialog(QWidget* parent, const AppUpdateInfo& info);
};
