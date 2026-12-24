#include "RecommendedSoftware.h"
#include <windows.h>
#include <winhttp.h>
#include <QProcess>
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QFont>
#include <QUrl>
#include <QImage>
#include <QFileInfo>
#include <QStandardPaths>

namespace {
    QByteArray winHttpGetUrl(const QString& fullUrl, bool* okOut = nullptr, int* statusOut = nullptr) {
        if (okOut) *okOut = false;
        if (statusOut) *statusOut = 0;

        QString trimmed = fullUrl.trimmed();
        if (trimmed.isEmpty()) return {};

        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t hostBuf[256]{};
        wchar_t pathBuf[2048]{};
        uc.lpszHostName = hostBuf;
        uc.dwHostNameLength = 256;
        uc.lpszUrlPath = pathBuf;
        uc.dwUrlPathLength = 2048;

        std::wstring wUrl = trimmed.toStdWString();
        if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc)) {
            return {};
        }

        HINTERNET hSession = WinHttpOpen(L"StereoTweakerPromos/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) return {};
        WinHttpSetTimeouts(hSession, 4000, 4000, 8000, 8000);

        HINTERNET hConnect = WinHttpConnect(hSession, hostBuf, uc.nPort, 0);
        if (!hConnect) {
            WinHttpCloseHandle(hSession);
            return {};
        }

        DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", pathBuf, nullptr,
                                                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!hRequest) {
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return {};
        }

        DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));

        QByteArray data;
        if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                               WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(hRequest, nullptr)) {
            DWORD statusCode = 0, sz = sizeof(statusCode);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &sz, WINHTTP_NO_HEADER_INDEX);
            if (statusOut) *statusOut = static_cast<int>(statusCode);

            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                if (data.size() > 2 * 1024 * 1024) break; // лимит 2 МБ
                QByteArray chunk(static_cast<int>(avail), '\0');
                DWORD readBytes = 0;
                if (WinHttpReadData(hRequest, chunk.data(), avail, &readBytes) && readBytes > 0) {
                    data.append(chunk.constData(), static_cast<int>(readBytes));
                } else {
                    break;
                }
            }
            if (okOut && statusCode >= 200 && statusCode < 300) {
                *okOut = true;
            }
        }

        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return data;
    }

    QVector<RecommendedAppItem> parsePromosJson(const QByteArray& raw, bool* validJsonOut = nullptr, bool markRemote = true) {
        if (validJsonOut) *validJsonOut = false;
        QJsonParseError err{};
        QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError || !doc.isArray()) {
            return {};
        }
        if (validJsonOut) *validJsonOut = true;

        QVector<RecommendedAppItem> out;
        const QJsonArray arr = doc.array();
        for (const QJsonValue& val : arr) {
            if (!val.isObject()) continue;
            QJsonObject o = val.toObject();

            const bool deleted = o.value("deleted").toBool(false) || !o.value("enabled").toBool(true);
            QString id = o.value("id").toString().trimmed();
            QString title = o.value("title").toString().trimmed();
            QString url = o.value("url").toString().trimmed();

            if (deleted) {
                if (id.isEmpty()) continue;
                RecommendedAppItem delItem;
                delItem.id = id;
                delItem.title = title;
                delItem.isDeleted = true;
                delItem.isRemote = markRemote;
                out.append(delItem);
                continue;
            }

            if (title.isEmpty()) continue;
            if (!url.isEmpty() && !url.startsWith("https://", Qt::CaseInsensitive) && !url.startsWith("http://", Qt::CaseInsensitive)) {
                url.clear();
            }

            RecommendedAppItem item;
            item.id = id.isEmpty() ? ("custom_" + QString::number(out.size() + 1)) : id;
            item.title = title;
            item.description = o.value("description").toString().trimmed();
            item.category = o.value("category").toString("Офис / Утилиты").trimmed();
            item.wingetId = o.value("wingetId").toString().trimmed();
            item.defaultUrl = url;
            item.erid = o.value("erid").toString().trimmed();
            item.advertiser = o.value("advertiser").toString().trimmed();
            item.isPartner = o.value("isPartner").toBool(item.wingetId.isEmpty() && !item.erid.isEmpty());
            item.isCommercial = o.value("isCommercial").toBool(item.isPartner);
            item.isRemote = markRemote;
            item.isDeleted = false;
            out.append(item);
        }
        return out;
    }

    QJsonObject itemToJson(const RecommendedAppItem& item) {
        QJsonObject o;
        o["id"] = item.id;
        o["title"] = item.title;
        o["description"] = item.description;
        o["category"] = item.category;
        o["wingetId"] = item.wingetId;
        o["url"] = item.defaultUrl;
        o["erid"] = item.erid;
        o["advertiser"] = item.advertiser;
        o["isPartner"] = item.isPartner;
        o["isCommercial"] = item.isCommercial;
        o["enabled"] = !item.isDeleted;
        if (item.isDeleted) {
            o["deleted"] = true;
        }
        return o;
    }

    QString sha256Hex(const QString& input) {
        const QByteArray salted = ("StereoTweakerAdminSalt_v1::" + input).toUtf8();
        return QString::fromLatin1(QCryptographicHash::hash(salted, QCryptographicHash::Sha256).toHex());
    }

    struct BrandStyle {
        QColor c1;
        QColor c2;
        QString label;
        QString glyph; // Segoe Fluent Icons glyph (optional)
    };

    BrandStyle brandStyleFor(const RecommendedAppItem& item) {
        const QString id = item.id.toLower();
        const QString t = item.title.toLower();
        if (id == "steam" || t.contains("steam")) return {QColor("#1B2838"), QColor("#2A475E"), "ST", "\uE7FC"};
        if (id == "discord" || t.contains("discord")) return {QColor("#5865F2"), QColor("#404EED"), "DC", "\uE8BD"};
        if (id == "hwinfo" || t.contains("hwinfo")) return {QColor("#0F6CBD"), QColor("#0B4F8C"), "HW", "\uE9D9"};
        if (id == "afterburner" || t.contains("afterburner")) return {QColor("#D92B2B"), QColor("#7A1212"), "MSI", "\uEC4A"};
        if (id == "obs" || t.contains("obs")) return {QColor("#242933"), QColor("#0F131A"), "OBS", "\uE714"};

        if (id == "krita" || t.contains("krita")) return {QColor("#FF4FA3"), QColor("#5A6BFF"), "Kr", "\uE790"};
        if (id == "blender" || t.contains("blender")) return {QColor("#F5792A"), QColor("#265787"), "3D", "\uF158"};
        if (id == "gimp" || t.contains("gimp")) return {QColor("#6E5C4F"), QColor("#3A312B"), "GIMP", "\uE790"};
        if (id == "inkscape" || t.contains("inkscape")) return {QColor("#2D3436"), QColor("#000000"), "SVG", "\uEE56"};
        if (id == "pureref" || t.contains("pureref")) return {QColor("#3E4451"), QColor("#21252B"), "PR", "\uEB9F"};

        if (id == "capcut" || t.contains("capcut")) return {QColor("#1F242D"), QColor("#090B0E"), "CC", "\uE714"};
        if (id == "davinci" || t.contains("davinci")) return {QColor("#00A8E8"), QColor("#FF595E"), "DR", "\uE714"};
        if (id == "handbrake" || t.contains("handbrake")) return {QColor("#F39C12"), QColor("#C0392B"), "HB", "\uE8B2"};
        if (id == "audacity" || t.contains("audacity")) return {QColor("#0066CC"), QColor("#FF9900"), "Au", "\uE8D6"};
        if (id == "vlc" || t.contains("vlc")) return {QColor("#FF8800"), QColor("#CC4400"), "VLC", "\uE768"};
        if (id == "ffmpeg" || t.contains("ffmpeg")) return {QColor("#007808"), QColor("#004D05"), "FF", "\uE756"};

        if (id == "vscode" || t.contains("visual studio")) return {QColor("#007ACC"), QColor("#005A9E"), "VS", "\uE943"};
        if (id == "git" || t.contains("git")) return {QColor("#F05032"), QColor("#B32D14"), "Git", "\uE943"};
        if (id == "notepadpp" || t.contains("notepad")) return {QColor("#78C257"), QColor("#3F7D20"), "N++", "\uE70F"};
        if (id == "python" || t.contains("python")) return {QColor("#3776AB"), QColor("#FFD43B"), "Py", "\uE943"};
        if (id == "everything" || t.contains("everything")) return {QColor("#E67E22"), QColor("#B95800"), "Ev", "\uE721"};

        if (id == "lmstudio" || t.contains("lm studio")) return {QColor("#7C4DFF"), QColor("#4A148C"), "LM", "\uE99A"};
        if (id == "ollama" || t.contains("ollama")) return {QColor("#2B303A"), QColor("#111419"), "OL", "\uE99A"};
        if (id == "comfyui" || t.contains("comfy")) return {QColor("#00B4D8"), QColor("#0077B6"), "UI", "\uE9D9"};
        if (id == "locally_uncensored" || t.contains("uncensored")) return {QColor("#8E2DE2"), QColor("#4A00E0"), "LU", "\uE99A"};
        if (id == "govori" || t.contains("говори")) return {QColor("#00C9A7"), QColor("#007EA7"), "ГВ", "\uE720"};
        if (id == "google_gemini" || t.contains("gemini")) return {QColor("#4285F4"), QColor("#9B72CB"), "✦", ""};

        if (id == "windhawk" || t.contains("windhawk")) return {QColor("#F2A900"), QColor("#A65E00"), "WH", "\uE771"};
        if (id == "caramba_classic" || t.contains("caramba")) return {QColor("#FF6B35"), QColor("#C83E0B"), "CS", "\uE765"};
        if (id == "chrome" || t.contains("chrome")) return {QColor("#4285F4"), QColor("#34A853"), "Ch", "\uE774"};
        if (id == "google_search" || t.contains("google поиск")) return {QColor("#4285F4"), QColor("#EA4335"), "G", "\uE721"};
        if (id == "yandex_disk" || t.contains("яндекс")) return {QColor("#FFCC00"), QColor("#3B82F6"), "ЯД", "\uE753"};
        if (id == "google_drive" || t.contains("google диск")) return {QColor("#0F9D58"), QColor("#4285F4"), "GD", "\uE753"};
        if (id == "7zip" || t.contains("7-zip")) return {QColor("#2C3E50"), QColor("#1A252F"), "7z", "\uF012"};
        if (id == "sharex" || t.contains("sharex")) return {QColor("#00A4EF"), QColor("#005A8C"), "SX", "\uE722"};
        if (id == "libreoffice" || t.contains("libreoffice")) return {QColor("#18A303"), QColor("#0D6100"), "LO", "\uE8A5"};
        if (id == "telegram" || t.contains("telegram")) return {QColor("#2AABEE"), QColor("#229ED9"), "TG", "\uE724"};
        if (id == "qbittorrent" || t.contains("qbittorrent")) return {QColor("#2F67BA"), QColor("#1D437A"), "qB", "\uE896"};

        if (id.contains("kaspersky") || t.contains("kaspersky")) return {QColor("#00A88E"), QColor("#006D5C"), "K", "\uEA18"};
        if (id.contains("pro32") || t.contains("pro32")) return {QColor("#0072CE"), QColor("#003E7E"), "32", "\uEA18"};
        if (id.contains("drweb") || t.contains("dr.web")) return {QColor("#69B32D"), QColor("#3C7A0E"), "Dr", "\uEA18"};
        if (id.contains("allsoft") || t.contains("allsoft")) return {QColor("#E53935"), QColor("#9A1B19"), "AS", "\uE7BF"};
        if (id.contains("timeweb") || t.contains("timeweb")) return {QColor("#2962FF"), QColor("#0039CB"), "TW", "\uE753"};
        if (id.contains("market") || id.contains("ssd")) return {QColor("#FFBE0B"), QColor("#FB5607"), "★", "\uE7BF"};

        // По категории
        if (item.isPartner) return {QColor("#D4A017"), QColor("#8A5A00"), item.title.left(2).toUpper(), "\uEB52"};
        if (item.category == "Геймер") return {QColor("#6C5CE7"), QColor("#341F97"), item.title.left(2).toUpper(), "\uE7FC"};
        if (item.category == "Художник") return {QColor("#E84393"), QColor("#6C5CE7"), item.title.left(2).toUpper(), "\uE790"};
        if (item.category == "Монтажёр") return {QColor("#FF7675"), QColor("#D63031"), item.title.left(2).toUpper(), "\uE714"};
        if (item.category == "Разработчик") return {QColor("#0984E3"), QColor("#0652DD"), item.title.left(2).toUpper(), "\uE943"};
        if (item.category == "ИИ / Нейросети") return {QColor("#00CEC9"), QColor("#6C5CE7"), item.title.left(2).toUpper(), "\uE99A"};
        return {QColor("#38BDF8"), QColor("#0284C7"), item.title.left(2).toUpper(), "\uE71D"};
    }
}

