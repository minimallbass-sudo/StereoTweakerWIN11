#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <QIcon>

struct StartupEntry {
    QString name;
    QString command;
    QString exePath;
    QString description;
    QString location;
    bool isHkcu = true;
    bool isWow64 = false;
    bool isEnabled = true;
};

struct StartupProfile {
    QString id;
    QString titleRu;
    QStringList enabledNames;
    bool isCustom = false;
};

class StartupManager {
public:
    static QVector<StartupEntry> loadEntries();
    static QIcon iconForEntry(const StartupEntry& entry);
    static bool setEntryEnabled(StartupEntry& entry, bool enable, QString* errorOut = nullptr);
    static bool deleteEntry(const StartupEntry& entry, QString* errorOut = nullptr);

    static QVector<StartupProfile> loadProfiles();
    static bool saveCurrentAsProfile(const QString& titleRu, const QVector<StartupEntry>& entries);
    static bool deleteProfile(const QString& profileId);
    static int applyProfile(const StartupProfile& prof, bool closeUnselectedRunning, QString* summaryOut = nullptr);
    static int restorePausedEntries(QString* summaryOut = nullptr);
};