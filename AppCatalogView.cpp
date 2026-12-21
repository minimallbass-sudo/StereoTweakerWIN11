#include "AppCatalogView.h"
#include "AiAssistant.h"
#include <windows.h>
#include <winhttp.h>
#include <QApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QEnterEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QUrl>
#include <QDesktopServices>
#include <QDir>
#include <algorithm>
#include <thread>

namespace {
    QByteArray wikiHttpGet(const QString& fullUrl, int timeoutMs = 6000) {
        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t hostBuf[256]{};
        wchar_t pathBuf[2048]{};
        wchar_t extraBuf[1024]{};
        uc.lpszHostName = hostBuf;
        uc.dwHostNameLength = 256;
        uc.lpszUrlPath = pathBuf;
        uc.dwUrlPathLength = 2048;
        uc.lpszExtraInfo = extraBuf;
        uc.dwExtraInfoLength = 1024;

        std::wstring wUrl = fullUrl.toStdWString();
        if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc)) return {};

        HINTERNET hSession = WinHttpOpen(L"StereoTweakerAppInfo/1.0 (https://github.com)",
                                         WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) return {};
        WinHttpSetTimeouts(hSession, 3000, 4000, timeoutMs, timeoutMs);
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
        DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
        tls |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
        WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof(tls));
#endif
        HINTERNET hConnect = WinHttpConnect(hSession, hostBuf, uc.nPort, 0);
        if (!hConnect) { WinHttpCloseHandle(hSession); return {}; }

        std::wstring fullPath = pathBuf;
        if (uc.dwExtraInfoLength > 0) fullPath += extraBuf;
        DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", fullPath.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!hReq) { WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession); return {}; }

        DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

        QByteArray data;
        if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(hReq, nullptr)) {
            DWORD code = 0, sz = sizeof(code);
            WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
            if (code >= 200 && code < 300) {
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                    if (data.size() > 256 * 1024) break;
                    QByteArray chunk(static_cast<int>(avail), '\0');
                    DWORD readBytes = 0;
                    if (WinHttpReadData(hReq, chunk.data(), avail, &readBytes) && readBytes > 0) {
                        data.append(chunk.constData(), static_cast<int>(readBytes));
                    } else break;
                }
            }
        }
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return data;
    }

    QString queryWikipediaExtract(const QString& lang, const QString& query) {
        const QString enc = QString::fromLatin1(QUrl::toPercentEncoding(query));
        // 1. Сначала находим точное название статьи через opensearch
        QString searchUrl = QString("https://%1.wikipedia.org/w/api.php?action=opensearch&limit=1&format=json&search=%2").arg(lang, enc);
        QByteArray sRaw = wikiHttpGet(searchUrl, 5000);
        QString pageTitle = query;
        if (!sRaw.isEmpty()) {
            QJsonDocument sd = QJsonDocument::fromJson(sRaw);
            if (sd.isArray() && sd.array().size() >= 2 && sd.array()[1].isArray()) {
                auto arr = sd.array()[1].toArray();
                if (!arr.isEmpty()) pageTitle = arr[0].toString().trimmed();
            }
        }
        if (pageTitle.isEmpty()) return {};

        QString titleEnc = QString::fromLatin1(QUrl::toPercentEncoding(pageTitle.replace(' ', '_')));
        QString sumUrl = QString("https://%1.wikipedia.org/api/rest_v1/page/summary/%2").arg(lang, titleEnc);
        QByteArray raw = wikiHttpGet(sumUrl, 5500);
        if (raw.isEmpty()) return {};
        QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (!doc.isObject()) return {};
        QJsonObject obj = doc.object();
        QString type = obj["type"].toString();
        if (type == "disambiguation") return {};
        QString extract = obj["extract"].toString().trimmed();
        if (extract.size() > 520) extract = extract.left(517) + "…";
        return extract;
    }

    QString stripVersionNoise(QString s) {
        s = s.trimmed();
        // Убираем скобки с версиями/разрядностью: (x64), (64-bit), (x86), (1.2.3)
        static const QRegularExpression parenRe(R"(\s*\([^)]*(?:x64|x86|64-bit|32-bit|arm64|v?\d+\.\d+|en-us|ru-ru|multi)[^)]*\))",
                                                QRegularExpression::CaseInsensitiveOption);
        s.remove(parenRe);
        static const QRegularExpression trailVerRe(R"(\s+(?:v?\d+(?:\.\d+)+[a-z0-9\-]*|x64|x86|amd64|arm64|win64|win32|redistributable|runtime|package|desktop|client)$)",
                                                   QRegularExpression::CaseInsensitiveOption);
        for (int k = 0; k < 3; ++k) s.remove(trailVerRe);
        return s.simplified();
    }

    QString safetyColorHex(AppSafetyLevel lvl) {
        switch (lvl) {
            case AppSafetyLevel::SystemCritical:  return "#FF8A96";
            case AppSafetyLevel::UnusedCandidate: return "#FCE100";
            default:                              return "#6CCB5F";
        }
    }

    QString safetyBgRgba(AppSafetyLevel lvl) {
        switch (lvl) {
            case AppSafetyLevel::SystemCritical:  return "rgba(255, 110, 125, 0.18)";
            case AppSafetyLevel::UnusedCandidate: return "rgba(252, 225, 0, 0.14)";
            default:                              return "rgba(108, 203, 95, 0.14)";
        }
    }

    class AppTileCard : public QFrame {
    public:
        std::function<void()> onClick;
        std::function<void()> onDoubleClick;
        std::function<void(const QPoint&)> onHoverEnter;
        std::function<void()> onHoverLeave;

        explicit AppTileCard(QWidget* parent = nullptr) : QFrame(parent) {
            setCursor(Qt::PointingHandCursor);
        }

    protected:
        void mousePressEvent(QMouseEvent* e) override {
            if (e->button() == Qt::LeftButton && onClick) onClick();
            QFrame::mousePressEvent(e);
        }
        void mouseDoubleClickEvent(QMouseEvent* e) override {
            if (e->button() == Qt::LeftButton && onDoubleClick) onDoubleClick();
            QFrame::mouseDoubleClickEvent(e);
        }
        void enterEvent(QEnterEvent* e) override {
            if (onHoverEnter) onHoverEnter(e->globalPosition().toPoint());
            QFrame::enterEvent(e);
        }
        void leaveEvent(QEvent* e) override {
            if (onHoverLeave) onHoverLeave();
            QFrame::leaveEvent(e);
        }
    };
}

