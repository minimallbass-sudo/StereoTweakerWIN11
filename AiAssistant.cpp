#include "AiAssistant.h"
#include "WinVersionInfo.h"
#include <windows.h>
#include <winhttp.h>
#include <dxgi.h>
#include <QSettings>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QHash>
#include <QDateTime>
#include <QElapsedTimer>
#include <algorithm>

namespace {
    QString httpRequest(const QString& host, INTERNET_PORT port, const QString& path,
                        const QByteArray& postBody, const QString& method, int timeoutMs = 45000,
                        bool* okOut = nullptr, bool useHttps = false, const QString& bearerToken = QString(),
                        int* statusCodeOut = nullptr) {
        if (okOut) *okOut = false;
        if (statusCodeOut) *statusCodeOut = 0;

        DWORD proxyType = useHttps ? WINHTTP_ACCESS_TYPE_DEFAULT_PROXY : WINHTTP_ACCESS_TYPE_NO_PROXY;
        HINTERNET hSession = WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 Chrome/131.0.0.0 Safari/537.36", proxyType,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) return QString();

        WinHttpSetTimeouts(hSession, useHttps ? 3000 : 1200, useHttps ? 4000 : 1500, timeoutMs, timeoutMs);
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
        if (useHttps) {
            DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
            tls |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
            WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof(tls));
        }
#endif

        HINTERNET hConnect = WinHttpConnect(hSession, host.toStdWString().c_str(), port, 0);
        if (!hConnect) {
            WinHttpCloseHandle(hSession);
            return QString();
        }

        DWORD reqFlags = useHttps ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hRequest = WinHttpOpenRequest(hConnect,
                                                method.toStdWString().c_str(),
                                                path.toStdWString().c_str(),
                                                nullptr, WINHTTP_NO_REFERER,
                                                WINHTTP_DEFAULT_ACCEPT_TYPES, reqFlags);
        if (!hRequest) {
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return QString();
        }

        QString hdrStr = "Accept: application/json\r\n";
        if (method == "POST") hdrStr += "Content-Type: application/json; charset=utf-8\r\n";
        if (useHttps) {
            hdrStr += "HTTP-Referer: https://stereotiplab.app\r\n";
            hdrStr += "X-Title: StereoTweaker Win2027\r\n";
        }
        if (!bearerToken.trimmed().isEmpty()) {
            hdrStr += "Authorization: Bearer " + bearerToken.trimmed() + "\r\n";
        }
        std::wstring wHdr = hdrStr.toStdWString();
        LPCWSTR headers = hdrStr.isEmpty() ? WINHTTP_NO_ADDITIONAL_HEADERS : wHdr.c_str();
        DWORD headersLen = hdrStr.isEmpty() ? 0 : static_cast<DWORD>(-1);
        LPVOID bodyPtr = postBody.isEmpty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(postBody.constData());
        DWORD bodyLen = static_cast<DWORD>(postBody.size());

        BOOL sent = WinHttpSendRequest(hRequest, headers, headersLen, bodyPtr, bodyLen, bodyLen, 0);
        QByteArray response;
        if (sent && WinHttpReceiveResponse(hRequest, nullptr)) {
            DWORD statusCode = 0;
            DWORD sz = sizeof(statusCode);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &sz, WINHTTP_NO_HEADER_INDEX);
            if (statusCodeOut) *statusCodeOut = static_cast<int>(statusCode);

            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                QByteArray chunk(static_cast<int>(avail), '\0');
                DWORD readBytes = 0;
                if (WinHttpReadData(hRequest, chunk.data(), avail, &readBytes) && readBytes > 0) {
                    response.append(chunk.constData(), static_cast<int>(readBytes));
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
        return QString::fromUtf8(response);
    }

    QString parseHostPort(const QString& url, QString& hostOut, INTERNET_PORT& portOut, QString& basePathOut, bool* isHttpsOut = nullptr) {
        QString clean = url.trimmed();
        bool isHttps = false;
        if (clean.startsWith("https://", Qt::CaseInsensitive)) {
            isHttps = true;
            clean = clean.mid(8);
        } else if (clean.startsWith("http://", Qt::CaseInsensitive)) {
            clean = clean.mid(7);
        }
        if (isHttpsOut) *isHttpsOut = isHttps;

        int slash = clean.indexOf('/');
        QString authority = (slash >= 0) ? clean.left(slash) : clean;
        basePathOut = (slash >= 0) ? clean.mid(slash) : QString();
        while (basePathOut.endsWith('/')) basePathOut.chop(1);

        int colon = authority.indexOf(':');
        if (colon > 0) {
            hostOut = authority.left(colon);
            portOut = static_cast<INTERNET_PORT>(authority.mid(colon + 1).toUInt());
        } else {
            hostOut = authority;
            portOut = isHttps ? 443 : 80;
        }
        return clean;
    }

    QString stripHtmlAndDecode(QString s) {
        s.remove(QRegularExpression("<[^>]*>"));
        s.replace("&amp;", "&");
        s.replace("&quot;", "\"");
        s.replace("&#39;", "'");
        s.replace("&#x27;", "'");
        s.replace("&lt;", "<");
        s.replace("&gt;", ">");
        s.replace("&nbsp;", " ");
        s.replace(QRegularExpression("\\s+"), " ");
        return s.trimmed();
    }

    QString probeOpenAiModels(const QString& host, INTERNET_PORT port, const QString& path, bool* aliveOut) {
        bool ok = false;
        QString raw = httpRequest(host, port, path, {}, "GET", 1500, &ok);
        if (aliveOut) *aliveOut = ok;
        if (!ok || raw.isEmpty()) return QString();

        QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
        if (!doc.isObject()) return QString();
        QJsonObject obj = doc.object();

        // OpenAI / LM Studio format: { "data": [ { "id": "..." } ] }
        if (obj.contains("data") && obj["data"].isArray()) {
            QJsonArray arr = obj["data"].toArray();
            if (!arr.isEmpty() && arr[0].isObject()) {
                return arr[0].toObject()["id"].toString();
            }
        }
        // Ollama format: { "models": [ { "name": "..." } ] }
        if (obj.contains("models") && obj["models"].isArray()) {
            QJsonArray arr = obj["models"].toArray();
            if (!arr.isEmpty() && arr[0].isObject()) {
                return arr[0].toObject()["name"].toString();
            }
        }
        return QString();
    }

