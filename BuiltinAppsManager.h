#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <QIcon>

enum class BuiltinAppKind {
    AppxStoreApp,
    OptionalFeature,
    OneDriveApp,
    EdgeBrowser,
    CopilotApp
};

struct BuiltinAppEntry {
    QString id;
    QString title;
    QString description;
    QString category;        // "Система / ИИ", "Мультимедиа", "Игры / Xbox", "Интернет", "Утилиты", "Компоненты Windows"
    QString appxFilter;
    QString wingetId;
    QString optionalFeature;
    BuiltinAppKind kind = BuiltinAppKind::AppxStoreApp;
    bool installedOrEnabled = false;
};

struct BuiltinAppProfile {
    QString id;              // "gamer", "editor", "artist", "minimal", "office"
    QString titleRu;
    QString descriptionRu;
    QStringList removeIds;
    QStringList keepIds;
};

class BuiltinAppsManager {
public:
    static QVector<BuiltinAppEntry> loadApps();
    static QIcon iconForApp(const BuiltinAppEntry& app);
    static bool setAppPresent(BuiltinAppEntry& app, bool present, QString* outputOrError = nullptr);
    static QVector<BuiltinAppProfile> profiles();
    static int applyProfile(const QString& profileId, QString* summaryOut = nullptr);
};