// ============================================================
// AppCatalogHelper — группировка, автоанализ, онлайн-описания API
// ============================================================
QString AppCatalogHelper::computeGroupKey(const InstalledProgram& app, QString* cleanTitleOut) {
    QString raw = app.displayName.trimmed();
    QString low = raw.toLower();

    struct FamilyRule { const char* match; const char* key; const char* title; };
    static const FamilyRule rules[] = {
        {"winrt intellisense",                 "grp_winrt_intellisense", "WinRT Intellisense (комплект SDK)"},
        {"windows software development kit",   "grp_windows_sdk",        "Windows Software Development Kit (SDK)"},
        {"windows sdk",                        "grp_windows_sdk",        "Windows Software Development Kit (SDK)"},
        {"kits configuration installer",       "grp_windows_sdk",        "Windows Software Development Kit (SDK)"},
        {"windows desktop extension sdk",      "grp_windows_sdk",        "Windows Software Development Kit (SDK)"},
        {"windows mobile extension sdk",       "grp_windows_sdk",        "Windows Software Development Kit (SDK)"},
        {"windows iot extension sdk",          "grp_windows_sdk",        "Windows Software Development Kit (SDK)"},
        {"windows team extension sdk",         "grp_windows_sdk",        "Windows Software Development Kit (SDK)"},
        {"windows app certification kit",      "grp_windows_sdk",        "Windows Software Development Kit (SDK)"},
        {"microsoft visual c++",               "grp_vcredist",           "Microsoft Visual C++ Redistributable"},
        {"visual c++ ",                        "grp_vcredist",           "Microsoft Visual C++ Redistributable"},
        {"microsoft .net",                     "grp_dotnet",             "Microsoft .NET (Runtime / SDK)"},
        {"microsoft asp.net",                  "grp_dotnet",             "Microsoft .NET (Runtime / SDK)"},
        {"microsoft windows desktop runtime",  "grp_dotnet",             "Microsoft .NET (Runtime / SDK)"},
        {"microsoft visual studio",            "grp_visualstudio",       "Microsoft Visual Studio (компоненты)"},
        {"vs_minshell",                        "grp_visualstudio",       "Microsoft Visual Studio (компоненты)"},
        {"vs_core",                            "grp_visualstudio",       "Microsoft Visual Studio (компоненты)"},
        {"vs_community",                       "grp_visualstudio",       "Microsoft Visual Studio (компоненты)"},
        {"python 3.",                          "grp_python",             "Python (версии и компоненты)"},
        {"python launcher",                    "grp_python",             "Python (версии и компоненты)"},
        {"nvidia ",                            "grp_nvidia",             "NVIDIA (драйверы и компоненты)"},
        {"amd ",                               "grp_amd",                "AMD (драйверы и ПО)"},
        {"intel(r) ",                          "grp_intel",              "Intel (драйверы и компоненты)"},
        {"realtek",                            "grp_realtek",            "Realtek (аудио / сеть)"},
        {"microsoft edge",                     "grp_edge",               "Microsoft Edge / WebView2"},
        {"universal crt",                      "grp_ucrt",               "Universal CRT (Windows SDK)"},
        {"msvc v",                             "grp_msvc",               "MSVC Build Tools"},
        {"qt ",                                "grp_qt",                 "Qt Framework (версии и компоненты)"}
    };

    for (const auto& rule : rules) {
        if (low.contains(rule.match)) {
            if (cleanTitleOut) *cleanTitleOut = QString::fromUtf8(rule.title);
            return QString::fromLatin1(rule.key);
        }
    }

    QString stripped = stripVersionNoise(raw);
    if (cleanTitleOut) *cleanTitleOut = stripped.isEmpty() ? raw : stripped;
    // Группируем по первым словам (если название длинное и повторяется через тире/пробел)
    QString keyBase = stripped.toLower();
    keyBase.remove(QRegularExpression(R"([^a-zа-я0-9]+)"));
    if (keyBase.size() >= 18) keyBase = keyBase.left(18);
    return keyBase.isEmpty() ? low : ("app_" + keyBase);
}

