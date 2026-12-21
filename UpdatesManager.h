#pragma once
#include <QString>
#include <QVector>
#include <functional>

struct AvailableUpdateItem {
    QString kind;        // "Драйвер", "Компонент Windows", "Приложение", "Инфо"
    QString title;       // Название обновления / драйвера / программы
    QString versionInfo; // Версия / ID / размер
    QString actionId;    // winget ID (если есть)
    bool selectable = true;
};

struct UpdateInstallReport {
    bool success = false;
    bool rebootRequired = false;
    int windowsUpdated = 0;
    int appsUpdated = 0;
    int failedOrSkipped = 0;
    QString summary;
};

class UpdatesManager {
public:
    using ProgressFn = std::function<void(int percent, const QString& status)>;

    static bool areUpdatesDisabled();
    static bool isWuServiceAccessible(QString* reasonOut = nullptr);
    static bool setUpdatesDisabled(bool disable, QString* messageOut = nullptr);
    static bool pauseUpdatesDays(int days, QString* messageOut = nullptr);
    static bool resumeUpdates(QString* messageOut = nullptr);

    static bool isRebootPending();
    static bool restartWindowsNow(QString* errorOut = nullptr);

    static QVector<AvailableUpdateItem> checkAllUpdates(ProgressFn onProgress = nullptr, QString* noteOut = nullptr);
    static UpdateInstallReport upgradeAllAutomatically(ProgressFn onProgress = nullptr);
    static bool upgradeAllWinget(QString* outputOut = nullptr);
    static void openWindowsUpdateSettings();
};
