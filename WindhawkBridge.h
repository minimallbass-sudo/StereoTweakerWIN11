#pragma once
#include <QString>
#include <QVector>

struct ModSettingField {
    QString key;          // внутренний ключ настройки
    QString labelRu;      // название параметра на русском языке
    QString hintRu;       // расшифровка: за что отвечает и что меняет (на русском)
    QString type;         // "bool", "int", "string", "choice"
    QString value;        // текущее значение (для "choice" хранит вариант из choices)
    int minInt = 0;       // минимум для "int"
    int maxInt = 100;     // максимум для "int"
    QStringList choices;  // список вариантов выбора
};

struct RecommendedModPack {
    QString id;           // "liquid_glass", "dock_pro", "perf", "usability", "visual", "balanced"
    QString titleRu;      // название профиля
    QString descriptionRu;// пояснение, какие моды включаются и зачем
    QStringList modIds;   // список ID рекомендуемых модов
    bool isCustomProfile = false;
};

struct ModCategoryDef {
    QString id;           // уникальный идентификатор (например "cat_taskbar" или "custom_1")
    QString name;         // название категории (подпись в кругляшке и в списке)
    QString iconSpec;     // глиф Segoe Fluent ("\uE75B"), эмодзи ("🔥") или "file:C:/..."
    QString colorHex;     // цвет акцента ("#60CDFF")
    bool isBuiltin = false;
};

struct SystemModItem {
    QString id;
    QString title;
    QString description;
    QString purposeRu;
    QString category;
    QString targetProcess;
    QString sourceBadge;
    QString windhawkModId;
    bool isWindhawkMod = false;
    bool isCustom = false;
    bool isInstalled = false;
    bool isEnabled = false;
    bool isFavorite = false;
    bool hasPreview = false;
    QString osCompat = "all"; // "all", "win11", "win10"
    QVector<ModSettingField> detailedSettings;
};

struct ModConflictIssue {
    QString severity;       // "critical", "warning", "broken"
    QString title;          // краткий заголовок проблемы
    QStringList modIds;     // ID участвующих модов
    QString processName;    // общий целевой процесс
    QString explanation;    // подробная расшифровка, почему конфликтуют / не применяются
    QString recommendation; // конкретная рекомендация по устранению
    QString disableModId;   // опционально: какой мод предложить отключить в 1 клик
    bool canAutoRepair = false; // можно ли починить автоматически (напр. ; -> |)
};

struct WindhawkCatalogMod {
    QString id;
    QString name;
    QString description;
    QString author;
    QString version;
    QString category;
    QString targetProcess;
    int users = 0;
    int rating = 0; // 0..10
    qint64 updatedMs = 0;
    bool installed = false;
    bool hasUpdate = false;
    QString installedVersion;
    QString osCompat = "all"; // "all", "win11", "win10"
};

class WindhawkBridge {
public:
    static bool isWindhawkInstalled();
    static bool isWindhawkRunning();
    static QString windhawkExecutablePath();
    static QString windhawkDownloadUrl();
    static bool launchWindhawk(QString* errorOut = nullptr);
    static bool stopWindhawk(QString* errorOut = nullptr);
    static bool openModInWindhawk(const QString& modId, QString* messageOut = nullptr);
    static bool openModSourceFile(const QString& modId, QString* errorOut = nullptr);
    static bool openModsSourceFolder(QString* errorOut = nullptr);
    static QString resolveEffectiveModId(const SystemModItem& mod);
    static QString detectModOsCompat(const QString& modId, const QString& title, const QString& description);

    static QString donateUrl();
static bool addDefenderExclusionPath(const QString& targetPath, QString* messageOut = nullptr);
static QStringList defenderExclusionPaths();

    static void setDonateUrl(const QString& url);

    static QVector<RecommendedModPack> recommendedPacks();
    static int applyRecommendedPack(const QString& packId, bool exclusiveInCatalog, QString* summaryOut = nullptr);
    static QVector<RecommendedModPack> loadCustomProfiles();
    static bool saveCurrentAsCustomProfile(const QString& titleRu, const QVector<SystemModItem>& currentMods, QString* summaryOut = nullptr);
    static bool saveCustomProfileWithMods(const QString& editId, const QString& titleRu, const QString& descRu, const QStringList& modIds, const QVector<SystemModItem>& currentMods, QString* summaryOut = nullptr);
    static bool deleteCustomProfile(const QString& profileId);
    static QString exportCustomProfilesJsonPath(QString* errorOut = nullptr);
    static int disableAllMods(QString* summaryOut = nullptr);
    static int restoreLastEnabledMods(QString* summaryOut = nullptr);
    static QStringList lastEnabledModIds();
    static bool addCustomMod(const SystemModItem& mod, QString* errorOut = nullptr);
    static bool importModFromFile(const QString& filePath, SystemModItem* outMod = nullptr, QString* errorOut = nullptr);
    static bool removeCustomMod(const QString& modId, bool alsoRemoveFromRegistry, QString* errorOut = nullptr);
    static bool isModInstalledInWindhawk(const QString& modId);
    static bool uninstallMod(const QString& modId, QString* errorOut = nullptr);
    static QVector<WindhawkCatalogMod> fetchOfficialCatalog(bool forceRefresh = false, QString* statusOut = nullptr);
    static QString fetchModSourceToCache(const QString& modId);
    static bool installOrUpdateModFromCatalog(const QString& modId, QString* messageOut = nullptr);
    static int repairBrokenModRegistries(QString* summaryOut = nullptr);
    static QVector<ModConflictIssue> analyzeModConflicts();
    static bool restartStartMenuHost();

    static QStringList categories();
    static QVector<ModCategoryDef> loadModCategories();
    static void saveModCategories(const QVector<ModCategoryDef>& cats);
    static void resetModCategoriesToDefault();
    static QString modCategoryOverride(const QString& modId);
    static void setModCategoryOverride(const QString& modId, const QString& categoryName);
    static QVector<SystemModItem> loadMods();
    static bool setModEnabled(SystemModItem& mod, bool enable, QString* errorOut = nullptr);
    static bool setModFieldValue(SystemModItem& mod, const QString& fieldKey, const QString& newValue, QString* errorOut = nullptr);
    static bool setModFullState(SystemModItem& mod, bool enabled, QString* errorOut = nullptr);
    static bool saveAndApplyMod(SystemModItem& mod, bool restartExplorerIfNeeded = false, QString* messageOut = nullptr);
    static void setModFavorite(SystemModItem& mod, bool favorite);
};