QStringList RecommendedSoftware::categories() {
    return {
        "Все категории",
        "Геймер",
        "Художник",
        "Монтажёр",
        "Разработчик",
        "Офис / Утилиты",
        "ИИ / Нейросети",
        "Защита / Партнёры"
    };
}

QString RecommendedSoftware::promosCachePath() {
    QString base = qEnvironmentVariable("ProgramData");
    if (base.isEmpty()) base = "C:\\ProgramData";
    QString dir = base + "\\StereoTweaker";
    QDir().mkpath(dir);
    return QDir::toNativeSeparators(dir + "\\promos_cache.json");
}

QString RecommendedSoftware::adminOverridesPath() {
    QString base = qEnvironmentVariable("ProgramData");
    if (base.isEmpty()) base = "C:\\ProgramData";
    QString dir = base + "\\StereoTweaker";
    QDir().mkpath(dir);
    return QDir::toNativeSeparators(dir + "\\admin_catalog_overrides.json");
}

QString RecommendedSoftware::remoteFeedUrl() {
    QSettings st("StereoTipLab", "StereoTweaker");
    const QString saved = st.value("RemotePromos/FeedUrl").toString().trimmed();
    if (!saved.isEmpty()) return saved;
    return QStringLiteral("https://minimallbass-sudo.github.io/StereoTweakerWIN11/promos.json");
}

