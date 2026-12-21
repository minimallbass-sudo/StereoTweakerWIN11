#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <QHash>
#include <QSet>
#include <QByteArray>

struct WhChoiceOption {
    QString value; // Точное значение, которое записывается в реестр Windhawk
    QString label; // Понятная подпись для выпадающего списка
};

struct WhParsedSetting {
    QString key;                       // Полный ключ реестра, напр. "theme" или "TimeStyle.FontWeight"
    QString displayName;               // $name из YAML (или key)
    QString displayNameRu;             // Переведённое название (оффлайн-глоссарий / если уже RU)
    QString description;               // $description из YAML
    QString type;                      // "bool", "int", "choice", "string"
    QString defaultValue;              // Значение по умолчанию из YAML
    QString currentValue;              // Живое значение из реестра (или defaultValue)
    int minInt = -10000;
    int maxInt = 10000;
    QVector<WhChoiceOption> options;   // Для type == "choice" (выпадающий список)
};

struct WhParsedModInfo {
    bool foundSource = false;
    bool isLocalSource = false;
    QString sourceFilePath;
    QString modId;
    QString name;
    QString description;
    QString version;
    QString author;
    QString homepage;
    QString github;
    QStringList includes;
    QString readmeMarkdown;
    QVector<WhParsedSetting> settings;
};

class WindhawkSourceParser {
public:
    static QString modsSourceDirectory();
    static QString findSourceFile(const QString& modId, bool* isLocalOut = nullptr);
    static QStringList listAllDownloadedModIds();

    static WhParsedModInfo parseMod(const QString& modId);
    static WhParsedModInfo parseSourceFile(const QString& filePath);

    static QString markdownToDarkHtml(const QString& md,
                                      const QHash<QString, QString>& loadedImageSrcMap = {},
                                      const QSet<QString>& failedImageUrls = {});
    static QString quickTranslateLabelToRu(const QString& englishLabel);

    // Поддержка скриншотов в Readme (в т.ч. i.imgur.com / GitHub)
    static QString normalizeImageUrl(const QString& rawUrl);
    static QStringList extractImageUrls(const QString& md);
    static QString imageCacheDirectory();
    static QString imageCachePathForUrl(const QString& normalizedUrl);
    static QByteArray loadCachedImage(const QString& url);
    static QByteArray downloadImageBytes(const QString& url,
                                         int* httpStatusOut = nullptr,
                                         QString* errorOut = nullptr);
    static QByteArray loadOrDownloadImage(const QString& url,
                                          bool forceRefresh = false,
                                          int* httpStatusOut = nullptr,
                                          QString* errorOut = nullptr);

    // Читает живые значения из HKLM\SOFTWARE\Windhawk\Engine\Mods\<modId>\Settings и накладывает на parsed.settings
    static void applyLiveRegistryValues(const QString& modId, QVector<WhParsedSetting>& settings);

    // Прямая запись конкретного реального ключа Windhawk в реестр + SettingsChangeTime
    static bool writeLiveRegistrySetting(const QString& modId,
                                         const QString& key,
                                         const QString& type,
                                         const QString& rawValue,
                                         QString* errorOut = nullptr);
};