AppSafetyReport AppCatalogHelper::analyzeSafety(const InstalledProgram& app) {
    const QString s = (app.displayName + " " + app.publisher).toLower();
    const bool isCritical =
        s.contains("visual c++") || s.contains("redistributable") || s.contains("windows sdk") ||
        s.contains("winrt intellisense") || s.contains("universal crt") || s.contains(".net runtime") ||
        s.contains("windows desktop runtime") || s.contains("directx") || s.contains("webview2") ||
        s.contains("vulkan runtime") || s.contains("physx") || s.contains("openal") ||
        s.contains("graphics driver") || s.contains("geforce") || s.contains("realtek") ||
        s.contains("chipset") || s.contains("audio driver") || s.contains("bluetooth") ||
        s.contains("wi-fi driver") || s.contains("amd software") || s.contains("intel(r) management") ||
        s.contains("microsoft c++") || s.contains("windows installer");

    if (isCritical) {
        return {
            AppSafetyLevel::SystemCritical,
            "Не удалять",
            "Критичный системный компонент, драйвер или библиотека (нужны играм и программам)."
        };
    }

    const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
    const qint64 daysAgo = (app.lastUsedEpoch > 0) ? ((nowSec - app.lastUsedEpoch) / 86400) : 9999;
    if (daysAgo >= 90 && app.launchCount <= 1) {
        return {
            AppSafetyLevel::UnusedCandidate,
            "Редко исп.",
            app.lastUsedEpoch == 0
                ? "Запуски не зафиксированы — вероятно, программа давно не используется."
                : QString("Последний запуск был %1 дн. назад — кандидат на удаление.").arg(daysAgo)
        };
    }

    return {
        AppSafetyLevel::Safe,
        "Безопасно",
        "Обычное пользовательское приложение — при необходимости можно безопасно удалить."
    };
}

QVector<InstalledAppGroup> AppCatalogHelper::buildGroups(const QVector<InstalledProgram>& allApps,
                                                         const QVector<int>& filteredIndices,
                                                         bool enableGrouping) {
    QVector<InstalledAppGroup> out;
    if (!enableGrouping) {
        for (int idx : filteredIndices) {
            if (idx < 0 || idx >= allApps.size()) continue;
            const auto& p = allApps[idx];
            InstalledAppGroup g;
            g.groupKey = QString("single_%1").arg(idx);
            g.displayTitle = p.displayName;
            g.publisher = p.publisher;
            g.memberIndices.append(idx);
            g.safety = analyzeSafety(p);
            g.maxLaunchCount = p.launchCount;
            g.newestLastUsed = p.lastUsedEpoch;
            out.append(g);
        }
        return out;
    }

    QHash<QString, int> keyToPos;
    for (int idx : filteredIndices) {
        if (idx < 0 || idx >= allApps.size()) continue;
        const auto& p = allApps[idx];
        QString cleanTitle;
        QString key = computeGroupKey(p, &cleanTitle);
        if (!keyToPos.contains(key)) {
            InstalledAppGroup g;
            g.groupKey = key;
            g.displayTitle = cleanTitle;
            g.publisher = p.publisher;
            g.memberIndices.append(idx);
            g.safety = analyzeSafety(p);
            g.maxLaunchCount = p.launchCount;
            g.newestLastUsed = p.lastUsedEpoch;
            keyToPos.insert(key, out.size());
            out.append(g);
        } else {
            auto& g = out[keyToPos.value(key)];
            g.memberIndices.append(idx);
            if (p.launchCount > g.maxLaunchCount) g.maxLaunchCount = p.launchCount;
            if (p.lastUsedEpoch > g.newestLastUsed) g.newestLastUsed = p.lastUsedEpoch;
            auto s = analyzeSafety(p);
            if (s.level == AppSafetyLevel::SystemCritical) g.safety = s;
        }
    }

    // Если в группе осталась 1 программа — показываем её полное оригинальное название
    for (auto& g : out) {
        if (g.memberIndices.size() == 1) {
            g.displayTitle = allApps[g.memberIndices.first()].displayName;
        }
    }
    return out;
}

