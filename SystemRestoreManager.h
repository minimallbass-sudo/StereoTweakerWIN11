#pragma once
#include <QString>
#include <QVector>

struct RestorePointInfo {
    int sequenceNumber = 0;
    QString description;
    QString creationTime;
    QString restoreType;
};

class SystemRestoreManager {
public:
    static bool isRunningAsAdmin();
    static bool ensureProtectionEnabled(QString* errorOut = nullptr);
    static bool createRestorePoint(const QString& description, QString* errorOut = nullptr);
    static QVector<RestorePointInfo> listRestorePoints(QString* errorOut = nullptr);
    static bool restoreToPoint(int sequenceNumber, QString* errorOut = nullptr);
    static void openWindowsRestoreWizard();
    static QString lastCreatedSummary();
};