    const QHash<QString, QString>& knownProcessesDict() {
        static const QHash<QString, QString> dict = {
            {"explorer.exe", "Оболочка Windows (рабочий стол, панель задач, Проводник). Завершать не нужно — при зависании лучше перезапустить."},
            {"dwm.exe", "Диспетчер окон рабочего стола (композитор Mica/Acrylic, тени, анимации). Критичный системный процесс — не завершать."},
            {"csrss.exe", "Подсистема клиент-сервер времени выполнения Windows. Критичный системный процесс — не завершать."},
            {"lsass.exe", "Служба проверки подлинности и безопасности учётных записей Windows. Критичный системный процесс — не завершать."},
            {"winlogon.exe", "Отвечает за вход в систему и блокировку экрана. Критичный системный процесс — не завершать."},
            {"svchost.exe", "Контейнер системных служб Windows. Обычное явление — отключать лучше через вкладку «Службы»."},
            {"msmpeng.exe", "Антивирус Защитник Windows (Microsoft Defender). Если грузит диск — добавьте рабочие папки в исключения АВ."},
            {"searchhost.exe", "Интерфейс поиска Windows 11. При высоком ОЗУ можно перезапустить — он поднимется автоматически."},
            {"startmenuexperiencehost.exe", "Меню «Пуск» Windows 11. При зависании меню безопасно завершить (перезапустится само)."},
            {"shellexperiencehost.exe", "Центр уведомлений, календарь, всплывающие панели трея Windows 11."},
            {"runtimebroker.exe", "Посредник разрешений для UWP/Store приложений. Обычно потребляет мало, при утечке памяти можно завершить."},
            {"tiworker.exe", "Установщик модулей Windows (Windows Update / DISM). Временно грузит ЦП/диск во время обновлений — лучше не прерывать."},
            {"trustedinstaller.exe", "Служба защиты системных файлов и установки обновлений Windows."},
            {"wmiprvse.exe", "Поставщик WMI для мониторинга и диагностики системы. Если постоянно грузит ЦП — перезапустите службу Winmgmt."},
            {"widgets.exe", "Виджеты (Погода и новости) Windows 11. Безопасно отключать в «Настройках системы» — освобождает ОЗУ."},
            {"msedgewebview2.exe", "Встроенный браузерный движок WebView2 (используется виджетами, Teams, Поиском и многими программами)."},
            {"audiodg.exe", "Изоляция графов аудиоустройств Windows (обработка звука). При зависании звука можно завершить."},
            {"spoolsv.exe", "Диспетчер очереди печати. Если нет принтера, можно отключить службу Spooler."},
            {"windhawk.exe", "Движок модов Windhawk. Нужен запущенным, чтобы работали XAML-стайлеры и тяжёлые моды."},
            {"lm studio.exe", "Локальная среда запуска LLM-моделей. StereoTweaker может подключаться к ней на 127.0.0.1:1234!"},
            {"ollama.exe", "Локальный сервер LLM-моделей. StereoTweaker может подключаться к нему на 127.0.0.1:11434!"},
            {"chrome.exe", "Браузер Google Chrome. Каждая вкладка/расширение — отдельный процесс; можно чистить кэш в «Очистке и ОЗУ»."},
            {"msedge.exe", "Браузер Microsoft Edge. Может висеть в фоне (Startup Boost)."},
            {"browser.exe", "Яндекс Браузер. Безопасно очищать кэш в разделе «Очистка и ОЗУ»."},
            {"steam.exe", "Клиент Steam. При необходимости можно убрать из автозагрузки."},
            {"discord.exe", "Голосовой/текстовый чат Discord (на базе Electron — часто ест 300–800 МБ ОЗУ)."},
            {"telegram.exe", "Мессенджер Telegram Desktop."},
            {"onedrive.exe", "Облачная синхронизация Microsoft OneDrive. Если не пользуетесь — можно убрать из автозагрузки."}
        };
        return dict;
    }
}

QString AiAssistant::aiStorageDirectory() {
    QString base = qEnvironmentVariable("ProgramData");
    if (base.isEmpty()) base = "C:\\ProgramData";
    return QDir::toNativeSeparators(base + "\\StereoTweaker\\ai");
}

QString AiAssistant::portableServerExePath() {
    return QDir::toNativeSeparators(aiStorageDirectory() + "\\llama-server.exe");
}

QString AiAssistant::findLocalGgufModel() {
    const QStringList searchDirs = {
        aiStorageDirectory(),
        "D:/Ai/Mimvox/1/runtime/models/llm"
    };
    for (const QString& dPath : searchDirs) {
        QDir dir(dPath);
        if (!dir.exists()) continue;
        QStringList ggufs = dir.entryList({"*.gguf"}, QDir::Files, QDir::Size);
        // Предпочитаем компактную модель (меньшего размера в конце списка QDir::Size)
        if (!ggufs.isEmpty()) {
            return QDir::toNativeSeparators(dir.absoluteFilePath(ggufs.last()));
        }
    }
    return QString();
}

QString AiAssistant::findOllamaExe() {
    QString inPath = QStandardPaths::findExecutable("ollama");
    if (!inPath.isEmpty()) return QDir::toNativeSeparators(inPath);
    const QStringList candidates = {
        qEnvironmentVariable("LOCALAPPDATA") + "/Programs/Ollama/ollama.exe",
        "C:/Program Files/Ollama/ollama.exe"
    };
    for (const QString& c : candidates) {
        if (QFileInfo::exists(c)) return QDir::toNativeSeparators(c);
    }
    return QString();
}

AiHardwareInfo AiAssistant::checkHardwareRequirements() {
    AiHardwareInfo hw;
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        hw.ramGb = static_cast<double>(ms.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0);
    }
    IDXGIFactory1* fac = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&fac))) && fac) {
        IDXGIAdapter1* ad = nullptr;
        for (UINT i = 0; fac->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(ad->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                const double gb = static_cast<double>(desc.DedicatedVideoMemory) / (1024.0 * 1024.0 * 1024.0);
                if (gb > hw.vramGb) hw.vramGb = gb;
            }
            ad->Release();
        }
        fac->Release();
    }
    hw.meetsLocalMin = (hw.ramGb >= 7.5 || hw.vramGb >= 3.5);
    hw.summaryRu = QString("ОЗУ: %1 ГБ · Видеопамять: %2 ГБ — %3")
        .arg(hw.ramGb, 0, 'f', 1)
        .arg(hw.vramGb, 0, 'f', 1)
        .arg(hw.meetsLocalMin ? "локальная LLM поддерживается ✓" : "слабый ПК → рекомендуется облачный / онлайн-режим");
    return hw;
}

bool AiAssistant::ensureLocalLlmReady(QString* statusOut) {
    const AiHardwareInfo hw = checkHardwareRequirements();
    if (!hw.meetsLocalMin) {
        if (statusOut) *statusOut = "ПК ниже минимальных требований для локальной LLM — включён облачный/онлайн резерв.";
        return false;
    }

    // Проверяем, уже ли есть готовый локальный сервер с моделью
    {
        bool alive = false;
        QString m = probeOpenAiModels("127.0.0.1", 1234, "/v1/models", &alive);
        if (alive && !m.isEmpty()) {
            if (statusOut) *statusOut = "LM Studio уже готова: " + m;
            return true;
        }
    }
    {
        bool alive = false;
        QString m = probeOpenAiModels("127.0.0.1", 8080, "/v1/models", &alive);
        if (alive && !m.isEmpty()) {
            if (statusOut) *statusOut = "Портативный llama-server уже готов.";
            return true;
        }
    }

    const QString ollamaExe = findOllamaExe();
    if (ollamaExe.isEmpty()) {
        if (statusOut) *statusOut = "Ollama не найдена. Используется облачный/онлайн-резерв (или установите Ollama / LM Studio).";
        return false;
    }

    bool alive = false;
    QString model = probeOpenAiModels("127.0.0.1", 11434, "/api/tags", &alive);
    if (!alive) {
        QProcess::startDetached(ollamaExe, {"serve"});
        for (int i = 0; i < 8; ++i) {
            Sleep(700);
            model = probeOpenAiModels("127.0.0.1", 11434, "/api/tags", &alive);
            if (alive) break;
        }
    }
    if (!alive) {
        if (statusOut) *statusOut = "Не удалось запустить сервер Ollama.";
        return false;
    }
    if (!model.isEmpty()) {
        if (statusOut) *statusOut = "Ollama подключена: " + model;
        return true;
    }

    // Ollama запущена, но моделей нет — пробуем автоматически импортировать локальный GGUF
    const QString gguf = findLocalGgufModel();
    if (gguf.isEmpty()) {
        if (statusOut) *statusOut = "Ollama запущена, но нет моделей (*.gguf). Скачайте модель ниже или используйте облачный резерв.";
        return false;
    }
    const QString mfDir = qEnvironmentVariable("LOCALAPPDATA") + "/StereoTweaker/ai";
    QDir().mkpath(mfDir);
    const QString mfPath = mfDir + "/Modelfile";
    QFile mf(mfPath);
    if (mf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        const QString line = "FROM \"" + QDir::toNativeSeparators(gguf).replace("\\", "/") + "\"\nPARAMETER num_ctx 4096\n";
        mf.write(line.toUtf8());
        mf.close();
    }
    QProcess imp;
    imp.start(ollamaExe, {"create", "stereotweaker-local", "-f", mfPath});
    if (imp.waitForFinished(120000) && imp.exitCode() == 0) {
        if (statusOut) *statusOut = "Модель импортирована в Ollama: stereotweaker-local (" + QFileInfo(gguf).fileName() + ")";
        return true;
    }
    if (statusOut) {
        const QString err = QString::fromUtf8(imp.readAllStandardError()).trimmed();
        *statusOut = "Не удалось импортировать GGUF в Ollama: " + err.left(240);
    }
    return false;
}