QString AppCatalogHelper::fetchOnlineDescriptionRu(const QString& appName, const QString& publisher, bool* fromInternetOut) {
    if (fromInternetOut) *fromInternetOut = false;
    QString query = stripVersionNoise(appName);
    if (query.isEmpty()) query = appName.trimmed();
    if (query.isEmpty()) return "Описание отсутствует.";

    const QString cacheKey = QString::fromLatin1(QCryptographicHash::hash(query.toLower().toUtf8(), QCryptographicHash::Sha1).toHex());
    QSettings st("StereoTipLab", "StereoTweaker");
    st.beginGroup("AppDescCache");
    QString cached = st.value(cacheKey).toString();
    st.endGroup();
    if (!cached.isEmpty()) {
        if (fromInternetOut) *fromInternetOut = true;
        return cached;
    }

    // 1. Русская Википедия API (прямое официальное JSON-описание на русском!)
    QString ruDesc = queryWikipediaExtract("ru", query);
    if (ruDesc.isEmpty() && !publisher.trimmed().isEmpty() && !query.contains(publisher, Qt::CaseInsensitive)) {
        ruDesc = queryWikipediaExtract("ru", query + " " + publisher);
    }
    if (!ruDesc.isEmpty()) {
        st.beginGroup("AppDescCache");
        st.setValue(cacheKey, ruDesc);
        st.endGroup();
        if (fromInternetOut) *fromInternetOut = true;
        return ruDesc;
    }

    // 2. Английская Википедия API + автоперевод на русский через AiAssistant!
    QString enDesc = queryWikipediaExtract("en", query);
    if (!enDesc.isEmpty()) {
        bool ok = false;
        QString translated = AiAssistant::translateTextToRu(enDesc, &ok);
        QString finalDesc = (ok && !translated.isEmpty()) ? translated : enDesc;
        st.beginGroup("AppDescCache");
        st.setValue(cacheKey, finalDesc);
        st.endGroup();
        if (fromInternetOut) *fromInternetOut = true;
        return finalDesc;
    }

    // 3. Понятная локальная сводка, если статьи нет в Википедии или нет сети
    QString fallback = QString("Приложение «%1»").arg(appName);
    if (!publisher.trimmed().isEmpty()) fallback += QString(" от издателя %1").arg(publisher.trimmed());
    fallback += ". Подробное онлайн-описание не найдено в Wikipedia API.";
    return fallback;
}

// ============================================================
// AppHoverCardWidget — плавная Apple-карточка описания при наведении
// ============================================================
AppHoverCardWidget::AppHoverCardWidget(QWidget* parent)
    : QWidget(parent, Qt::Window | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFixedWidth(360);
    m_reqId = std::make_shared<std::atomic_uint64_t>(0);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(18, 16, 18, 16);
    outer->setSpacing(6);

    auto* top = new QHBoxLayout();
    top->setSpacing(10);
    m_iconLbl = new QLabel(this);
    m_iconLbl->setFixedSize(44, 44);
    m_iconLbl->setAlignment(Qt::AlignCenter);
    m_iconLbl->setStyleSheet("background: rgba(255,255,255,0.06); border-radius: 10px;");

    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    m_titleLbl = new QLabel(this);
    m_titleLbl->setWordWrap(true);
    m_titleLbl->setStyleSheet("color: #FFFFFF; font-size: 13px; font-weight: 700; background: transparent;");
    m_metaLbl = new QLabel(this);
    m_metaLbl->setStyleSheet("color: rgba(255,255,255,0.62); font-size: 10.5px; background: transparent;");
    titleCol->addWidget(m_titleLbl);
    titleCol->addWidget(m_metaLbl);

    top->addWidget(m_iconLbl);
    top->addLayout(titleCol, 1);
    outer->addLayout(top);

    m_safetyLbl = new QLabel(this);
    m_safetyLbl->setWordWrap(true);
    m_safetyLbl->setStyleSheet("border-radius: 6px; padding: 4px 8px; font-size: 11px;");
    outer->addWidget(m_safetyLbl);

    m_descLbl = new QLabel(this);
    m_descLbl->setWordWrap(true);
    m_descLbl->setStyleSheet("color: #E8EEF7; font-size: 11.5px; background: transparent;");
    outer->addWidget(m_descLbl);

    m_sourceLbl = new QLabel(this);
    m_sourceLbl->setStyleSheet("color: rgba(255,255,255,0.45); font-size: 9.8px; background: transparent;");
    outer->addWidget(m_sourceLbl);

    m_anim = new QPropertyAnimation(this, "visualOpacity", this);
    m_anim->setDuration(150);
    m_anim->setEasingCurve(QEasingCurve::OutCubic);
}

void AppHoverCardWidget::setVisualOpacity(qreal v) {
    m_visualOpacity = qBound(0.0, v, 1.0);
    update();
}

