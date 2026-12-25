#pragma once
#include <QString>
#include <QVector>
#include <QIcon>
#include <QtGlobal>
#include <functional>

struct MemoryStatusSnapshot {
    int usagePercent = 0;
    double totalGb = 0.0;
    double usedGb = 0.0;
    double freeGb = 0.0;
};

struct RecycleBinInfo {
    qint64 bytes = 0;
    qint64 itemCount = 0;
};

struct CleanupCategory {
    QString id;
    QString title;
    QString description;
    QString folderPath;
    QStringList extraFolders;
    QStringList nameFilters;
    qint64 bytesSize = 0;
    bool selectedByDefault = true;
};

class SystemCleaner {
public:
    using ProgressFn = std::function<void(int percent, const QString& status)>;

    static MemoryStatusSnapshot getMemorySnapshot();
    static QString formatBytes(qint64 bytes);

    static RecycleBinInfo getRecycleBinInfo();
    static bool emptyRecycleBin(qint64* freedBytesOut = nullptr);
    static void openRecycleBinFolder();
    static QIcon createRecycleBinTrayIcon(qint64 bytes, qint64 itemCount);

    static QVector<CleanupCategory> scanCleanupCategories(ProgressFn onProgress = nullptr);
    static qint64 runCleanup(const QVector<CleanupCategory>& categories,
                             const QVector<bool>& checkedFlags,
                             ProgressFn onProgress = nullptr,
                             int* lockedFilesOut = nullptr,
                             qint64* lockedBytesOut = nullptr);
    static QString runPcBoost(qint64* tempFreedOut = nullptr,
                              int* trimmedProcessesOut = nullptr,
                              ProgressFn onProgress = nullptr);
    static bool flushDnsCache();
    static int purgeStandbyAndWorkingSets(bool deepPurge, int* trimmedProcessesOut = nullptr, ProgressFn onProgress = nullptr);
};