bool AiAssistant::isPortablePackReady() {
    return QFileInfo::exists(portableServerExePath()) && !findLocalGgufModel().isEmpty();
}

bool AiAssistant::startPortableServer(QString* messageOut) {
    QString exe = portableServerExePath();
    QString model = findLocalGgufModel();
    if (!QFileInfo::exists(exe) || model.isEmpty()) {
        if (messageOut) {
            *messageOut = QString("В папке %1 не найдены llama-server.exe и/или *.gguf модель.").arg(aiStorageDirectory());
        }
        return false;
    }
    QStringList args = {"-m", model, "--host", "127.0.0.1", "--port", "8080", "-c", "4096"};
    bool ok = QProcess::startDetached(exe, args, aiStorageDirectory());
    if (messageOut) {
        *messageOut = ok
            ? "Портативный llama-server запущен на http://127.0.0.1:8080 (подождите 3–5 сек для загрузки модели)."
            : "Не удалось запустить llama-server.exe.";
    }
    return ok;
}

bool AiAssistant::stopPortableServer(QString* messageOut) {
    QStringList stopped;
    for (const QString& procName : {QString("llama-server.exe"), QString("ollama_llama_server.exe"), QString("ollama.exe")}) {
        QProcess p;
        p.start("taskkill.exe", {"/F", "/T", "/IM", procName});
        p.waitForFinished(5000);
        if (p.exitCode() == 0) stopped << procName;
    }
    if (messageOut) {
        *messageOut = stopped.isEmpty()
            ? "Локальные LLM-серверы (Ollama / llama-server) сейчас не запущены."
            : ("Остановлены локальные процессы: " + stopped.join(", ") + ".");
    }
    return !stopped.isEmpty();
}

QString AiAssistant::customEndpointUrl() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("Ai/CustomEndpoint").toString().trimmed();
}

void AiAssistant::setCustomEndpointUrl(const QString& url) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Ai/CustomEndpoint", url.trimmed());
}

QString AiAssistant::customModelName() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("Ai/CustomModel").toString().trimmed();
}

void AiAssistant::setCustomModelName(const QString& model) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Ai/CustomModel", model.trimmed());
}

int AiAssistant::aiMode() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return qBound(0, st.value("Ai/Mode", int(ModeCloudFree)).toInt(), 2);
}

void AiAssistant::setAiMode(int mode) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Ai/Mode", qBound(0, mode, 2));
}

QString AiAssistant::cloudEndpointUrl() {
    QSettings st("StereoTipLab", "StereoTweaker");
    QString u = st.value("Ai/CloudEndpoint", "https://openrouter.ai/api/v1/chat/completions").toString().trimmed();
    return u.isEmpty() ? QString("https://openrouter.ai/api/v1/chat/completions") : u;
}

void AiAssistant::setCloudEndpointUrl(const QString& url) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Ai/CloudEndpoint", url.trimmed());
}

QString AiAssistant::cloudApiKey() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("Ai/CloudApiKey", "").toString().trimmed();
}

void AiAssistant::setCloudApiKey(const QString& key) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Ai/CloudApiKey", key.trimmed());
}

QString AiAssistant::cloudModelName() {
    QSettings st("StereoTipLab", "StereoTweaker");
    QString m = st.value("Ai/CloudModel", "openrouter/free").toString().trimmed();
    return m.isEmpty() ? QString("openrouter/free") : m;
}

void AiAssistant::setCloudModelName(const QString& model) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Ai/CloudModel", model.trimmed());
}

bool AiAssistant::cloudFallbackEnabled() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("Ai/CloudFallbackEnabled", true).toBool();
}

void AiAssistant::setCloudFallbackEnabled(bool on) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Ai/CloudFallbackEnabled", on);
}

QString AiAssistant::partnerApiRefUrl() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("Partner/ApiRefUrl", "").toString().trimmed();
}

void AiAssistant::setPartnerApiRefUrl(const QString& url) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Partner/ApiRefUrl", url.trimmed());
}

AiBackendStatus AiAssistant::detectActiveBackend() {
    const int mode = aiMode();
    const bool allowLocal = (mode == ModeLocalOnly || mode == ModeHybrid);
    const bool allowCloud = (mode == ModeCloudFree || mode == ModeHybrid);

    if (allowLocal) {
        // 1. Пользовательский endpoint, если задан
        QString customUrl = customEndpointUrl();
        if (!customUrl.isEmpty()) {
            QString host, basePath;
            INTERNET_PORT port = 80;
            bool isHttps = false;
            parseHostPort(customUrl, host, port, basePath, &isHttps);
            bool alive = false;
            QString model = probeOpenAiModels(host, port, basePath.isEmpty() ? "/v1/models" : basePath + "/models", &alive);
            if (alive) {
                if (!customModelName().isEmpty()) model = customModelName();
                return {true, "custom", QString("Свой сервер (%1:%2) — %3").arg(host).arg(port).arg(model.isEmpty() ? "авто" : model),
                        QString("%1://%2:%3%4").arg(isHttps ? "https" : "http", host).arg(port).arg(basePath.isEmpty() ? "/v1/chat/completions" : basePath + "/chat/completions"),
                        model};
            }
        }

        const AiHardwareInfo hw = checkHardwareRequirements();
        if (hw.meetsLocalMin) {
            // 2. LM Studio (127.0.0.1:1234)
            {
                bool alive = false;
                QString model = probeOpenAiModels("127.0.0.1", 1234, "/v1/models", &alive);
                if (alive && !model.isEmpty()) {
                    return {true, "lmstudio", QString("LM Studio (локально) — %1").arg(model),
                            "http://127.0.0.1:1234/v1/chat/completions", model};
                }
            }
            // 3. Ollama (127.0.0.1:11434) — доступна ТОЛЬКО если есть хотя бы одна модель!
            {
                bool alive = false;
                QString model = probeOpenAiModels("127.0.0.1", 11434, "/api/tags", &alive);
                if (alive && !model.isEmpty()) {
                    return {true, "ollama", QString("Ollama (локально) — %1").arg(model),
                            "http://127.0.0.1:11434/v1/chat/completions", model};
                }
            }
            // 4. Портативный llama-server (127.0.0.1:8080)
            {
                bool alive = false;
                QString model = probeOpenAiModels("127.0.0.1", 8080, "/v1/models", &alive);
                if (alive) {
                    return {true, "llama-server", "Портативный llama-server (127.0.0.1:8080)",
                            "http://127.0.0.1:8080/v1/chat/completions", model};
                }
            }
        }
        if (mode == ModeLocalOnly) {
            return {false, "offline", "Локальная LLM не запущена (откройте инструкцию в Stereo Agent → Модели)", QString(), QString()};
        }
    }

    // 5. Облачный / бесплатный / партнёрский OpenAI-совместимый API (если задан ключ)
    if (allowCloud && !cloudApiKey().isEmpty()) {
        return {true, "cloud",
                QString("Бесплатный / Облачный API (%1)").arg(cloudModelName()),
                cloudEndpointUrl(), cloudModelName()};
    }

    // 6. Бесплатный онлайн-режим из коробки без ключей (встроенный ассистент + веб-поиск)
    if (allowCloud) {
        return {true, "online",
                "Бесплатный API из коробки (без ключа; можно добавить ключ OpenRouter / Groq / Gemini)",
                QString(), QString()};
    }

    return {false, "offline", "Офлайн-анализатор (локальные серверы не запущены)", QString(), QString()};
}