QRect AppHoverCardWidget::clampToScreen(const QPoint& anchor, const QSize& sz) const {
    QScreen* scr = QGuiApplication::screenAt(anchor);
    if (!scr) scr = QGuiApplication::primaryScreen();
    QRect avail = scr ? scr->availableGeometry() : QRect(0, 0, 1920, 1080);

    int x = anchor.x() + 18;
    int y = anchor.y() + 18;
    if (x + sz.width() > avail.right() - 10) x = anchor.x() - sz.width() - 14;
    if (y + sz.height() > avail.bottom() - 10) y = anchor.y() - sz.height() - 14;
    if (x < avail.left() + 8) x = avail.left() + 8;
    if (y < avail.top() + 8) y = avail.top() + 8;
    return QRect(x, y, sz.width(), sz.height());
}

void AppHoverCardWidget::showForProgram(const InstalledProgram& app,
                                        const AppSafetyReport& safety,
                                        int groupCount,
                                        const QPoint& globalAnchor) {
    m_iconLbl->setPixmap(AppUninstaller::iconForProgram(app).pixmap(36, 36));
    m_titleLbl->setText(groupCount > 1 ? QString("%1  (%2 шт.)").arg(app.displayName).arg(groupCount) : app.displayName);

    QStringList meta;
    if (!app.publisher.isEmpty()) meta << app.publisher;
    if (!app.version.isEmpty()) meta << ("v" + app.version);
    if (!app.lastUsedLabel.isEmpty()) meta << app.lastUsedLabel;
    m_metaLbl->setText(meta.join("  •  "));

    m_safetyLbl->setText(QString("<b>%1:</b> %2").arg(safety.badgeText, safety.reasonRu));
    m_safetyLbl->setStyleSheet(QString("background: %1; color: %2; border: 1px solid %2; border-radius: 6px; padding: 4px 8px; font-size: 11px;")
                                   .arg(safetyBgRgba(safety.level), safetyColorHex(safety.level)));

    m_descLbl->setText("⏳ Подгружаем подробное описание из интернета…");
    m_sourceLbl->setText("Источник: Wikipedia API / кэш");

    adjustSize();
    QRect g = clampToScreen(globalAnchor, sizeHint().expandedTo(QSize(360, 150)));
    setGeometry(g);

    disconnect(m_anim, &QPropertyAnimation::finished, this, nullptr);
    m_anim->stop();
    m_visualOpacity = 0.08;
    show();
    HWND hwnd = reinterpret_cast<HWND>(winId());
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    SetWindowPos(hwnd, HWND_TOPMOST, g.x(), g.y(), g.width(), g.height(),
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    m_anim->setStartValue(0.08);
    m_anim->setEndValue(1.0);
    m_anim->start();

    const uint64_t req = ++(*m_reqId);
    auto counter = m_reqId;
    QPointer<AppHoverCardWidget> selfPtr = this;
    const QString nameCopy = app.displayName;
    const QString pubCopy = app.publisher;

    std::thread([selfPtr, counter, req, nameCopy, pubCopy, globalAnchor]() {
        bool online = false;
        QString desc = AppCatalogHelper::fetchOnlineDescriptionRu(nameCopy, pubCopy, &online);
        if (counter->load() != req) return;
        QMetaObject::invokeMethod(qApp, [selfPtr, counter, req, desc, online, globalAnchor]() {
            if (!selfPtr || counter->load() != req || !selfPtr->isVisible()) return;
            selfPtr->m_descLbl->setText(desc);
            selfPtr->m_sourceLbl->setText(online ? "Источник: Wikipedia API (сохранено в кэш)" : "Локальная сводка");
            selfPtr->adjustSize();
            selfPtr->setGeometry(selfPtr->clampToScreen(globalAnchor, selfPtr->sizeHint()));
        }, Qt::QueuedConnection);
    }).detach();
}

void AppHoverCardWidget::hideSmoothly() {
    ++(*m_reqId);
    if (!isVisible()) return;
    disconnect(m_anim, &QPropertyAnimation::finished, this, nullptr);
    m_anim->stop();
    connect(m_anim, &QPropertyAnimation::finished, this, [this]() {
        if (m_visualOpacity <= 0.05) hide();
    });
    m_anim->setStartValue(m_visualOpacity);
    m_anim->setEndValue(0.0);
    m_anim->start();
}

void AppHoverCardWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setOpacity(m_visualOpacity);

    const QRectF body = rect().adjusted(8, 7, -8, -9);
    for (int i = 3; i >= 1; --i) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 20 + (4 - i) * 10));
        p.drawRoundedRect(body.adjusted(-i * 1.4, -i * 0.9, i * 1.4, i * 1.8), 16 + i, 16 + i);
    }
    p.setBrush(QColor(22, 27, 38, 240));
    p.setPen(QPen(QColor(255, 255, 255, 48), 1.1));
    p.drawRoundedRect(body, 15, 15);
}

