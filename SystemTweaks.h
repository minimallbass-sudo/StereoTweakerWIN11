#pragma once
#include <QString>
#include <QVector>

struct SystemTweakItem {
    QString id;
    QString category;      // Категория (Ярлыки, Питание, Конфиденциальность и т.д.)
    QString title;         // Название параметра
    QString description;   // Краткое описание
    QString whyNeeded;     // Зачем нужен этот параметр
    QString consequences;  // Последствия отключения / изменения
    bool isEnabled = false;
    bool isCustom = false;
    QString regHive;       // "HKCU" или "HKLM" (для пользовательских твиков)
    QString regPath;       // путь в реестре
    QString regValueName;  // имя параметра
    QString regType;       // "DWORD" или "SZ"
    QString enabledVal;    // значение при включении
    QString disabledVal;   // значение при выключении
    QString osSupport = "all"; // "all", "win11", "win10"
};

class SystemTweaks {
public:
    static bool isRunningAsAdmin();
    static bool isLongPathsEnabled();
    static bool setLongPathsEnabled(bool enabled, QString* errorOut = nullptr);

    static QVector<SystemTweakItem> loadAllTweaks();
    static bool setTweakEnabled(SystemTweakItem& item, bool enabled, QString* errorOut = nullptr);
    static bool addCustomTweak(const SystemTweakItem& item, QString* errorOut = nullptr);
    static bool removeCustomTweak(const QString& id, QString* errorOut = nullptr);
    static void rebuildIconCacheAndRestartExplorer();
};