static QString callChatCompletionsHistory(const QString& endpointUrl, const QString& modelName,
                                          const QString& systemPrompt, const QVector<ChatMessage>& history,
                                          const QString& userPrompt, const QString& bearerToken,
                                          int timeoutMs, bool* okOut,
                                          int* httpStatusOut = nullptr, QString* rawErrOut = nullptr) {
    if (okOut) *okOut = false;
    if (httpStatusOut) *httpStatusOut = 0;
    if (rawErrOut) rawErrOut->clear();

    QString normUrl = endpointUrl.trimmed();
    while (normUrl.endsWith('/')) normUrl.chop(1);
    if (!normUrl.isEmpty() &&
        !normUrl.endsWith("/chat/completions", Qt::CaseInsensitive) &&
        !normUrl.endsWith("/completions", Qt::CaseInsensitive) &&
        !normUrl.contains("/messages", Qt::CaseInsensitive)) {
        normUrl += "/chat/completions";
    }

    QString host, path;
    INTERNET_PORT port = 80;
    bool isHttps = false;
    parseHostPort(normUrl, host, port, path, &isHttps);
    if (path.isEmpty() || path == "/") path = "/v1/chat/completions";

    QJsonArray msgs;
    if (!systemPrompt.trimmed().isEmpty()) {
        QJsonObject sysMsg; sysMsg["role"] = "system"; sysMsg["content"] = systemPrompt;
        msgs.append(sysMsg);
    }
    const int startIdx = qMax(0, history.size() - 12);
    for (int i = startIdx; i < history.size(); ++i) {
        const auto& hm = history[i];
        if (hm.role != "user" && hm.role != "assistant") continue;
        if (hm.text.trimmed().isEmpty()) continue;
        QJsonObject mObj;
        mObj["role"] = hm.role;
        mObj["content"] = hm.text;
        msgs.append(mObj);
    }
    QJsonObject usrMsg; usrMsg["role"] = "user"; usrMsg["content"] = userPrompt;
    msgs.append(usrMsg);

    QJsonObject payload;
    if (!modelName.isEmpty()) payload["model"] = modelName;
    payload["messages"] = msgs;
    payload["temperature"] = 0.35;
    payload["max_tokens"] = 900;

    bool ok = false;
    int stCode = 0;
    QString raw = httpRequest(host, port, path, QJsonDocument(payload).toJson(QJsonDocument::Compact),
                              "POST", timeoutMs, &ok, isHttps, bearerToken, &stCode);
    if (httpStatusOut) *httpStatusOut = stCode;
    if (!ok || raw.isEmpty()) {
        if (rawErrOut) *rawErrOut = raw.left(220).trimmed();
        return QString();
    }
    QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
    if (!doc.isObject()) {
        if (rawErrOut) *rawErrOut = raw.left(220).trimmed();
        return QString();
    }
    QJsonArray choices = doc.object()["choices"].toArray();
    if (choices.isEmpty()) {
        if (rawErrOut) *rawErrOut = raw.left(220).trimmed();
        return QString();
    }
    QString ans = choices[0].toObject()["message"].toObject()["content"].toString().trimmed();
    if (!ans.isEmpty() && okOut) *okOut = true;
    return ans;
}

static QString callChatCompletions(const QString& endpointUrl, const QString& modelName,
                                   const QString& systemPrompt, const QString& userPrompt,
                                   const QString& bearerToken, int timeoutMs, bool* okOut,
                                   int* httpStatusOut = nullptr, QString* rawErrOut = nullptr) {
    return callChatCompletionsHistory(endpointUrl, modelName, systemPrompt, {}, userPrompt,
                                      bearerToken, timeoutMs, okOut, httpStatusOut, rawErrOut);
}

QString AiAssistant::testCloudApiConnection(const QString& endpointUrl, const QString& apiKey,
                                            const QString& modelName, bool* okOut) {
    if (okOut) *okOut = false;
    const QString url = endpointUrl.trimmed();
    if (url.isEmpty()) return "Укажите Cloud URL провайдера.";
    QElapsedTimer t;
    t.start();
    bool ok = false;
    int httpCode = 0;
    QString rawErr;
    QString reply = callChatCompletions(
        url, modelName.trimmed(),
        "Ты краткий ассистент. Ответь по-русски 1–3 словами.",
        "Напиши: Готов к работе.",
        apiKey.trimmed(), 18000, &ok, &httpCode, &rawErr);
    const qint64 ms = t.elapsed();
    if (ok && !reply.isEmpty()) {
        if (okOut) *okOut = true;
        return QString("Успешно (%1 мс): %2").arg(ms).arg(reply.left(120));
    }
    if (httpCode == 403) {
        return QString("HTTP 403 (%1 мс): провайдер ограничил доступ из вашего региона/IP.\n"
                       "Включите VPN или выберите провайдера без ограничений в РФ (VseGPT, GPTunneL, DeepSeek, Novita AI, AI/ML API).")
                   .arg(ms);
    }
    if (httpCode == 401) {
        return QString("HTTP 401 (%1 мс): неверный API-ключ. Проверьте, что ключ скопирован полностью без лишних пробелов.").arg(ms);
    }
    if (httpCode == 404 || httpCode == 400) {
        return QString("HTTP %1 (%2 мс): проверьте URL или имя модели.\nОтвет сервера: %3").arg(httpCode).arg(ms).arg(rawErr.left(140));
    }
    if (httpCode == 429) {
        return QString("HTTP 429 (%1 мс): превышен лимит запросов провайдера или исчерпан баланс.").arg(ms);
    }
    if (httpCode > 0) {
        return QString("HTTP %1 (%2 мс): %3").arg(httpCode).arg(ms).arg(rawErr.isEmpty() ? "ошибка сервера" : rawErr.left(140));
    }
    return QString("Нет соединения с сервером за %1 мс (HTTP 0). Проверьте интернет, VPN или URL.").arg(ms);
}

QString AiAssistant::ask(const QString& systemPrompt, const QString& userPrompt, bool* usedLlmOut, QString* providerOut) {
    return askChat(systemPrompt, {}, userPrompt, usedLlmOut, providerOut);
}

