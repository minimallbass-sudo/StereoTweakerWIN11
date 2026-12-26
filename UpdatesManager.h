#pragma once
#include <QString>
#include <QVector>
#include <functional>

struct AvailableUpdateItem {
    QString kind;        // "Драйвер", "Компонент Windows", "Приложение", "Устройство (драйвер)"
    QString title;       // Название обновления / драйвера / программы
    QString versionInfo; // Версия / ID / размер
    QString actionId;    // winget ID или Windows Update UpdateID
    QString source;      // "winget", "msstore", "wu_driver", "wu_software", "device"
    bool selectable = true;
};

struct UpdateInstallReport {
    bool success = false;
    bool rebootRequired = false;
    int windowsUpdated = 0;
    int driversUpdated = 0;
    int appsUpdated = 0;
    int failedOrSkipped = 0;
    QString summary;
};

class UpdatesManager {
public:
    using ProgressFn = std::function<void(int percent, const QString& status)>;
    using ItemProgressFn = std::function<void(int rowIndex, int percent, const QString& status, bool finished, bool ok)>;

    static bool areUpdatesDisabled();
    static bool isWuServiceAccessible(QString* reasonOut = nullptr);
    static bool setUpdatesDisabled(bool disable, QString* messageOut = nullptr);
    static bool pauseUpdatesDays(int days, QString* messageOut = nullptr);
    static bool resumeUpdates(QString* messageOut = nullptr);

    static bool isRebootPending();
    static bool restartWindowsNow(QString* errorOut = nullptr);

    // Полный поиск всех обновлений программ (winget --include-unknown), драйверов и компонентов Windows
    static QVector<AvailableUpdateItem> checkAllUpdates(ProgressFn onProgress = nullptr, QString* noteOut = nullptr);

    // Пошаговая установка выбранных элементов с живым прогрессом по каждой строке
    static UpdateInstallReport installItemsWithProgress(const QVector<AvailableUpdateItem>& items,
                                                        const QVector<int>& rowIndices,
                                                        ItemProgressFn onItemProgress = nullptr,
                                                        ProgressFn onOverall = nullptr);

    static UpdateInstallReport upgradeAllAutomatically(ProgressFn onProgress = nullptr);
    static bool upgradeAllWinget(QString* outputOut = nullptr);
    static void openWindowsUpdateSettings();
};