void RecommendedSoftware::setRemoteFeedUrl(const QString& url) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("RemotePromos/FeedUrl", url.trimmed());
    st.sync();
}

QString RecommendedSoftware::lastSyncInfo() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("RemotePromos/LastSync").toString();
}

QVector<RecommendedAppItem> RecommendedSoftware::loadCachedRemotePromos() {
    QFile f(promosCachePath());
    if (!f.open(QIODevice::ReadOnly)) return {};
    QByteArray raw = f.readAll();
    f.close();
    return parsePromosJson(raw, nullptr, true);
}

QVector<RecommendedAppItem> RecommendedSoftware::loadAdminOverrides() {
    QFile f(adminOverridesPath());
    if (!f.open(QIODevice::ReadOnly)) return {};
    QByteArray raw = f.readAll();
    f.close();
    return parsePromosJson(raw, nullptr, false);
}

bool RecommendedSoftware::saveAdminOverrides(const QVector<RecommendedAppItem>& overrides) {
    QJsonArray arr;
    for (const auto& it : overrides) {
        arr.append(itemToJson(it));
    }
    QFile f(adminOverridesPath());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Indented));
    f.close();
    return true;
}

bool RecommendedSoftware::upsertAdminItem(const RecommendedAppItem& item) {
    if (item.id.trimmed().isEmpty() || item.title.trimmed().isEmpty()) return false;
    QVector<RecommendedAppItem> overrides = loadAdminOverrides();
    RecommendedAppItem clean = item;
    clean.id = clean.id.trimmed();
    clean.title = clean.title.trimmed();
    clean.isDeleted = false;
    bool updated = false;
    for (auto& existing : overrides) {
        if (existing.id == clean.id) {
            existing = clean;
            updated = true;
            break;
        }
    }
    if (!updated) overrides.prepend(clean);
    return saveAdminOverrides(overrides);
}