QString AiAssistant::askChat(const QString& systemPrompt, const QVector<ChatMessage>& history,
                             const QString& userPrompt, bool* usedLlmOut, QString* providerOut) {
    if (usedLlmOut) *usedLlmOut = false;
    if (providerOut) providerOut->clear();

    const int mode = aiMode();
    const bool allowLocal = (mode == ModeLocalOnly || mode == ModeHybrid);
    const bool allowCloud = (mode == ModeCloudFree || mode == ModeHybrid);

    AiBackendStatus backend = detectActiveBackend();

    // 1. Локальный / пользовательский сервер (только если разрешена локальная LLM!)
    if (allowLocal && backend.available && backend.kind != "cloud" && backend.kind != "online") {
        bool ok = false;
        QString ans = callChatCompletionsHistory(backend.endpointUrl, backend.modelName, systemPrompt, history, userPrompt, {}, 45000, &ok);
        if (!ok && backend.kind == "ollama") {
            Sleep(500);
            ans = callChatCompletionsHistory(backend.endpointUrl, backend.modelName, systemPrompt, history, userPrompt, {}, 45000, &ok);
        }
        if (ok && !ans.isEmpty()) {
            if (usedLlmOut) *usedLlmOut = true;
            if (providerOut) *providerOut = backend.labelRu;
            return ans;
        }
    }

    // 2. Облачный / бесплатный / партнёрский OpenAI-совместимый API (если разрешён и задан ключ)
    if (allowCloud && !cloudApiKey().isEmpty()) {
        bool ok = false;
        QString ans = callChatCompletionsHistory(cloudEndpointUrl(), cloudModelName(), systemPrompt, history, userPrompt, cloudApiKey(), 30000, &ok);
        if (ok && !ans.isEmpty()) {
            if (usedLlmOut) *usedLlmOut = true;
            if (providerOut) *providerOut = "API (" + cloudModelName() + ")";
            return ans;
        }
    }

    // 3. Встроенный умный ассистент + бесплатный онлайн-поиск без ключа (если разрешён облачный/бесплатный режим)
    if (allowCloud) {
        QString prov;
        QString ans = answerViaOnlineFallback(userPrompt, &prov, systemPrompt);
        if (!ans.isEmpty()) {
            if (providerOut) *providerOut = prov;
            return ans;
        }
    }

    if (providerOut) *providerOut = (mode == ModeLocalOnly) ? "Локальная LLM недоступна" : "Офлайн";
    return QString();
}

QString AiAssistant::explainProcessOffline(const QString& processName) {
    QString key = processName.trimmed().toLower();
    const auto& dict = knownProcessesDict();
    if (dict.contains(key)) {
        return QString("📌 %1\n%2").arg(processName, dict.value(key));
    }
    return QString("📌 %1\nНет в локальной мини-базе. Запустите LM Studio / Ollama или портативный llama-server, чтобы получить подробный разбор от нейросети.").arg(processName);
}

QString AiAssistant::analyzeSystemOffline(const QVector<RunningProcessInfo>& procs,
                                          const QVector<CleanupCategory>& cleanupCats) {
    const WinOsDetails os = WinVersionInfo::current();
    MemoryStatusSnapshot ram = SystemCleaner::getMemorySnapshot();

    QString out;
    out += QString("🖥 ОС: %1\n").arg(os.fullSummary());
    out += QString("🧠 ОЗУ: %1% занято (%2 / %3 ГБ, свободно %4 ГБ)\n\n")
               .arg(ram.usagePercent).arg(ram.usedGb, 0, 'f', 1).arg(ram.totalGb, 0, 'f', 1).arg(ram.freeGb, 0, 'f', 1);

    if (ram.usagePercent >= 80) {
        out += "⚠ Высокая загрузка ОЗУ (≥80%). Рекомендуется нажать «Ускорить (Глубокая очистка ОЗУ)» на вкладке «Очистка и ОЗУ».\n";
    } else if (ram.usagePercent >= 60) {
        out += "ℹ Умеренная загрузка ОЗУ — при запуске игр можно сбросить Standby List.\n";
    } else {
        out += "✅ Загрузка ОЗУ в норме.\n";
    }

    // Топ-5 процессов по ОЗУ
    QVector<RunningProcessInfo> sorted = procs;
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        return a.workingSetBytes > b.workingSetBytes;
    });
    if (!sorted.isEmpty()) {
        out += "\n🔥 Топ-5 процессов по памяти:\n";
        int lim = qMin(5, sorted.size());
        for (int i = 0; i < lim; ++i) {
            double mb = static_cast<double>(sorted[i].workingSetBytes) / (1024.0 * 1024.0);
            out += QString("  %1. %2 (PID %3) — %4 МБ, CPU %5%\n")
                       .arg(i + 1).arg(sorted[i].name).arg(sorted[i].pid)
                       .arg(mb, 0, 'f', 1).arg(sorted[i].cpuPercent, 0, 'f', 1);
        }
    }

    // Анализ очистки
    qint64 totalClean = 0;
    QStringList bigCats;
    for (const auto& c : cleanupCats) {
        totalClean += c.bytesSize;
        if (c.bytesSize >= 200LL * 1024 * 1024) {
            bigCats.append(QString("%1 (%2)").arg(c.title, SystemCleaner::formatBytes(c.bytesSize)));
        }
    }
    if (!cleanupCats.isEmpty()) {
        out += QString("\n🧹 Найдено для очистки: %1\n").arg(SystemCleaner::formatBytes(totalClean));
        if (!bigCats.isEmpty()) {
            out += "Крупнейшие категории:\n";
            for (const QString& bc : bigCats) out += "  • " + bc + "\n";
        }
    }

    out += "\n💡 Совет: для расширенного анализа и перевода текстов/модов запустите LM Studio (порт 1234), Ollama (порт 11434) или портативный llama-server.";
    return out;
}

QString AiAssistant::analyzeSystemSmart(const QVector<RunningProcessInfo>& procs,
                                        const QVector<CleanupCategory>& cleanupCats,
                                        bool* usedLlmOut) {
    QString offline = analyzeSystemOffline(procs, cleanupCats);
    QString llmResp = ask(
        "Ты встроенный эксперт по оптимизации Windows 11 (включая 21H2–26H2). Отвечай кратко, по делу, на русском языке, списком с конкретными рекомендациями без воды и без опасных советов.",
        "Проанализируй текущее состояние ПК и дай 3–5 безопасных советов по оптимизации и очистке:\n\n" + offline,
        usedLlmOut
    );
    return llmResp.isEmpty() ? offline : llmResp;
}

QString AiAssistant::explainProcessSmart(const QString& processName, bool* usedLlmOut) {
    QString llmResp = ask(
        "Ты эксперт по процессам Windows 11. Кратко объясни на русском языке, что это за процесс, зачем он нужен и безопасно ли его завершать.",
        QString("Объясни процесс Windows: %1").arg(processName),
        usedLlmOut
    );
    return llmResp.isEmpty() ? explainProcessOffline(processName) : llmResp;
}