// ============================================================
// AppCatalogWidget — Apple-style Tiles / Grid / Compact + Grouping
// ============================================================
AppCatalogWidget::AppCatalogWidget(QWidget* parent) : QWidget(parent) {
    auto* vl = new QVBoxLayout(this);
    vl->setContentsMargins(0, 0, 0, 0);
    vl->setSpacing(6);

    m_crumbBar = new QWidget(this);
    auto* cbl = new QHBoxLayout(m_crumbBar);
    cbl->setContentsMargins(2, 0, 2, 0);
    cbl->setSpacing(8);
    m_backBtn = new QPushButton("← Назад ко всем группам", m_crumbBar);
    m_backBtn->setCursor(Qt::PointingHandCursor);
    m_backBtn->setStyleSheet(
        "QPushButton { background: rgba(96,205,255,0.18); color: #60CDFF; "
        "border: 1px solid rgba(96,205,255,0.40); border-radius: 7px; padding: 4px 10px; font-size: 11.5px; font-weight: 600; }"
    );
    m_crumbLbl = new QLabel(m_crumbBar);
    m_crumbLbl->setStyleSheet("color: #FFFFFF; font-size: 12.5px; font-weight: 600;");
    cbl->addWidget(m_backBtn);
    cbl->addWidget(m_crumbLbl, 1);
    m_crumbBar->setVisible(false);
    vl->addWidget(m_crumbBar);

    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setStyleSheet("QScrollArea { background: rgba(255,255,255,0.03); border: 1px solid rgba(255,255,255,0.10); border-radius: 12px; }");
    m_gridHost = new QWidget(m_scroll);
    m_gridHost->setStyleSheet("background: transparent;");
    m_grid = new QGridLayout(m_gridHost);
    m_grid->setContentsMargins(12, 12, 12, 12);
    m_grid->setSpacing(10);
    m_scroll->setWidget(m_gridHost);
    vl->addWidget(m_scroll, 1);

    m_hoverCard = new AppHoverCardWidget();
    m_hoverDelayTimer = new QTimer(this);
    m_hoverDelayTimer->setSingleShot(true);
    m_hoverDelayTimer->setInterval(420);
    connect(m_hoverDelayTimer, &QTimer::timeout, this, [this]() {
        if (m_pendingHoverIdx < 0 || m_pendingHoverIdx >= m_allApps.size()) return;
        const auto& app = m_allApps[m_pendingHoverIdx];
        m_hoverCard->showForProgram(app, AppCatalogHelper::analyzeSafety(app), m_pendingHoverGroupCount, m_pendingHoverPos);
    });

    connect(m_backBtn, &QPushButton::clicked, this, [this]() {
        m_openGroupKey.clear();
        m_openGroupTitle.clear();
        cancelHover();
        rebuildLayout();
    });
}

AppCatalogWidget::~AppCatalogWidget() {
    cancelHover();
    if (m_hoverCard) m_hoverCard->deleteLater();
}

void AppCatalogWidget::setPrograms(const QVector<InstalledProgram>& allApps,
                                   const QVector<int>& filteredIndices,
                                   const QSet<int>& queuedIndices,
                                   AppViewMode mode,
                                   bool groupingEnabled) {
    m_allApps = allApps;
    m_filteredIndices = filteredIndices;
    m_queuedIndices = queuedIndices;
    m_mode = mode;
    m_groupingEnabled = groupingEnabled;
    if (!m_groupingEnabled) m_openGroupKey.clear();
    m_groups = AppCatalogHelper::buildGroups(m_allApps, m_filteredIndices, m_groupingEnabled);
    rebuildLayout();
}

void AppCatalogWidget::scheduleHover(int appIdx, int groupCount, const QPoint& globalPos) {
    if (m_hoverCard && m_hoverCard->isVisible() &&
        m_pendingHoverIdx == appIdx && m_pendingHoverGroupCount == groupCount) {
        return; // не перезапускаем анимацию для той же карточки — исключает мерцание
    }
    m_pendingHoverIdx = appIdx;
    m_pendingHoverGroupCount = groupCount;
    m_pendingHoverPos = globalPos;
    m_hoverDelayTimer->start();
}

void AppCatalogWidget::cancelHover() {
    if (m_hoverDelayTimer) m_hoverDelayTimer->stop();
    if (m_hoverCard) m_hoverCard->hideSmoothly();
}

void AppCatalogWidget::showHoverForIndex(int appIdx, const QPoint& globalPos) {
    if (appIdx < 0 || appIdx >= m_allApps.size()) return;
    scheduleHover(appIdx, 1, globalPos);
}

void AppCatalogWidget::hideHoverCard() {
    cancelHover();
}