bool RecommendedSoftware::deleteOrHideAdminItem(const QString& itemId) {
    const QString cleanId = itemId.trimmed();
    if (cleanId.isEmpty()) return false;

    bool isBuiltinId = false;
    for (const auto& b : builtinCatalog()) {
        if (b.id == cleanId) { isBuiltinId = true; break; }
    }

    QVector<RecommendedAppItem> overrides = loadAdminOverrides();
    bool found = false;
    for (int i = 0; i < overrides.size(); ++i) {
        if (overrides[i].id == cleanId) {
            if (isBuiltinId) {
                overrides[i].isDeleted = true;
            } else {
                overrides.removeAt(i);
            }
            found = true;
            break;
        }
    }
    if (!found && isBuiltinId) {
        RecommendedAppItem tomb;
        tomb.id = cleanId;
        tomb.isDeleted = true;
        overrides.append(tomb);
    }
    return saveAdminOverrides(overrides);
}

bool RecommendedSoftware::restoreAdminItem(const QString& itemId) {
    const QString cleanId = itemId.trimmed();
    if (cleanId.isEmpty()) return false;
    QVector<RecommendedAppItem> overrides = loadAdminOverrides();
    for (int i = overrides.size() - 1; i >= 0; --i) {
        if (overrides[i].id == cleanId && overrides[i].isDeleted) {
            overrides.removeAt(i);
        }
    }
    return saveAdminOverrides(overrides);
}

bool RecommendedSoftware::resetAllAdminOverrides() {
    QFile f(adminOverridesPath());
    if (!f.exists()) return true;
    return f.remove();
}

QByteArray RecommendedSoftware::exportPromosJson(bool includeAllActive) {
    QJsonArray arr;
    if (includeAllActive) {
        const auto all = adminAllItems();
        for (const auto& it : all) {
            arr.append(itemToJson(it));
        }
    } else {
        const auto ov = loadAdminOverrides();
        for (const auto& it : ov) {
            arr.append(itemToJson(it));
        }
    }
    return QJsonDocument(arr).toJson(QJsonDocument::Indented);
}

bool RecommendedSoftware::importPromosJson(const QByteArray& raw, QString* messageOut) {
    bool valid = false;
    const auto parsed = parsePromosJson(raw, &valid, false);
    if (!valid) {
        if (messageOut) *messageOut = "Файл не является корректным JSON-массивом promos.json.";
        return false;
    }
    if (!saveAdminOverrides(parsed)) {
        if (messageOut) *messageOut = "Не удалось сохранить изменения в ProgramData\\StereoTweaker.";
        return false;
    }
    if (messageOut) *messageOut = QString("Импортировано записей в админку: %1.").arg(parsed.size());
    return true;
}

bool RecommendedSoftware::hasAdminPassword() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return !st.value("AdminPanel/PasswordHash").toString().isEmpty();
}

bool RecommendedSoftware::verifyAdminPassword(const QString& password) {
    QSettings st("StereoTipLab", "StereoTweaker");
    const QString stored = st.value("AdminPanel/PasswordHash").toString();
    if (stored.isEmpty()) return false;
    return stored == sha256Hex(password);
}

void RecommendedSoftware::setAdminPassword(const QString& password) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("AdminPanel/PasswordHash", sha256Hex(password));
    st.sync();
}

bool RecommendedSoftware::syncRemotePromos(QString* messageOut) {
    QString url = remoteFeedUrl();
    if (url.isEmpty()) {
        if (messageOut) *messageOut = "URL удалённого фида promos.json не задан. Настройте его через «Админка».";
        return false;
    }
    if (!url.startsWith("https://", Qt::CaseInsensitive) && !url.startsWith("http://", Qt::CaseInsensitive)) {
        if (messageOut) *messageOut = "URL должен начинаться с https:// или http://";
        return false;
    }

    bool ok = false;
    int status = 0;
    QByteArray raw = winHttpGetUrl(url, &ok, &status);
    if (!ok || raw.isEmpty()) {
        if (messageOut) *messageOut = QString("Не удалось загрузить фид (HTTP %1). Используется локальный кэш.").arg(status);
        return false;
    }

    bool valid = false;
    QVector<RecommendedAppItem> parsed = parsePromosJson(raw, &valid, true);
    if (!valid) {
        if (messageOut) *messageOut = "Ответ сервера не является корректным JSON-массивом promos.json.";
        return false;
    }

    QFile f(promosCachePath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(raw);
        f.close();
    }

    QSettings st("StereoTipLab", "StereoTweaker");
    QString ts = QDateTime::currentDateTime().toString("dd.MM.yyyy HH:mm");
    st.setValue("RemotePromos/LastSync", QString("%1 (%2 шт.)").arg(ts).arg(parsed.size()));
    st.sync();

    if (messageOut) {
        *messageOut = QString("Фид обновлён (%1): загружено записей — %2.").arg(ts).arg(parsed.size());
    }
    return true;
}