namespace {
    QByteArray winHttpHttpsGet(const QString& fullUrl, int timeoutMs = 8000, int* statusOut = nullptr) {
        if (statusOut) *statusOut = 0;
        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof(uc);
        wchar_t hostBuf[256]{};
        wchar_t pathBuf[2048]{};
        wchar_t extraBuf[4096]{};
        uc.lpszHostName = hostBuf;
        uc.dwHostNameLength = 256;
        uc.lpszUrlPath = pathBuf;
        uc.dwUrlPathLength = 2048;
        uc.lpszExtraInfo = extraBuf;
        uc.dwExtraInfoLength = 4096;

        std::wstring wUrl = fullUrl.toStdWString();
        if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc)) {
            return {};
        }

        HINTERNET hSession = WinHttpOpen(
            L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36",
            WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
            WINHTTP_NO_PROXY_NAME,
            WINHTTP_NO_PROXY_BYPASS,
            0);
        if (!hSession) return {};
        WinHttpSetTimeouts(hSession, 3500, 4500, timeoutMs, timeoutMs);
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
        DWORD tls = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
        tls |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
        WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &tls, sizeof(tls));
#endif

        HINTERNET hConnect = WinHttpConnect(hSession, hostBuf, uc.nPort, 0);
        if (!hConnect) {
            WinHttpCloseHandle(hSession);
            return {};
        }

        std::wstring fullPath = pathBuf;
        if (uc.dwExtraInfoLength > 0) fullPath += extraBuf;
        if (fullPath.empty()) fullPath = L"/";

        DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
        HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", fullPath.c_str(), nullptr,
                                                WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
        if (!hRequest) {
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return {};
        }

        DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

        QByteArray data;
        if (WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                               WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(hRequest, nullptr)) {
            DWORD code = 0, sz = sizeof(code);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
            if (statusOut) *statusOut = static_cast<int>(code);
            if (code >= 200 && code < 300) {
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                    if (data.size() > 1024 * 1024) break;
                    QByteArray chunk(static_cast<int>(avail), '\0');
                    DWORD readBytes = 0;
                    if (WinHttpReadData(hRequest, chunk.data(), avail, &readBytes) && readBytes > 0) {
                        data.append(chunk.constData(), static_cast<int>(readBytes));
                    } else break;
                }
            }
        }
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return data;
    }

    bool isMostlyCyrillic(const QString& text) {
        int cyr = 0, lat = 0;
        for (const QChar& ch : text) {
            ushort u = ch.unicode();
            if ((u >= 0x0400 && u <= 0x04FF) || u == 0x0451 || u == 0x0401) ++cyr;
            else if ((u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z')) ++lat;
        }
        return cyr > 0 && cyr > lat;
    }

    QStringList splitForTranslate(const QString& text, int maxChunkChars = 750) {
        QStringList chunks;
        if (text.size() <= maxChunkChars) {
            chunks.append(text);
            return chunks;
        }
        QString current;
        const QStringList paras = text.split('\n');
        for (const QString& p : paras) {
            if (!current.isEmpty() && current.size() + p.size() + 1 > maxChunkChars) {
                chunks.append(current);
                current.clear();
            }
            if (p.size() > maxChunkChars) {
                for (int pos = 0; pos < p.size(); pos += maxChunkChars) {
                    chunks.append(p.mid(pos, maxChunkChars));
                }
            } else {
                current += (current.isEmpty() ? "" : "\n") + p;
            }
        }
        if (!current.isEmpty()) chunks.append(current);
        return chunks;
    }

    QString translateChunkGoogle(const QString& chunk, const QString& targetLang, bool* okOut) {
        if (okOut) *okOut = false;
        const QString encoded = QString::fromLatin1(QUrl::toPercentEncoding(chunk));
        const QString url = QString("https://translate.googleapis.com/translate_a/single?client=gtx&sl=auto&tl=%1&dt=t&q=%2")
                                .arg(targetLang, encoded);
        int status = 0;
        QByteArray raw = winHttpHttpsGet(url, 8000, &status);
        if (raw.isEmpty() || status < 200 || status >= 300) return {};

        QJsonParseError err{};
        QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError || !doc.isArray()) return {};
        QJsonArray root = doc.array();
        if (root.isEmpty() || !root[0].isArray()) return {};
        QJsonArray segs = root[0].toArray();
        QString result;
        for (const QJsonValue& v : segs) {
            if (v.isArray() && !v.toArray().isEmpty()) {
                result += v.toArray()[0].toString();
            }
        }
        if (!result.isEmpty() && okOut) *okOut = true;
        return result;
    }

    QString translateChunkMyMemory(const QString& chunk, const QString& langPair, bool* okOut) {
        if (okOut) *okOut = false;
        const QString encoded = QString::fromLatin1(QUrl::toPercentEncoding(chunk.left(480)));
        const QString url = QString("https://api.mymemory.translated.net/get?q=%1&langpair=%2")
                                .arg(encoded, langPair);
        int status = 0;
        QByteArray raw = winHttpHttpsGet(url, 8000, &status);
        if (raw.isEmpty() || status < 200 || status >= 300) return {};

        QJsonParseError err{};
        QJsonDocument doc = QJsonDocument::fromJson(raw, &err);
        if (err.error != QJsonParseError::NoError || !doc.isObject()) return {};
        QJsonObject obj = doc.object();
        QString translated = obj["responseData"].toObject()["translatedText"].toString().trimmed();
        if (!translated.isEmpty() && okOut) *okOut = true;
        return translated;
    }
}

