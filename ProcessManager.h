#pragma once
#include <QString>
#include <QVector>
#include <QIcon>
#include <QtGlobal>

struct RunningProcessInfo {
    quint32 pid = 0;
    QString name;
    QString exePath;
    quint32 threads = 0;
    qint64 workingSetBytes = 0;
    qint64 privateBytes = 0;
    double cpuPercent = 0.0;
    QString priorityLabel;
};

enum class ProcessSafetyLevel {
    SystemSafe,     // 🟢 Системный / проверенный
    NormalApp,      // 🔵 Обычная программа
    HighLoadOrIdle, // 🟡 Высокая нагрузка / фон
    Suspicious      // 🔴 Подозрительный (проверить путь)
};

struct ProcessSafetyReport {
    ProcessSafetyLevel level = ProcessSafetyLevel::NormalApp;
    QString badgeText;
    QString reasonRu;
};

struct SystemLoadSnapshot {
    double cpuPercent = 0.0;
    int ramPercent = 0;
    double ramUsedGb = 0.0;
    double ramTotalGb = 0.0;
    int vramPercent = 0;
    double vramUsedGb = 0.0;
    double vramTotalGb = 0.0;
    QString gpuName;
    QString cpuName;
    int processCount = 0;
};

class ProcessManager {
public:
    static QVector<RunningProcessInfo> sampleProcesses(SystemLoadSnapshot* systemLoadOut = nullptr);
    static ProcessSafetyReport analyzeProcess(const RunningProcessInfo& proc);
    static QString cpuBrandName();
    static QString gpuBrandName();
    static QIcon iconForProcess(const RunningProcessInfo& proc);

    static bool terminateProcess(quint32 pid, QString* errorOut = nullptr);
    static bool trimProcessMemory(quint32 pid, QString* errorOut = nullptr);
    static bool setProcessPriority(quint32 pid, int level, QString* errorOut = nullptr); // 0=Idle,1=BelowNormal,2=Normal,3=AboveNormal,4=High
    static void openFileLocation(const QString& exePath);
};