QVector<RecommendedAppItem> RecommendedSoftware::builtinCatalog() {
    QVector<RecommendedAppItem> items = {
        // Геймер
        {"steam", "Steam", "Крупнейшая игровая платформа и библиотека игр", "Геймер", "Valve.Steam", "https://store.steampowered.com/", "", "", false, false, false, false, true},
        {"discord", "Discord", "Голосовые и текстовые чаты для командных игр", "Геймер", "Discord.Discord", "https://discord.com/", "", "", false, false, false, false, true},
        {"hwinfo", "HWiNFO64", "Точный мониторинг температур CPU/GPU, напряжений и частот", "Геймер", "REALiX.HWiNFO", "https://www.hwinfo.com/", "", "", false, false, false, false, true},
        {"afterburner", "MSI Afterburner", "Разгон видеокарты, управление кулерами и оверлей FPS", "Геймер", "Guru3D.Afterburner", "https://www.msi.com/Landing/afterburner", "", "", false, false, false, false, true},
        {"obs", "OBS Studio", "Запись геймплея и стриминг без потери качества", "Геймер", "OBSProject.OBSStudio", "https://obsproject.com/", "", "", false, false, false, false, true},

        // Художник / 2D–3D
        {"krita", "Krita", "Мощный бесплатный редактор для цифровой живописи и иллюстраций", "Художник", "KDE.Krita", "https://krita.org/", "", "", false, false, false, false, true},
        {"blender", "Blender", "3D-моделирование, скульпт, анимация и рендер (бесплатно)", "Художник", "BlenderFoundation.Blender", "https://www.blender.org/", "", "", false, false, false, false, true},
        {"gimp", "GIMP", "Свободный растровый редактор (альтернатива Photoshop)", "Художник", "GIMP.GIMP", "https://www.gimp.org/", "", "", false, false, false, false, true},
        {"inkscape", "Inkscape", "Векторная графика SVG (альтернатива Illustrator)", "Художник", "Inkscape.Inkscape", "https://inkscape.org/", "", "", false, false, false, false, true},
        {"pureref", "PureRef", "Удобная доска референсов поверх всех окон", "Художник", "IdyllicPixel.PureRef", "https://www.pureref.com/", "", "", false, false, false, false, true},

        // Монтажёр / Видео и аудио
        {"capcut", "CapCut", "Популярный удобный видеоредактор с эффектами, субтитрами и шаблонами", "Монтажёр", "ByteDance.CapCut", "https://www.capcut.com/", "", "", false, false, false, false, true},
        {"davinci", "DaVinci Resolve", "Профессиональный монтаж, цветокоррекция и звук", "Монтажёр", "BlackmagicDesign.DaVinciResolve", "https://www.blackmagicdesign.com/products/davinciresolve", "", "", false, false, false, false, true},
        {"handbrake", "HandBrake", "Быстрая конвертация и сжатие видео без потери качества", "Монтажёр", "HandBrake.HandBrake", "https://handbrake.fr/", "", "", false, false, false, false, true},
        {"audacity", "Audacity", "Запись и редактирование звука, шумоподавление", "Монтажёр", "Audacity.Audacity", "https://www.audacityteam.org/", "", "", false, false, false, false, true},
        {"vlc", "VLC Media Player", "Всеядный видео- и аудиоплеер с кодеками", "Монтажёр", "VideoLAN.VLC", "https://www.videolan.org/", "", "", false, false, false, false, true},
        {"ffmpeg", "FFmpeg", "Консольный движок обработки видео и аудио для профи", "Монтажёр", "Gyan.FFmpeg", "https://ffmpeg.org/", "", "", false, false, false, false, true},

        // Разработчик / IT
        {"vscode", "Visual Studio Code", "Лёгкий и мощный редактор кода с расширениями", "Разработчик", "Microsoft.VisualStudioCode", "https://code.visualstudio.com/", "", "", false, false, false, false, true},
        {"git", "Git for Windows", "Система контроля версий Git + Git Bash", "Разработчик", "Git.Git", "https://git-scm.com/", "", "", false, false, false, false, true},
        {"notepadpp", "Notepad++", "Быстрый редактор текста, логов и конфигов", "Разработчик", "Notepad++.Notepad++", "https://notepad-plus-plus.org/", "", "", false, false, false, false, true},
        {"python", "Python 3.12", "Популярный язык для скриптов, ИИ и автоматизации", "Разработчик", "Python.Python.3.12", "https://www.python.org/", "", "", false, false, false, false, true},
        {"everything", "Everything", "Мгновенный поиск файлов по всем дискам", "Разработчик", "voidtools.Everything", "https://www.voidtools.com/", "", "", false, false, false, false, true},

        // ИИ / Нейросети
        {"lmstudio", "LM Studio", "Удобная локальная среда запуска LLM-моделей (.gguf) для ПК", "ИИ / Нейросети", "ElementLabs.LMStudio", "https://lmstudio.ai/", "", "", false, false, false, false, true},
        {"ollama", "Ollama", "Быстрый локальный сервер для запуска открытых нейросетей (Llama, Qwen и др.)", "ИИ / Нейросети", "Ollama.Ollama", "https://ollama.com/", "", "", false, false, false, false, true},
        {"comfyui", "ComfyUI Desktop", "Нодовый графический интерфейс для генерации изображений и видео (SD/Flux)", "ИИ / Нейросети", "Comfy.ComfyUI-Desktop", "https://www.comfy.org/", "", "", false, false, false, false, true},
        {"locally_uncensored", "Locally Uncensored", "Десктоп-клиент для локального запуска открытых моделей без облака (GitHub)", "ИИ / Нейросети", "", "https://github.com/PurpleDoubleD/locally-uncensored/releases", "", "", false, false, false, false, true},
        {"govori", "Говори (GigaAM v3)", "Офлайн-диктовка речи в текст для Windows на базе GigaAM v3 (Ctrl+Space, пунктуация, словарь и автозамена)", "ИИ / Нейросети", "", "https://hb-ai.ru/govori/", "", "", false, false, false, false, true},
        {"google_gemini", "Google Gemini", "Официальный ИИ-помощник Google Gemini (чат, анализ, код, картинки)", "ИИ / Нейросети", "", "https://gemini.google.com/", "", "", false, false, false, false, true},

        // Офис / Утилиты / Облака / Поиск
        {"windhawk", "Windhawk", "Бесплатный движок модов и кастомизации Windows 11 (обязателен для XAML-стайлеров)", "Офис / Утилиты", "RamenSoftware.Windhawk", "https://windhawk.net/", "", "", false, false, false, false, true},
        {"caramba_classic", "Caramba Switcher Classic", "Умный автопереключатель раскладки клавиатуры (создатель Punto Switcher)", "Офис / Утилиты", "SergeyMoskalev.CarambaSwitcher", "https://caramba-switcher.com/", "", "", false, false, false, false, true},
        {"chrome", "Google Chrome", "Популярный быстрый браузер с синхронизацией и расширениями", "Офис / Утилиты", "Google.Chrome", "https://www.google.com/chrome/", "", "", false, false, false, false, true},
        {"google_search", "Google Поиск", "Быстрый переход к поиску Google в браузере", "Офис / Утилиты", "", "https://www.google.com/", "", "", false, false, false, false, true},
        {"yandex_disk", "Яндекс.Диск", "Российское облачное хранилище файлов с синхронизацией папок", "Офис / Утилиты", "Yandex.Disk", "https://disk.yandex.ru/", "", "", false, false, false, false, true},
        {"google_drive", "Google Диск (Drive)", "Облачное хранилище Google с интеграцией в Проводник Windows", "Офис / Утилиты", "Google.GoogleDrive", "https://www.google.com/drive/download/", "", "", false, false, false, false, true},
        {"7zip", "7-Zip", "Лёгкий и быстрый архиватор (ZIP, RAR, 7z)", "Офис / Утилиты", "7zip.7zip", "https://www.7-zip.org/", "", "", false, false, false, false, true},
        {"sharex", "ShareX", "Продвинутые скриншоты, запись GIF и аннотации", "Офис / Утилиты", "ShareX.ShareX", "https://getsharex.com/", "", "", false, false, false, false, true},
        {"libreoffice", "LibreOffice", "Бесплатный офисный пакет (Writer, Calc, Impress)", "Офис / Утилиты", "TheDocumentFoundation.LibreOffice", "https://www.libreoffice.org/", "", "", false, false, false, false, true},
        {"telegram", "Telegram Desktop", "Быстрый мессенджер с облачной синхронизацией", "Офис / Утилиты", "Telegram.TelegramDesktop", "https://desktop.telegram.org/", "", "", false, false, false, false, true},
        {"qbittorrent", "qBittorrent", "Лёгкий торрент-клиент без рекламы", "Офис / Утилиты", "qBittorrent.qBittorrent", "https://www.qbittorrent.org/", "", "", false, false, false, false, true},

        // Встроенные партнёрские карточки РФ
        {"partner_kaspersky", "Kaspersky Standard / Plus", "Надёжный антивирус и защита платежей для РФ (CPA через Admitad / Pampadu)", "Защита / Партнёры", "", "https://www.kaspersky.ru/", "", "", true, true, false, false, true},
        {"partner_pro32", "PRO32 Total Security", "Антивирусная защита и удалённая поддержка для ПК в РФ", "Защита / Партнёры", "", "https://pro32.com/", "", "", true, true, false, false, true},
        {"partner_drweb", "Dr.Web Security Space", "Российский антивирус и веб-защита (partners.drweb.com)", "Защита / Партнёры", "", "https://www.drweb.ru/", "", "", true, true, false, false, true},
        {"partner_allsoft", "Allsoft — Лицензионное ПО", "Официальный магазин лицензий для Windows в РФ", "Защита / Партнёры", "", "https://allsoft.ru/", "", "", true, true, false, false, true},
        {"partner_timeweb", "Timeweb Cloud (VDS / Облако)", "Облачные серверы и хостинг с оплатой в рублях", "Защита / Партнёры", "", "https://timeweb.cloud/", "", "", true, true, false, false, true},
        {"partner_market", "SSD / ОЗУ / Периферия (Маркетплейсы)", "Подборка комплектующих для апгрейда ПК (Яндекс Маркет / Ozon / Ситилинк)", "Защита / Партнёры", "", "https://market.yandex.ru/", "", "", true, true, false, false, true}
    };
    return items;
}