QVector<WebSearchResult> AiAssistant::searchWebInline(const QString& query, int maxResults) {
    QVector<WebSearchResult> out;
    const QString q = query.trimmed();
    if (q.isEmpty() || maxResults <= 0) return out;

    // 1. DuckDuckGo HTML (без ключей, проверено HTTP 200)
    {
        const QString url = "https://html.duckduckgo.com/html/?q=" + QString::fromLatin1(QUrl::toPercentEncoding(q));
        int status = 0;
        const QByteArray raw = winHttpHttpsGet(url, 8000, &status);
        if (!raw.isEmpty() && status >= 200 && status < 300) {
            const QString html = QString::fromUtf8(raw);
            QRegularExpression linkRe(R"RE(<a[^>]*class="[^"]*result__a[^"]*"[^>]*href="([^"]+)"[^>]*>(.*?)</a>)RE",
                                      QRegularExpression::DotMatchesEverythingOption);
            QRegularExpression snipRe(R"RE(<a[^>]*class="[^"]*result__snippet[^"]*"[^>]*>(.*?)</a>|<div[^>]*class="[^"]*result__snippet[^"]*"[^>]*>(.*?)</div>)RE",
                                      QRegularExpression::DotMatchesEverythingOption);
            auto itL = linkRe.globalMatch(html);
            QStringList snippets;
            auto itS = snipRe.globalMatch(html);
            while (itS.hasNext()) {
                auto ms = itS.next();
                QString sn = ms.captured(1).isEmpty() ? ms.captured(2) : ms.captured(1);
                snippets.append(stripHtmlAndDecode(sn));
            }
            int idx = 0;
            while (itL.hasNext() && out.size() < maxResults) {
                auto ml = itL.next();
                QString href = ml.captured(1);
                href.replace("&amp;", "&");
                if (href.startsWith("//")) href = "https:" + href;
                // Декодируем редирект DuckDuckGo (?uddg=...)
                if (href.contains("uddg=")) {
                    QUrl u(href);
                    const QString target = QUrlQuery(u).queryItemValue("uddg", QUrl::FullyDecoded);
                    if (!target.isEmpty()) href = target;
                }
                const QString title = stripHtmlAndDecode(ml.captured(2));
                const QString snippet = (idx < snippets.size()) ? snippets[idx] : QString();
                if (!title.isEmpty() && href.startsWith("http")) {
                    out.append({title, href, snippet});
                }
                ++idx;
            }
        }
    }

    // 2. Дополнение / резерв через русскую Википедию (API без ключей)
    if (out.isEmpty()) {
        const QString url = "https://ru.wikipedia.org/w/api.php?action=query&list=search&format=json&utf8=1&srlimit=" +
                            QString::number(qMin(maxResults, 5)) + "&srsearch=" + QString::fromLatin1(QUrl::toPercentEncoding(q));
        int status = 0;
        const QByteArray raw = winHttpHttpsGet(url, 7000, &status);
        if (!raw.isEmpty() && status >= 200 && status < 300) {
            const QJsonDocument doc = QJsonDocument::fromJson(raw);
            const QJsonArray arr = doc.object()["query"].toObject()["search"].toArray();
            for (const auto& v : arr) {
                const QJsonObject o = v.toObject();
                const QString title = o["title"].toString();
                const QString snip = stripHtmlAndDecode(o["snippet"].toString());
                const QString link = "https://ru.wikipedia.org/wiki/" + QString::fromLatin1(QUrl::toPercentEncoding(title));
                if (!title.isEmpty()) out.append({title, link, snip});
            }
        }
    }
    return out;
}

QString AiAssistant::answerViaOnlineFallback(const QString& userPrompt, QString* providerOut, const QString& systemPrompt) {
    const QString q = userPrompt.trimmed();
    if (q.isEmpty()) return QString();
    const QString ql = q.toLower();

    // 0. Встроенный мгновенный русскоязычный ассистент (работает без ключей и без интернета)
    if (ql == "привет" || ql == "привет!" || ql == "здравствуй" || ql == "здравствуйте" ||
        ql == "добрый день" || ql == "добрый вечер" || ql == "ку" || ql == "hello" || ql == "hi" ||
        ql.contains("как дела") || ql.contains("ты тут") || ql.contains("ты здесь")) {
        if (providerOut) *providerOut = "Stereo Agent";
        return "Привет! Я Stereo Agent. Готов помочь: спроси про открытое окно, нагрузку системы, время или нажми Google для поиска в сети.";
    }

    if (ql.contains("что ты умеешь") || ql.contains("кто ты") || ql.contains("помощь") || ql == "help") {
        if (providerOut) *providerOut = "Stereo Agent";
        return "Я Stereo Agent — системный помощник StereoTweaker Win2027.\n"
               "• Вижу активное окно под виджетом (перетащи меня на любое окно).\n"
               "• Показываю нагрузку ОЗУ и самые тяжёлые процессы.\n"
               "• Ищу ответы прямо в чате через Google / локальную Ollama / облачный API.\n"
               "• Отвечаю голосом (включая Mimvox / OmniVoice).";
    }

    // Контекст окна под виджетом
    if (ql.contains("на экране") || ql.contains("видишь") || ql.contains("какое окно") ||
        ql.contains("что открыто") || ql.contains("что за программа") || ql.contains("что за окно")) {
        if (providerOut) *providerOut = "Stereo Agent (экран)";
        QRegularExpression winRe(QStringLiteral("окно:\\s*«([^»]+)»"));
        auto m = winRe.match(systemPrompt);
        if (m.hasMatch() && !m.captured(1).trimmed().isEmpty()) {
            return "Сейчас под виджетом открыто окно: «" + m.captured(1).trimmed() + "». Задай вопрос по нему или нажми Google.";
        }
        return "Сейчас виджет находится над рабочим столом. Перетащи меня на нужное окно, и я сразу определю его заголовок и содержимое.";
    }

    // Время и дата
    if (ql.contains("сколько врем") || ql.contains("который час") || ql.contains("какое число") ||
        ql.contains("какая дата") || ql.contains("сегодня день")) {
        if (providerOut) *providerOut = "Stereo Agent";
        const QDateTime now = QDateTime::currentDateTime();
        return QString("Сейчас %1, дата: %2.").arg(now.toString("HH:mm"), now.toString("dd.MM.yyyy"));
    }

    // Живая статистика ПК («что сейчас работает», «нагрузка», «озу», «память», «тормозит», «процессы»)
    if (ql.contains("что сейчас работает") || ql.contains("что работает") || ql.contains("нагрузка") ||
        ql.contains("сколько памяти") || ql.contains("озу") || ql.contains("тормозит") || ql.contains("процесс")) {
        if (providerOut) *providerOut = "Stereo Agent (система)";
        const MemoryStatusSnapshot ram = SystemCleaner::getMemorySnapshot();
        auto procs = ProcessManager::sampleProcesses();
        std::sort(procs.begin(), procs.end(), [](const auto& a, const auto& b) {
            return a.workingSetBytes > b.workingSetBytes;
        });
        QString out = QString("ОЗУ занято: %1% (%2 из %3 ГБ, свободно %4 ГБ).\n")
                          .arg(ram.usagePercent).arg(ram.usedGb, 0, 'f', 1)
                          .arg(ram.totalGb, 0, 'f', 1).arg(ram.freeGb, 0, 'f', 1);
        if (!procs.isEmpty()) {
            out += "Топ активных программ по памяти:\n";
            const int lim = qMin(5, procs.size());
            for (int i = 0; i < lim; ++i) {
                const double mb = static_cast<double>(procs[i].workingSetBytes) / (1024.0 * 1024.0);
                out += QString("• %1 — %2 МБ\n").arg(procs[i].name).arg(mb, 0, 'f', 0);
            }
        }
        return out.trimmed();
    }

    // 1. Русская Википедия — ТОЛЬКО если заголовок реально содержит ключевое слово из запроса!
    {
        const QString searchUrl = "https://ru.wikipedia.org/w/api.php?action=query&list=search&format=json&utf8=1&srlimit=1&srsearch=" +
                                  QString::fromLatin1(QUrl::toPercentEncoding(q));
        int st = 0;
        const QByteArray sRaw = winHttpHttpsGet(searchUrl, 6000, &st);
        if (!sRaw.isEmpty() && st >= 200 && st < 300) {
            const QJsonArray arr = QJsonDocument::fromJson(sRaw).object()["query"].toObject()["search"].toArray();
            if (!arr.isEmpty()) {
                const QString title = arr[0].toObject()["title"].toString();
                const QString titleLow = title.toLower();
                bool relevant = false;
                const QStringList words = ql.split(QRegularExpression("[^\\p{L}\\p{N}]+"), Qt::SkipEmptyParts);
                for (const QString& w : words) {
                    if (w.size() >= 4 && titleLow.contains(w)) { relevant = true; break; }
                }
                if (relevant) {
                    const QString sumUrl = "https://ru.wikipedia.org/api/rest_v1/page/summary/" +
                                           QString::fromLatin1(QUrl::toPercentEncoding(title));
                    int st2 = 0;
                    const QByteArray sumRaw = winHttpHttpsGet(sumUrl, 6000, &st2);
                    if (!sumRaw.isEmpty() && st2 >= 200 && st2 < 300) {
                        const QString extract = QJsonDocument::fromJson(sumRaw).object()["extract"].toString().trimmed();
                        if (!extract.isEmpty()) {
                            if (providerOut) *providerOut = "Онлайн (Википедия)";
                            return extract.left(460);
                        }
                    }
                }
            }
        }
    }

    // 2. Краткие сниппеты из веб-поиска (DuckDuckGo HTML)
    const auto results = searchWebInline(q, 3);
    if (!results.isEmpty()) {
        if (providerOut) *providerOut = "Онлайн (веб-поиск)";
        QStringList lines;
        for (const auto& r : results) {
            if (!r.snippet.isEmpty()) lines << ("• " + r.title + ": " + r.snippet);
            else lines << ("• " + r.title);
        }
        return lines.join("\n").left(600);
    }

    if (providerOut) *providerOut = "Stereo Agent";
    return "Для свободного диалога запустите локальную Ollama (вкладка Stereo Agent → Модели → «Автоподключить Ollama») или укажите API-ключ облачного провайдера.";
}

QString AiAssistant::translateTextToRu(const QString& sourceText, bool* usedLlmOut, QString* providerOut) {
    if (usedLlmOut) *usedLlmOut = false;
    if (providerOut) providerOut->clear();
    QString trimmed = sourceText.trimmed();
    if (trimmed.isEmpty()) return QString();

    const bool ruToEn = isMostlyCyrillic(trimmed);
    const QString targetLang = ruToEn ? "en" : "ru";
    const QString langPair = ruToEn ? "ru|en" : "en|ru";

    QString hash = QString::fromLatin1(QCryptographicHash::hash((targetLang + ":" + trimmed).toUtf8(), QCryptographicHash::Sha1).toHex());
    QSettings st("StereoTipLab", "StereoTweaker");
    st.beginGroup("AiTranslationCache");
    QString cached = st.value(hash).toString();
    st.endGroup();
    if (!cached.isEmpty()) {
        if (usedLlmOut) *usedLlmOut = true;
        if (providerOut) *providerOut = ruToEn ? "Кэш (RU→EN)" : "Кэш";
        return cached;
    }

    // 1. Онлайн-перевод из коробки (Google Translate GTX — без ключей и без запуска локальной модели!)
    {
        QStringList chunks = splitForTranslate(trimmed, 750);
        QStringList outParts;
        bool allOk = true;
        for (const QString& ch : chunks) {
            bool ok = false;
            QString t = translateChunkGoogle(ch, targetLang, &ok);
            if (!ok) { allOk = false; break; }
            outParts.append(t);
        }
        if (allOk && !outParts.isEmpty()) {
            QString finalTxt = outParts.join("\n").trimmed();
            st.beginGroup("AiTranslationCache");
            st.setValue(hash, finalTxt);
            st.endGroup();
            if (usedLlmOut) *usedLlmOut = true;
            if (providerOut) *providerOut = ruToEn ? "Онлайн RU→EN" : "Онлайн";
            return finalTxt;
        }
    }

    // 2. Резервный онлайн-перевод (MyMemory API — тоже без ключей)
    {
        QStringList chunks = splitForTranslate(trimmed, 420);
        QStringList outParts;
        bool allOk = true;
        for (const QString& ch : chunks) {
            bool ok = false;
            QString t = translateChunkMyMemory(ch, langPair, &ok);
            if (!ok) { allOk = false; break; }
            outParts.append(t);
        }
        if (allOk && !outParts.isEmpty()) {
            QString finalTxt = outParts.join("\n").trimmed();
            st.beginGroup("AiTranslationCache");
            st.setValue(hash, finalTxt);
            st.endGroup();
            if (usedLlmOut) *usedLlmOut = true;
            if (providerOut) *providerOut = ruToEn ? "MyMemory RU→EN" : "MyMemory";
            return finalTxt;
        }
    }

    // 3. Фолбэк на локальный ИИ (если запущен LM Studio / Ollama / llama-server)
    QString sysPrompt = ruToEn
        ? "Ты точный переводчик ПО. Переведи текст с русского на естественный английский язык. Верни только перевод без комментариев."
        : "Ты точный технический переводчик ПО для Windows. Переведи текст на естественный русский язык, сохраняя технические термины, названия ключей и форматирование. Верни только перевод без комментариев.";
    bool llmOk = false;
    QString resp = ask(sysPrompt, trimmed, &llmOk);
    if (llmOk && !resp.trimmed().isEmpty()) {
        st.beginGroup("AiTranslationCache");
        st.setValue(hash, resp);
        st.endGroup();
        if (usedLlmOut) *usedLlmOut = true;
        if (providerOut) *providerOut = "Локальный ИИ";
        return resp;
    }

    if (providerOut) *providerOut = "Офлайн";
    return "Не удалось выполнить перевод: нет доступа к онлайн-сервису (translate.googleapis.com / mymemory.translated.net) и не запущен локальный ИИ.";
}

QString AiAssistant::translateTextToEn(const QString& sourceText, bool* usedLlmOut, QString* providerOut) {
    if (usedLlmOut) *usedLlmOut = false;
    if (providerOut) providerOut->clear();
    QString trimmed = sourceText.trimmed();
    if (trimmed.isEmpty()) return QString();

    const QString targetLang = "en";
    const QString langPair = "ru|en";

    QString hash = QString::fromLatin1(QCryptographicHash::hash(("force_en:" + trimmed).toUtf8(), QCryptographicHash::Sha1).toHex());
    QSettings st("StereoTipLab", "StereoTweaker");
    st.beginGroup("AiTranslationCache");
    QString cached = st.value(hash).toString();
    st.endGroup();
    if (!cached.isEmpty()) {
        if (usedLlmOut) *usedLlmOut = true;
        if (providerOut) *providerOut = "Кэш (EN)";
        return cached;
    }

    // 1. Google Translate GTX -> EN
    {
        QStringList chunks = splitForTranslate(trimmed, 750);
        QStringList outParts;
        bool allOk = true;
        for (const QString& ch : chunks) {
            bool ok = false;
            QString t = translateChunkGoogle(ch, targetLang, &ok);
            if (!ok) { allOk = false; break; }
            outParts.append(t);
        }
        if (allOk && !outParts.isEmpty()) {
            QString finalTxt = outParts.join("\n").trimmed();
            st.beginGroup("AiTranslationCache");
            st.setValue(hash, finalTxt);
            st.endGroup();
            if (usedLlmOut) *usedLlmOut = true;
            if (providerOut) *providerOut = "Онлайн EN";
            return finalTxt;
        }
    }

    // 2. MyMemory API -> EN
    {
        QStringList chunks = splitForTranslate(trimmed, 420);
        QStringList outParts;
        bool allOk = true;
        for (const QString& ch : chunks) {
            bool ok = false;
            QString t = translateChunkMyMemory(ch, langPair, &ok);
            if (!ok) { allOk = false; break; }
            outParts.append(t);
        }
        if (allOk && !outParts.isEmpty()) {
            QString finalTxt = outParts.join("\n").trimmed();
            st.beginGroup("AiTranslationCache");
            st.setValue(hash, finalTxt);
            st.endGroup();
            if (usedLlmOut) *usedLlmOut = true;
            if (providerOut) *providerOut = "MyMemory EN";
            return finalTxt;
        }
    }

    // 3. Фолбэк на локальный ИИ
    bool llmOk = false;
    QString resp = ask("Ты точный переводчик. Переведи речь на естественный английский язык. Верни только перевод без пояснений.", trimmed, &llmOk);
    if (llmOk && !resp.trimmed().isEmpty()) {
        st.beginGroup("AiTranslationCache");
        st.setValue(hash, resp);
        st.endGroup();
        if (usedLlmOut) *usedLlmOut = true;
        if (providerOut) *providerOut = "Локальный ИИ (EN)";
        return resp;
    }

    if (providerOut) *providerOut = "Офлайн";
    return QString();
}
