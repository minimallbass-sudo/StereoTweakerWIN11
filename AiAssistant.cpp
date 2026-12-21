#include "AiAssistant.h"
#include "WinVersionInfo.h"
#include <windows.h>
#include <winhttp.h>
#include <QSettings>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QUrl>
#include <QHash>
#include <algorithm>

namespace {
    QString httpRequest(const QString& host, INTERNET_PORT port, const QString& path,
                        const QByteArray& postBody, const QString& method, int timeoutMs = 45000,
                        bool* okOut = nullptr) {
        if (okOut) *okOut = false;

        HINTERNET hSession = WinHttpOpen(L"StereoTweakerAI/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                         WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSession) return QString();

        WinHttpSetTimeouts(hSession, 1200, 1500, timeoutMs, timeoutMs);

        HINTERNET hConnect = WinHttpConnect(hSession, host.toStdWString().c_str(), port, 0);
        if (!hConnect) {
            WinHttpCloseHandle(hSession);
            return QString();
        }

        HINTERNET hRequest = WinHttpOpenRequest(hConnect,
                                                method.toStdWString().c_str(),
                                                path.toStdWString().c_str(),
                                                nullptr, WINHTTP_NO_REFERER,
                                                WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
        if (!hRequest) {
            WinHttpCloseHandle(hConnect);
            WinHttpCloseHandle(hSession);
            return QString();
        }

        LPCWSTR headers = (method == "POST") ? L"Content-Type: application/json\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS;
        DWORD headersLen = (method == "POST") ? static_cast<DWORD>(-1) : 0;
        LPVOID bodyPtr = postBody.isEmpty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(postBody.constData());
        DWORD bodyLen = static_cast<DWORD>(postBody.size());

        BOOL sent = WinHttpSendRequest(hRequest, headers, headersLen, bodyPtr, bodyLen, bodyLen, 0);
        QByteArray response;
        if (sent && WinHttpReceiveResponse(hRequest, nullptr)) {
            DWORD statusCode = 0;
            DWORD sz = sizeof(statusCode);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &sz, WINHTTP_NO_HEADER_INDEX);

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

    QString parseHostPort(const QString& url, QString& hostOut, INTERNET_PORT& portOut, QString& basePathOut) {
        QString clean = url.trimmed();
        if (clean.startsWith("http://", Qt::CaseInsensitive)) clean = clean.mid(7);
        else if (clean.startsWith("https://", Qt::CaseInsensitive)) clean = clean.mid(8);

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
            portOut = 80;
        }
        return clean;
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
    QDir dir(aiStorageDirectory());
    if (!dir.exists()) return QString();
    QStringList ggufs = dir.entryList({"*.gguf"}, QDir::Files, QDir::Size);
    if (ggufs.isEmpty()) return QString();
    return QDir::toNativeSeparators(dir.absoluteFilePath(ggufs.first()));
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
    int code = QProcess::execute("taskkill", {"/f", "/im", "llama-server.exe"});
    if (messageOut) {
        *messageOut = (code == 0) ? "llama-server.exe остановлен." : "llama-server.exe не был запущен.";
    }
    return code == 0;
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

AiBackendStatus AiAssistant::detectActiveBackend() {
    // 1. Пользовательский endpoint, если задан
    QString customUrl = customEndpointUrl();
    if (!customUrl.isEmpty()) {
        QString host, basePath;
        INTERNET_PORT port = 80;
        parseHostPort(customUrl, host, port, basePath);
        bool alive = false;
        QString model = probeOpenAiModels(host, port, basePath.isEmpty() ? "/v1/models" : basePath + "/models", &alive);
        if (alive) {
            if (!customModelName().isEmpty()) model = customModelName();
            return {true, "custom", QString("Пользовательский сервер (%1:%2) — %3").arg(host).arg(port).arg(model.isEmpty() ? "авто" : model),
                    QString("http://%1:%2%3").arg(host).arg(port).arg(basePath.isEmpty() ? "/v1/chat/completions" : basePath + "/chat/completions"),
                    model};
        }
    }

    // 2. LM Studio (127.0.0.1:1234)
    {
        bool alive = false;
        QString model = probeOpenAiModels("127.0.0.1", 1234, "/v1/models", &alive);
        if (alive) {
            return {true, "lmstudio", QString("LM Studio (127.0.0.1:1234) — %1").arg(model.isEmpty() ? "модель загружена" : model),
                    "http://127.0.0.1:1234/v1/chat/completions", model};
        }
    }

    // 3. Ollama (127.0.0.1:11434)
    {
        bool alive = false;
        QString model = probeOpenAiModels("127.0.0.1", 11434, "/api/tags", &alive);
        if (alive) {
            return {true, "ollama", QString("Ollama (127.0.0.1:11434) — %1").arg(model.isEmpty() ? "готово" : model),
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

    return {false, "offline", "Офлайн-анализатор (без LLM — локальные серверы не запущены)", QString(), QString()};
}

QString AiAssistant::ask(const QString& systemPrompt, const QString& userPrompt, bool* usedLlmOut) {
    if (usedLlmOut) *usedLlmOut = false;
    AiBackendStatus backend = detectActiveBackend();
    if (!backend.available) return QString();

    QString host, path;
    INTERNET_PORT port = 80;
    parseHostPort(backend.endpointUrl, host, port, path);

    QJsonObject sysMsg;
    sysMsg["role"] = "system";
    sysMsg["content"] = systemPrompt;

    QJsonObject usrMsg;
    usrMsg["role"] = "user";
    usrMsg["content"] = userPrompt;

    QJsonArray msgs;
    msgs.append(sysMsg);
    msgs.append(usrMsg);

    QJsonObject payload;
    if (!backend.modelName.isEmpty()) payload["model"] = backend.modelName;
    payload["messages"] = msgs;
    payload["temperature"] = 0.25;
    payload["max_tokens"] = 900;

    bool ok = false;
    QString raw = httpRequest(host, port, path, QJsonDocument(payload).toJson(QJsonDocument::Compact), "POST", 60000, &ok);
    if (!ok || raw.isEmpty()) return QString();

    QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
    if (!doc.isObject()) return QString();
    QJsonArray choices = doc.object()["choices"].toArray();
    if (choices.isEmpty()) return QString();
    QString answer = choices[0].toObject()["message"].toObject()["content"].toString().trimmed();
    if (!answer.isEmpty() && usedLlmOut) *usedLlmOut = true;
    return answer;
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