QVector<RecommendedAppItem> RecommendedSoftware::adminAllItems() {
    QVector<RecommendedAppItem> items = builtinCatalog();

    auto applyLayer = [&items](const QVector<RecommendedAppItem>& layer) {
        for (const auto& r : layer) {
            bool found = false;
            for (auto& existing : items) {
                if (existing.id == r.id) {
                    if (r.isDeleted) {
                        existing.isDeleted = true;
                    } else {
                        const bool wasBuiltin = existing.isBuiltin;
                        existing = r;
                        existing.isBuiltin = wasBuiltin;
                    }
                    found = true;
                    break;
                }
            }
            if (!found && !r.isDeleted) {
                items.prepend(r);
            }
        }
    };

    // Сначала удалённый фид promos.json, затем локальные правки админки
    applyLayer(loadCachedRemotePromos());
    applyLayer(loadAdminOverrides());
    return items;
}

QVector<RecommendedAppItem> RecommendedSoftware::catalog() {
    QVector<RecommendedAppItem> all = adminAllItems();
    QVector<RecommendedAppItem> active;
    active.reserve(all.size());
    for (const auto& it : all) {
        if (!it.isDeleted) active.append(it);
    }
    return active;
}

QString RecommendedSoftware::effectiveUrl(const RecommendedAppItem& item) {
    QSettings st("StereoTipLab", "StereoTweaker");
    QString custom = st.value("PartnerLinks/" + item.id).toString().trimmed();
    return custom.isEmpty() ? item.defaultUrl : custom;
}