void AppCatalogWidget::rebuildLayout() {
    while (QLayoutItem* item = m_grid->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }

    const bool insideGroup = !m_openGroupKey.isEmpty();
    QVector<InstalledAppGroup> displayItems;
    if (insideGroup) {
        for (const auto& g : m_groups) {
            if (g.groupKey == m_openGroupKey) {
                for (int idx : g.memberIndices) {
                    InstalledAppGroup sg;
                    sg.groupKey = QString("single_%1").arg(idx);
                    sg.displayTitle = m_allApps[idx].displayName;
                    sg.publisher = m_allApps[idx].publisher;
                    sg.memberIndices.append(idx);
                    sg.safety = AppCatalogHelper::analyzeSafety(m_allApps[idx]);
                    displayItems.append(sg);
                }
                break;
            }
        }
        m_crumbLbl->setText(QString("Группа: %1 (%2 шт.)").arg(m_openGroupTitle).arg(displayItems.size()));
        m_crumbBar->setVisible(true);
    } else {
        displayItems = m_groups;
        m_crumbBar->setVisible(false);
    }

    const int cols = (m_mode == AppViewMode::Grid) ? 5
                   : (m_mode == AppViewMode::Tiles) ? 3
                   : 1;

    for (int i = 0; i < displayItems.size(); ++i) {
        const auto& g = displayItems[i];
        const int firstIdx = g.memberIndices.first();
        const auto& app = m_allApps[firstIdx];
        const bool isQueued = m_queuedIndices.contains(firstIdx);
        const bool isSelected = (m_selectedProgramIdx == firstIdx);
        const bool isMulti = g.isMultiGroup() && !insideGroup;

        auto* card = new AppTileCard(m_gridHost);
        const QString borderCol = isSelected ? "rgba(96,205,255,0.85)"
                                : (isQueued ? "rgba(108,203,95,0.65)" : "rgba(255,255,255,0.12)");
        const QString bgCol = isSelected ? "rgba(96,205,255,0.16)" : "rgba(255,255,255,0.055)";
        card->setStyleSheet(QString(
            "QFrame { background-color: %1; border: 1px solid %2; border-radius: %3px; }"
            "QFrame:hover { background-color: rgba(255,255,255,0.11); border-color: rgba(130,215,255,0.62); }"
        ).arg(bgCol, borderCol).arg(m_mode == AppViewMode::Compact ? 9 : 14));

        if (m_mode == AppViewMode::Grid) {
            // Стиль Apple Launchpad — крупная иконка и чистая подпись снизу
            card->setFixedHeight(124);
            auto* vl = new QVBoxLayout(card);
            vl->setContentsMargins(8, 12, 8, 8);
            vl->setSpacing(6);
            auto* iconLbl = new QLabel(card);
            iconLbl->setAlignment(Qt::AlignCenter);
            iconLbl->setPixmap(AppUninstaller::iconForProgram(app).pixmap(48, 48));
            iconLbl->setStyleSheet("border: none; background: transparent;");
            auto* nameLbl = new QLabel(g.displayTitle, card);
            nameLbl->setAlignment(Qt::AlignCenter);
            nameLbl->setWordWrap(true);
            nameLbl->setStyleSheet("color: #FFFFFF; font-size: 11px; font-weight: 500; border: none; background: transparent;");
            auto* badgeLbl = new QLabel(isMulti ? QString("📁 %1 шт.").arg(g.memberIndices.size()) : g.safety.badgeText, card);
            badgeLbl->setAlignment(Qt::AlignCenter);
            badgeLbl->setStyleSheet(QString("color: %1; font-size: 9.5px; font-weight: 600; border: none; background: transparent;")
                                        .arg(isMulti ? "#60CDFF" : safetyColorHex(g.safety.level)));
            vl->addWidget(iconLbl);
            vl->addWidget(nameLbl);
            vl->addWidget(badgeLbl);
        } else if (m_mode == AppViewMode::Tiles) {
            // Крупные Apple-карточки в ряд
            card->setMinimumHeight(82);
            auto* hl = new QHBoxLayout(card);
            hl->setContentsMargins(12, 10, 12, 10);
            hl->setSpacing(10);
            auto* iconLbl = new QLabel(card);
            iconLbl->setFixedSize(44, 44);
            iconLbl->setAlignment(Qt::AlignCenter);
            iconLbl->setPixmap(AppUninstaller::iconForProgram(app).pixmap(38, 38));
            iconLbl->setStyleSheet("background: rgba(255,255,255,0.06); border-radius: 10px; border: none;");
            auto* col = new QVBoxLayout();
            col->setSpacing(3);
            auto* nameLbl = new QLabel(g.displayTitle, card);
            nameLbl->setWordWrap(true);
            nameLbl->setStyleSheet("color: #FFFFFF; font-size: 12px; font-weight: 600; border: none; background: transparent;");
            QString driveTag;
            QString locPath = QDir::toNativeSeparators(app.installLocation.trimmed());
            if (locPath.size() >= 2 && locPath[1] == ':') driveTag = locPath.left(2).toUpper() + "\\";
            QString sub = isMulti ? QString("Группа: %1 версий / комп.").arg(g.memberIndices.size())
                                  : (app.publisher.isEmpty() ? app.version : app.publisher);
            if (!isMulti && !driveTag.isEmpty()) {
                sub = QString("💾 %1  •  %2").arg(driveTag, sub.isEmpty() ? locPath : sub);
            }
            auto* subLbl = new QLabel(sub, card);
            subLbl->setToolTip(locPath.isEmpty() ? sub : ("Путь: " + locPath));
            subLbl->setStyleSheet("color: rgba(255,255,255,0.68); font-size: 10.5px; border: none; background: transparent;");

            auto* footRow = new QHBoxLayout();
            footRow->setContentsMargins(0, 0, 0, 0);
            footRow->setSpacing(6);
            auto* pill = new QLabel(isQueued ? "✓ В очереди" : g.safety.badgeText, card);
            pill->setStyleSheet(QString("color: %1; font-size: 10px; font-weight: 600; border: none; background: transparent;")
                                    .arg(isQueued ? "#6CCB5F" : safetyColorHex(g.safety.level)));
            footRow->addWidget(pill, 1);
            if (!isMulti && !locPath.isEmpty() && QDir(locPath).exists()) {
                auto* openDirBtn = new QPushButton("📂 Папка", card);
                openDirBtn->setCursor(Qt::PointingHandCursor);
                openDirBtn->setToolTip("Открыть папку: " + locPath);
                openDirBtn->setStyleSheet("QPushButton { background: rgba(96,205,255,0.14); color: #60CDFF; border: 1px solid rgba(96,205,255,0.32); border-radius: 5px; padding: 1px 7px; font-size: 9.5px; font-weight: 600; } QPushButton:hover { background: rgba(96,205,255,0.28); }");
                connect(openDirBtn, &QPushButton::clicked, this, [locPath]() {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(locPath));
                });
                footRow->addWidget(openDirBtn);
            }
            col->addWidget(nameLbl);
            col->addWidget(subLbl);
            col->addLayout(footRow);
            hl->addWidget(iconLbl);
            hl->addLayout(col, 1);
        } else {
            // Компактные строки
            card->setFixedHeight(44);
            auto* hl = new QHBoxLayout(card);
            hl->setContentsMargins(10, 4, 12, 4);
            hl->setSpacing(10);
            auto* iconLbl = new QLabel(card);
            iconLbl->setFixedSize(26, 26);
            iconLbl->setPixmap(AppUninstaller::iconForProgram(app).pixmap(22, 22));
            iconLbl->setStyleSheet("border: none; background: transparent;");
            auto* nameLbl = new QLabel(g.displayTitle, card);
            nameLbl->setStyleSheet("color: #FFFFFF; font-size: 12px; font-weight: 500; border: none; background: transparent;");
            QString locPath = QDir::toNativeSeparators(app.installLocation.trimmed());
            QString driveTag = (locPath.size() >= 2 && locPath[1] == ':') ? (locPath.left(2).toUpper() + "\\") : QString();
            auto* rightLbl = new QLabel(isMulti ? QString("%1 шт.  ▸").arg(g.memberIndices.size()) : g.safety.badgeText, card);
            rightLbl->setStyleSheet(QString("color: %1; font-size: 11px; font-weight: 600; border: none; background: transparent;")
                                        .arg(isMulti ? "#60CDFF" : safetyColorHex(g.safety.level)));
            hl->addWidget(iconLbl);
            hl->addWidget(nameLbl, 1);
            if (!isMulti && !driveTag.isEmpty()) {
                auto* drvBtn = new QPushButton("💾 " + driveTag, card);
                drvBtn->setCursor(Qt::PointingHandCursor);
                drvBtn->setToolTip("Открыть папку: " + locPath);
                drvBtn->setStyleSheet("QPushButton { background: rgba(255,255,255,0.08); color: #60CDFF; border: 1px solid rgba(96,205,255,0.28); border-radius: 5px; padding: 2px 7px; font-size: 10px; font-weight: 600; } QPushButton:hover { background: rgba(96,205,255,0.22); }");
                connect(drvBtn, &QPushButton::clicked, this, [locPath]() {
                    if (QDir(locPath).exists()) QDesktopServices::openUrl(QUrl::fromLocalFile(locPath));
                });
                hl->addWidget(drvBtn);
            }
            hl->addWidget(rightLbl);
        }

        const QString gKey = g.groupKey;
        const QString gTitle = g.displayTitle;
        const int gCount = g.memberIndices.size();
        card->onClick = [this, firstIdx, isMulti, gKey, gTitle]() {
            if (isMulti) {
                m_openGroupKey = gKey;
                m_openGroupTitle = gTitle;
                cancelHover();
                rebuildLayout();
            } else {
                m_selectedProgramIdx = firstIdx;
                emit selectionChanged(firstIdx);
                rebuildLayout();
            }
        };
        card->onDoubleClick = [this, firstIdx, isMulti]() {
            if (!isMulti) emit programDoubleClicked(firstIdx);
        };
        card->onHoverEnter = [this, firstIdx, gCount](const QPoint& pos) {
            scheduleHover(firstIdx, gCount, pos);
        };
        card->onHoverLeave = [this]() {
            cancelHover();
        };

        m_grid->addWidget(card, i / cols, i % cols);
    }

    int endRow = (displayItems.size() + cols - 1) / cols;
    m_grid->setRowStretch(endRow, 1);
}
