#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <QIcon>
#include <QPixmap>

struct RecommendedAppItem {
    QString id;
    QString title;
    QString description;
    QString category;     // "Геймер", "Художник", "Монтажёр", "Разработчик", "Офис / Утилиты", "ИИ / Нейросети", "Защита / Партнёры"
    QString wingetId;     // пусто для партнёрских/веб-карточек
    QString defaultUrl;   // официальный сайт (можно заменить партнёрской ссылкой в настройках)
    QString erid;         // токен маркировки рекламы ОРД (38-ФЗ РФ)
    QString advertiser;   // наименование рекламодателя (38-ФЗ РФ)
    bool isPartner = false;
    bool isCommercial = false;
    bool isRemote = false;
    bool isDeleted = false; // скрыто/удалено через админку или promos.json
    bool isBuiltin = false; // базовая встроенная карточка
};

class RecommendedSoftware {
public:
    static QStringList categories();
    static QVector<RecommendedAppItem> builtinCatalog();
    static QVector<RecommendedAppItem> catalog();
    // Полный список для админки (включая скрытые/удалённые встроенные карточки)
    static QVector<RecommendedAppItem> adminAllItems();

    static QString effectiveUrl(const RecommendedAppItem& item);
    static void setCustomPartnerUrl(const QString& itemId, const QString& url, const QString& erid = QString());
    static QString partnerErid(const QString& itemId);

    // Удалённый фид promos.json (работает через WinHTTP, с локальным кэшем)
    static QString remoteFeedUrl();
    static void setRemoteFeedUrl(const QString& url);
    static QString promosCachePath();
    static QString lastSyncInfo();
    static bool syncRemotePromos(QString* messageOut = nullptr);
    static QVector<RecommendedAppItem> loadCachedRemotePromos();

    // Локальная админка (защищённая паролем владельца)
    static QString adminOverridesPath();
    static QVector<RecommendedAppItem> loadAdminOverrides();
    static bool saveAdminOverrides(const QVector<RecommendedAppItem>& overrides);
    static bool upsertAdminItem(const RecommendedAppItem& item);
    static bool deleteOrHideAdminItem(const QString& itemId);
    static bool restoreAdminItem(const QString& itemId);
    static bool resetAllAdminOverrides();
    static QByteArray exportPromosJson(bool includeAllActive = false);
    static bool importPromosJson(const QByteArray& raw, QString* messageOut = nullptr);

    // Пароль / PIN админки (хранится как SHA-256)
    static bool hasAdminPassword();
    static bool verifyAdminPassword(const QString& password);
    static void setAdminPassword(const QString& password);

    // Красивые крупные иконки приложений (реальные иконки с сайта производителя / кэш + Apple-сквиркл фолбэк)
    static QString iconCacheDir();
    static QPixmap loadCachedSitePixmap(const RecommendedAppItem& item, int size = 64);
    static bool fetchSiteIconToCache(const RecommendedAppItem& item);
    static QPixmap makeAppPixmap(const RecommendedAppItem& item, int size = 64);
    static QIcon makeAppIcon(const RecommendedAppItem& item, int size = 64);

    static bool installViaWinget(const RecommendedAppItem& item, QString* outputOut = nullptr, bool interactive = true);
    static bool downloadAndLaunchInstaller(const RecommendedAppItem& item, QString* outputOut = nullptr);
};