void RecommendedSoftware::setCustomPartnerUrl(const QString& itemId, const QString& url, const QString& erid) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("PartnerLinks/" + itemId, url.trimmed());
    st.setValue("PartnerErid/" + itemId, erid.trimmed());
    st.sync();
}

QString RecommendedSoftware::partnerErid(const QString& itemId) {
    QSettings st("StereoTipLab", "StereoTweaker");
    QString saved = st.value("PartnerErid/" + itemId).toString().trimmed();
    if (!saved.isEmpty()) return saved;
    const auto ov = loadAdminOverrides();
    for (const auto& r : ov) {
        if (r.id == itemId && !r.erid.isEmpty()) return r.erid;
    }
    const auto remote = loadCachedRemotePromos();
    for (const auto& r : remote) {
        if (r.id == itemId && !r.erid.isEmpty()) return r.erid;
    }
    return QString();
}

QString RecommendedSoftware::iconCacheDir() {
    QString base = qEnvironmentVariable("ProgramData");
    if (base.isEmpty()) base = "C:\\ProgramData";
    QString dir = base + "\\StereoTweaker\\icon_cache";
    QDir().mkpath(dir);
    return QDir::toNativeSeparators(dir);
}

QPixmap RecommendedSoftware::loadCachedSitePixmap(const RecommendedAppItem& item, int size) {
    const QString path = iconCacheDir() + "\\" + item.id + ".png";
    if (!QFileInfo::exists(path)) return {};
    QImage img(path);
    if (img.isNull() || img.width() < 16 || img.height() < 16) return {};

    const int s = qMax(24, size);
    const int hi = s * 2;
    QPixmap pm(hi, hi);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const qreal m = hi * 0.04;
    const QRectF r(m, m, hi - m * 2.0, hi - m * 2.0);
    const qreal radius = hi * 0.24;

    // Стеклянная Apple-подложка под реальную иконку сайта
    QPainterPath bg;
    bg.addRoundedRect(r, radius, radius);
    QLinearGradient grad(r.topLeft(), r.bottomRight());
    grad.setColorAt(0.0, QColor(36, 46, 62, 235));
    grad.setColorAt(1.0, QColor(18, 24, 34, 245));
    p.fillPath(bg, grad);

    p.save();
    p.setClipPath(bg);
    const qreal pad = hi * 0.14;
    QRectF imgRect = r.adjusted(pad, pad, -pad, -pad);
    QPixmap scaled = QPixmap::fromImage(img).scaled(imgRect.size().toSize(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QPointF topLeft(imgRect.center().x() - scaled.width() * 0.5, imgRect.center().y() - scaled.height() * 0.5);
    p.drawPixmap(topLeft, scaled);
    p.restore();

    p.setPen(QPen(QColor(255, 255, 255, 76), hi * 0.024));
    p.drawPath(bg);

    if (item.isPartner) {
        const qreal dot = hi * 0.18;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#FCE100"));
        p.drawEllipse(QRectF(r.right() - dot - hi * 0.07, r.top() + hi * 0.07, dot, dot));
    }
    p.end();
    return pm.scaled(s, s, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

bool RecommendedSoftware::fetchSiteIconToCache(const RecommendedAppItem& item) {
    const QString path = iconCacheDir() + "\\" + item.id + ".png";
    if (QFileInfo::exists(path) && QFileInfo(path).size() > 128) return true;

    const QUrl u(effectiveUrl(item));
    const QString host = u.host().trimmed();
    if (host.isEmpty()) return false;

    const QStringList candidates = {
        QString("https://www.google.com/s2/favicons?domain=%1&sz=128").arg(host),
        QString("https://icons.duckduckgo.com/ip3/%1.ico").arg(host),
        QString("https://%1/favicon.ico").arg(host)
    };
    for (const QString& iconUrl : candidates) {
        bool ok = false;
        int status = 0;
        QByteArray data = winHttpGetUrl(iconUrl, &ok, &status);
        if (!ok || data.size() < 128) continue;
        QImage img;
        if (img.loadFromData(data) && img.width() >= 16 && img.height() >= 16) {
            return img.save(path, "PNG");
        }
    }
    return false;
}

QPixmap RecommendedSoftware::makeAppPixmap(const RecommendedAppItem& item, int size) {
    QPixmap cached = loadCachedSitePixmap(item, size);
    if (!cached.isNull()) return cached;

    const int s = qMax(24, size);
    const int hi = s * 2;
    QPixmap pm(hi, hi);
    pm.fill(Qt::transparent);

    const BrandStyle bs = brandStyleFor(item);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const qreal m = hi * 0.04;
    const QRectF r(m, m, hi - m * 2.0, hi - m * 2.0);
    const qreal radius = hi * 0.24;

    // Градиентная Apple-сквиркл подложка
    QPainterPath bg;
    bg.addRoundedRect(r, radius, radius);
    QLinearGradient grad(r.topLeft(), r.bottomRight());
    grad.setColorAt(0.0, bs.c1);
    grad.setColorAt(1.0, bs.c2);
    p.fillPath(bg, grad);

    // Стеклянный блик сверху
    QLinearGradient sheen(r.topLeft(), QPointF(r.left(), r.top() + r.height() * 0.55));
    sheen.setColorAt(0.0, QColor(255, 255, 255, 68));
    sheen.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.fillPath(bg, sheen);

    // Тонкая рамка
    p.setPen(QPen(QColor(255, 255, 255, 72), hi * 0.025));
    p.drawPath(bg);

    // Центр: иконка Segoe Fluent + крупная монограмма или чистый символ
    if (!bs.glyph.isEmpty() && hi >= 80) {
        // Небольшой знак сверху + чёткая подпись снизу
        QFont gf("Segoe Fluent Icons");
        gf.setPixelSize(int(hi * 0.34));
        p.setFont(gf);
        p.setPen(QColor(255, 255, 255, 235));
        p.drawText(QRectF(r.left(), r.top() + r.height() * 0.12, r.width(), r.height() * 0.44),
                   Qt::AlignCenter, bs.glyph);

        QFont tf("Segoe UI Variable");
        tf.setBold(true);
        tf.setPixelSize(int(hi * (bs.label.size() >= 3 ? 0.20 : 0.24)));
        p.setFont(tf);
        p.setPen(QColor(255, 255, 255, 245));
        p.drawText(QRectF(r.left(), r.top() + r.height() * 0.54, r.width(), r.height() * 0.34),
                   Qt::AlignCenter, bs.label);
    } else {
        QFont tf("Segoe UI Variable");
        tf.setBold(true);
        tf.setPixelSize(int(hi * (bs.label.size() >= 3 ? 0.28 : 0.40)));
        p.setFont(tf);
        p.setPen(QColor(255, 255, 255, 248));
        p.drawText(r, Qt::AlignCenter, bs.label);
    }

    // Золотой маркер партнёрки в правом верхнем углу
    if (item.isPartner) {
        const qreal dot = hi * 0.18;
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#FCE100"));
        p.drawEllipse(QRectF(r.right() - dot - hi * 0.07, r.top() + hi * 0.07, dot, dot));
    }

    p.end();
    return pm.scaled(s, s, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

QIcon RecommendedSoftware::makeAppIcon(const RecommendedAppItem& item, int size) {
    return QIcon(makeAppPixmap(item, size));
}

bool RecommendedSoftware::installViaWinget(const RecommendedAppItem& item, QString* outputOut, bool interactive) {
    if (item.wingetId.isEmpty()) {
        if (outputOut) *outputOut = "Для этой карточки используется загрузка с сайта.";
        return false;
    }
    QProcess p;
    const QString modeFlag = interactive ? "--interactive" : "--silent";
    p.start("powershell.exe", {
        "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command",
        QString("winget install --id %1 --exact --accept-source-agreements --accept-package-agreements %2").arg(item.wingetId, modeFlag)
    });
    if (!p.waitForFinished(600000)) {
        p.kill();
        if (outputOut) *outputOut = "Превышено время ожидания установки через winget.";
        return false;
    }
    bool ok = (p.exitCode() == 0);
    if (outputOut) {
        *outputOut = ok
            ? QString("«%1» успешно установлен.").arg(item.title)
            : QString("winget завершился с кодом %1 при установке «%2».").arg(p.exitCode()).arg(item.title);
    }
    return ok;
}

bool RecommendedSoftware::downloadAndLaunchInstaller(const RecommendedAppItem& item, QString* outputOut) {
    const QString url = effectiveUrl(item);
    if (url.isEmpty()) {
        if (outputOut) *outputOut = "Не указана ссылка для загрузки.";
        return false;
    }
    const bool isDirectBinary = url.endsWith(".exe", Qt::CaseInsensitive)
                             || url.endsWith(".msi", Qt::CaseInsensitive)
                             || url.contains(".exe?", Qt::CaseInsensitive)
                             || url.contains(".msi?", Qt::CaseInsensitive);
    if (!isDirectBinary) {
        if (outputOut) *outputOut = "Прямая ссылка на установщик не задана.";
        return false;
    }

    bool ok = false;
    int status = 0;
    QByteArray data = winHttpGetUrl(url, &ok, &status);
    if (!ok || data.size() < 4096) {
        if (outputOut) *outputOut = QString("Не удалось скачать установщик «%1» (HTTP %2).").arg(item.title).arg(status);
        return false;
    }

    QString tmpDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/StereoTweakerInstallers";
    QDir().mkpath(tmpDir);
    const QString ext = url.contains(".msi", Qt::CaseInsensitive) ? ".msi" : ".exe";
    const QString localPath = QDir::toNativeSeparators(tmpDir + "/" + item.id + "_setup" + ext);
    QFile f(localPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (outputOut) *outputOut = "Не удалось сохранить временный установщик.";
        return false;
    }
    f.write(data);
    f.close();

    QProcess proc;
    if (ext == ".msi") {
        proc.start("msiexec.exe", {"/i", localPath});
    } else {
        proc.start(localPath, {});
    }
    if (!proc.waitForStarted(15000)) {
        if (outputOut) *outputOut = "Не удалось запустить установщик: " + localPath;
        return false;
    }
    proc.waitForFinished(600000);
    if (outputOut) *outputOut = QString("Установщик «%1» завершил работу.").arg(item.title);
    return true;
}
