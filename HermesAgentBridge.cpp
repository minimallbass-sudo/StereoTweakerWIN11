#include "HermesAgentBridge.h"
#include "AiAssistant.h"
#include "AppLogger.h"

#include <windows.h>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTextStream>
#include <QUuid>
#include <QRegularExpression>
#include <QDateTime>
#include <thread>

namespace {
    QString escapeYamlScalar(const QString& s) {
        QString out = s;
        out.replace("\\", "\\\\");
        out.replace("\"", "\\\"");
        out.replace("\r", " ");
        out.replace("\n", " ");
        return "\"" + out + "\"";
    }

    QString normalizeOpenAiBaseUrl(const QString& rawUrl) {
        QString u = rawUrl.trimmed();
        if (u.isEmpty()) return {};
        if (u.endsWith("/chat/completions", Qt::CaseInsensitive)) {
            u.chop(QString("/chat/completions").size());
        }
        while (u.endsWith('/')) u.chop(1);
        return u;
    }

    QString quoteCmdArg(const QString& s) {
        QString out = s;
        out.replace("\"", "\\\"");
        out.replace("\r", " ");
        out.replace("\n", " ");
        return "\"" + out + "\"";
    }
}

bool HermesAgentBridge::isCurrentProcessElevated() {
    HANDLE hToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken)) {
        return false;
    }
    TOKEN_ELEVATION elev{};
    DWORD sz = sizeof(elev);
    bool elevated = false;
    if (GetTokenInformation(hToken, TokenElevation, &elev, sizeof(elev), &sz)) {
        elevated = (elev.TokenIsElevated != 0);
    }
    CloseHandle(hToken);
    return elevated;
}

QString HermesAgentBridge::installDirectory() {
    QString localApp = qEnvironmentVariable("LOCALAPPDATA");
    if (localApp.isEmpty()) {
        localApp = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    }
    return QDir::toNativeSeparators(localApp + "\\hermes");
}

QString HermesAgentBridge::configFilePath() {
    QString profile = qEnvironmentVariable("USERPROFILE");
    if (profile.isEmpty()) profile = QDir::homePath();
    return QDir::toNativeSeparators(profile + "\\.hermes\\config.yaml");
}

QString HermesAgentBridge::skillsDirectory() {
    QString profile = qEnvironmentVariable("USERPROFILE");
    if (profile.isEmpty()) profile = QDir::homePath();
    return QDir::toNativeSeparators(profile + "\\.hermes\\skills\\stereotweaker");
}

HermesSafetyMode HermesAgentBridge::safetyMode() {
    QSettings st("StereoTipLab", "StereoTweaker");
    int v = st.value("Hermes/SafetyMode", static_cast<int>(HermesSafetyMode::Safe)).toInt();
    return (v == static_cast<int>(HermesSafetyMode::Autonomous))
        ? HermesSafetyMode::Autonomous
        : HermesSafetyMode::Safe;
}

void HermesAgentBridge::setSafetyMode(HermesSafetyMode mode) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Hermes/SafetyMode", static_cast<int>(mode));
    st.sync();
}

bool HermesAgentBridge::isChatHermesModeEnabled() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("Hermes/ChatModeEnabled", false).toBool();
}

void HermesAgentBridge::setChatHermesModeEnabled(bool enabled) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Hermes/ChatModeEnabled", enabled);
    st.sync();
}

HermesStatus HermesAgentBridge::detect() {
    HermesStatus st;
    st.installDir = installDirectory();
    st.configPath = configFilePath();

    QString profile = qEnvironmentVariable("USERPROFILE");
    if (profile.isEmpty()) profile = QDir::homePath();

    const QStringList candidates = {
        st.installDir + "\\hermes.exe",
        st.installDir + "\\hermes.cmd",
        st.installDir + "\\bin\\hermes.exe",
        st.installDir + "\\bin\\hermes.cmd",
        st.installDir + "\\.venv\\Scripts\\hermes.exe",
        st.installDir + "\\venv\\Scripts\\hermes.exe",
        profile + "\\.local\\bin\\hermes.exe",
        profile + "\\.local\\bin\\hermes.cmd",
        profile + "\\.hermes\\bin\\hermes.exe",
        profile + "\\.hermes\\venv\\Scripts\\hermes.exe"
    };

    for (const QString& c : candidates) {
        if (QFileInfo::exists(c)) {
            st.executablePath = QDir::toNativeSeparators(c);
            st.installed = true;
            break;
        }
    }

    if (!st.installed) {
        QString inPath = QStandardPaths::findExecutable("hermes");
        if (!inPath.isEmpty()) {
            st.executablePath = QDir::toNativeSeparators(inPath);
            st.installed = true;
        }
    }

    if (st.installed) {
        st.summaryRu = QString("● Hermes Agent установлен (%1)").arg(QFileInfo(st.executablePath).fileName());
    } else if (QDir(st.installDir).exists()) {
        st.summaryRu = "◐ Папка Hermes найдена, завершите установку";
    } else {
        st.summaryRu = "○ Hermes Agent не установлен (установка по требованию)";
    }
    return st;
}

bool HermesAgentBridge::syncConfigFromStereoAgent(QString* detailsOut) {
    QString cfgPath = configFilePath();
    QDir().mkpath(QFileInfo(cfgPath).absolutePath());

    const int aiMode = AiAssistant::aiMode();
    const AiBackendStatus active = AiAssistant::detectActiveBackend();

    QString providerName = "openai_compatible";
    QString baseUrl;
    QString modelName;
    QString apiKey;

    if (aiMode == AiAssistant::ModeLocalOnly ||
        (aiMode == AiAssistant::ModeHybrid && (active.kind == "ollama" || active.kind == "lmstudio" || active.kind == "llama-server" || active.kind == "custom"))) {
        if (active.kind == "ollama" || active.endpointUrl.contains("11434")) {
            providerName = "ollama";
            baseUrl = "http://127.0.0.1:11434/v1";
            modelName = !active.modelName.isEmpty() ? active.modelName
                      : (!AiAssistant::customModelName().isEmpty() ? AiAssistant::customModelName() : "qwen2.5:7b");
            apiKey = "ollama";
        } else if (active.kind == "lmstudio" || active.endpointUrl.contains("1234")) {
            providerName = "lmstudio";
            baseUrl = "http://127.0.0.1:1234/v1";
            modelName = !active.modelName.isEmpty() ? active.modelName
                      : (!AiAssistant::customModelName().isEmpty() ? AiAssistant::customModelName() : "local-model");
            apiKey = "lm-studio";
        } else {
            providerName = "local_openai";
            baseUrl = normalizeOpenAiBaseUrl(active.endpointUrl.isEmpty() ? AiAssistant::customEndpointUrl() : active.endpointUrl);
            if (baseUrl.isEmpty()) baseUrl = "http://127.0.0.1:11434/v1";
            modelName = !active.modelName.isEmpty() ? active.modelName : "qwen2.5:7b";
            apiKey = "local";
        }
    } else {
        providerName = "cloud_openai";
        baseUrl = normalizeOpenAiBaseUrl(AiAssistant::cloudEndpointUrl());
        if (baseUrl.isEmpty()) baseUrl = "https://api.vsegpt.ru/v1";
        modelName = AiAssistant::cloudModelName().trimmed();
        if (modelName.isEmpty()) modelName = "openai/gpt-4o-mini";
        apiKey = AiAssistant::cloudApiKey().trimmed();
    }

    const bool autonomous = (safetyMode() == HermesSafetyMode::Autonomous);

    QString yaml;
    yaml += "# Автоматически синхронизировано StereoTweaker Win11 (StereoTipLab)\n";
    yaml += "# Режим безопасности: " + QString(autonomous ? "Автономный (с подтверждением опасных команд)" : "Безопасный (только чат, поиск и скиллы)") + "\n";
    yaml += "model:\n";
    yaml += "  provider: " + escapeYamlScalar(providerName) + "\n";
    yaml += "  base_url: " + escapeYamlScalar(baseUrl) + "\n";
    yaml += "  default: " + escapeYamlScalar(modelName) + "\n";
    if (!apiKey.isEmpty()) {
        yaml += "  api_key: " + escapeYamlScalar(apiKey) + "\n";
    }
    yaml += "\n";
    yaml += "terminal:\n";
    yaml += "  backend: \"local\"\n";
    yaml += "  allow_shell: " + QString(autonomous ? "true" : "false") + "\n";
    yaml += "  require_approval: true\n";
    yaml += "\n";
    yaml += "security:\n";
    yaml += "  mode: " + QString(autonomous ? "\"autonomous\"" : "\"safe\"") + "\n";
    yaml += "  run_as_admin: false\n";
    yaml += "\n";
    yaml += "skills:\n";
    yaml += "  extra_dirs:\n";
    yaml += "    - " + escapeYamlScalar(skillsDirectory()) + "\n";

    QFile f(cfgPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        if (detailsOut) *detailsOut = "Не удалось записать " + cfgPath;
        return false;
    }
    f.write(yaml.toUtf8());
    f.close();

    if (detailsOut) {
        *detailsOut = QString("Конфиг синхронизирован (%1 • %2 • %3)")
            .arg(providerName, modelName, autonomous ? "Автономный" : "Безопасный");
    }
    AppLogger::log("Hermes: Синхронизирован config.yaml: " + baseUrl + " / " + modelName);
    return true;
}

bool HermesAgentBridge::installStereoTweakerSkills(QString* detailsOut) {
    const QString root = skillsDirectory();
    QDir().mkpath(root + "\\ram-cleanup");
    QDir().mkpath(root + "\\game-profile");
    QDir().mkpath(root + "\\system-diagnostics");

    struct SkillDoc {
        QString relPath;
        QString content;
    };

    const QVector<SkillDoc> docs = {
        {
            "ram-cleanup\\SKILL.md",
            "---\n"
            "name: stereotweaker-ram-cleanup\n"
            "description: Безопасная диагностика и рекомендации по очистке ОЗУ и временных файлов Windows 11 через Stereo Clean.\n"
            "---\n\n"
            "# StereoTweaker RAM Cleanup\n\n"
            "1. Проверь топ-10 процессов по потреблению памяти (без завершения критических системных служб Windows).\n"
            "2. Предложи пользователю запустить очистку ОЗУ и временных кэшей во вкладке **Stereo Clean**.\n"
            "3. Всегда отвечай кратко на русском языке и указывай, сколько памяти можно безопасно освободить.\n"
        },
        {
            "game-profile\\SKILL.md",
            "---\n"
            "name: stereotweaker-game-profile\n"
            "description: Подготовка Windows 11 к запуску игр: игровой профиль автозапуска, фоновые службы и снижение задержек.\n"
            "---\n\n"
            "# StereoTweaker Game Profile\n\n"
            "1. Оцени запущенные фоновые программы (браузеры, лаунчеры, оверлеи), которые расходуют CPU/GPU/RAM.\n"
            "2. Подскажи, какие пункты переключить во вкладках **Автозапуск** и **Службы** в StereoTweaker Win11.\n"
            "3. Напомни, что для безопасного отката лучше использовать встроенный игровой режим с таймером.\n"
        },
        {
            "system-diagnostics\\SKILL.md",
            "---\n"
            "name: stereotweaker-system-diagnostics\n"
            "description: Быстрая диагностика нагрузки CPU, GPU, RAM и дисков на Windows 11.\n"
            "---\n\n"
            "# StereoTweaker System Diagnostics\n\n"
            "1. Собери сводку по загрузке CPU, RAM, диска и видеокарты без изменения системных файлов.\n"
            "2. Объясни простым языком, какой процесс нагружает ПК и безопасно ли его закрыть.\n"
            "3. Предложи открыть **Stereo Диспетчер** для отслеживания в реальном времени.\n"
        }
    };

    int written = 0;
    for (const auto& d : docs) {
        QFile f(root + "\\" + d.relPath);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            f.write(d.content.toUtf8());
            f.close();
            ++written;
        }
    }

    if (detailsOut) {
        *detailsOut = QString("Установлено %1 фирменных скилла StereoTweaker в %2").arg(written).arg(root);
    }
    AppLogger::log(QString("Hermes: Установлены скиллы StereoTweaker (%1 шт.)").arg(written));
    return written == docs.size();
}

bool HermesAgentBridge::runProcessNonElevated(const QString& commandLine,
                                              const QString& workingDir,
                                              QString* outputOut,
                                              int timeoutMs,
                                              QString* errorOut) {
    if (outputOut) outputOut->clear();
    if (errorOut) errorOut->clear();

    // Подготавливаем временный файл вывода в %LOCALAPPDATA%\StereoTipLab (доступен обычному пользователю)
    QString tmpDir = qEnvironmentVariable("LOCALAPPDATA");
    if (tmpDir.isEmpty()) tmpDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    tmpDir += "\\StereoTipLab\\hermes_tmp";
    QDir().mkpath(tmpDir);

    const QString outFile = QDir::toNativeSeparators(
        tmpDir + "\\out_" + QUuid::createUuid().toString(QUuid::Id128).left(12) + ".txt");

    // Оборачиваем через cmd.exe /d /c для захвата stdout+stderr в UTF-8 файл
    const QString wrappedCmd = QString("cmd.exe /d /c \"chcp 65001>nul & (%1) > \"%2\" 2>&1\"")
        .arg(commandLine, outFile);

    const bool elevated = isCurrentProcessElevated();
    bool launched = false;
    DWORD exitCode = 1;

    if (elevated) {
        // КРИТИЧНО: запускаем дочерний процесс от токена explorer.exe (БЕЗ прав администратора!)
        HWND hShell = GetShellWindow();
        DWORD shellPid = 0;
        if (hShell) {
            GetWindowThreadProcessId(hShell, &shellPid);
        }
        HANDLE hShellProc = shellPid ? OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, shellPid) : nullptr;
        HANDLE hShellToken = nullptr;
        HANDLE hPrimaryToken = nullptr;

        if (hShellProc && OpenProcessToken(hShellProc, TOKEN_DUPLICATE | TOKEN_QUERY, &hShellToken)) {
            if (DuplicateTokenEx(hShellToken,
                                 TOKEN_ASSIGN_PRIMARY | TOKEN_DUPLICATE | TOKEN_QUERY | TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_SESSIONID,
                                 nullptr,
                                 SecurityImpersonation,
                                 TokenPrimary,
                                 &hPrimaryToken)) {
                STARTUPINFOW si{};
                si.cb = sizeof(si);
                si.dwFlags = STARTF_USESHOWWINDOW;
                si.wShowWindow = SW_HIDE;
                PROCESS_INFORMATION pi{};

                std::wstring wCmd = wrappedCmd.toStdWString();
                std::wstring wDir = workingDir.isEmpty() ? std::wstring() : workingDir.toStdWString();

                if (CreateProcessWithTokenW(hPrimaryToken,
                                            LOGON_WITH_PROFILE,
                                            nullptr,
                                            wCmd.data(),
                                            CREATE_NO_WINDOW,
                                            nullptr,
                                            wDir.empty() ? nullptr : wDir.c_str(),
                                            &si,
                                            &pi)) {
                    launched = true;
                    DWORD waitRes = WaitForSingleObject(pi.hProcess, static_cast<DWORD>(timeoutMs));
                    if (waitRes == WAIT_TIMEOUT) {
                        TerminateProcess(pi.hProcess, 1);
                        if (errorOut) *errorOut = "Превышено время ожидания ответа Hermes Agent.";
                    } else {
                        GetExitCodeProcess(pi.hProcess, &exitCode);
                    }
                    CloseHandle(pi.hThread);
                    CloseHandle(pi.hProcess);
                } else {
                    if (errorOut) *errorOut = QString("CreateProcessWithTokenW ошибка %1").arg(GetLastError());
                }
                CloseHandle(hPrimaryToken);
            }
            CloseHandle(hShellToken);
        }
        if (hShellProc) CloseHandle(hShellProc);

        if (!launched) {
            if (errorOut && errorOut->isEmpty()) {
                *errorOut = "Не удалось понизить права (explorer.exe недоступен). Запуск Hermes от администратора заблокирован политикой безопасности.";
            }
            QFile::remove(outFile);
            return false;
        }
    } else {
        // Текущий процесс уже без прав администратора — запускаем обычным QProcess
        QProcess proc;
        if (!workingDir.isEmpty()) proc.setWorkingDirectory(workingDir);
        proc.start("cmd.exe", {"/d", "/c", QString("chcp 65001>nul & (%1) > \"%2\" 2>&1").arg(commandLine, outFile)});
        if (!proc.waitForStarted(5000)) {
            if (errorOut) *errorOut = "Не удалось запустить дочерний процесс.";
            QFile::remove(outFile);
            return false;
        }
        if (!proc.waitForFinished(timeoutMs)) {
            proc.kill();
            if (errorOut) *errorOut = "Превышено время ожидания ответа Hermes Agent.";
            QFile::remove(outFile);
            return false;
        }
        launched = true;
        exitCode = static_cast<DWORD>(proc.exitCode());
    }

    QFile f(outFile);
    if (f.open(QIODevice::ReadOnly)) {
        QString raw = QString::fromUtf8(f.readAll());
        f.close();
        // Убираем ANSI escape-последовательности для чистого вывода в чат
        raw.remove(QRegularExpression("\x1B\\[[0-9;]*[A-Za-z]"));
        if (outputOut) *outputOut = raw.trimmed();
    }
    QFile::remove(outFile);
    return launched && (exitCode == 0);
}

void HermesAgentBridge::installAsync(std::function<void(const QString& statusLine)> onProgress,
                                     std::function<void(bool ok, const QString& summary)> onFinished) {
    std::thread([onProgress, onFinished]() {
        if (onProgress) onProgress("Запуск официального установщика Hermes Agent (без прав администратора)...");
        AppLogger::log("Hermes: Старт установки Hermes Agent по требованию");

        const QString psCmd =
            "powershell.exe -NoProfile -ExecutionPolicy Bypass -Command "
            "\"& ([scriptblock]::Create((irm https://hermes-agent.nousresearch.com/install.ps1))) -SkipSetup\"";

        QString out;
        QString err;
        const bool ok = runProcessNonElevated(psCmd, QDir::homePath(), &out, 10 * 60 * 1000, &err);

        QString cfgInfo;
        syncConfigFromStereoAgent(&cfgInfo);
        installStereoTweakerSkills(nullptr);

        const HermesStatus st = detect();
        if (ok || st.installed) {
            QString msg = "Hermes Agent установлен! " + cfgInfo;
            AppLogger::log("Hermes: " + msg);
            if (onFinished) onFinished(true, msg);
        } else {
            QString detail = !err.isEmpty() ? err : out.right(300);
            if (detail.isEmpty()) detail = "Проверьте подключение к интернету (hermes-agent.nousresearch.com).";
            QString msg = "Установка Hermes Agent не завершена: " + detail;
            AppLogger::log("Hermes [ERR]: " + msg);
            if (onFinished) onFinished(false, msg);
        }
    }).detach();
}

QString HermesAgentBridge::runTask(const QString& userPrompt,
                                   const QString& windowContext,
                                   bool* okOut) {
    if (okOut) *okOut = false;
    const HermesStatus st = detect();
    if (!st.installed) {
        return "Hermes Agent ещё не установлен. Откройте вкладку «Stereo Agent → Модели» и нажмите «Установить Hermes в 1 клик».";
    }

    syncConfigFromStereoAgent(nullptr);

    QString fullPrompt = userPrompt.trimmed();
    if (!windowContext.trimmed().isEmpty()) {
        fullPrompt = QString("Контекст активного окна Windows: %1\n\nЗадача пользователя: %2")
            .arg(windowContext.trimmed(), fullPrompt);
    }
    if (safetyMode() == HermesSafetyMode::Safe) {
        fullPrompt = "[РЕЖИМ БЕЗОПАСНЫЙ: не изменяй системные файлы и реестр, только анализ, поиск, советы и скиллы]\n" + fullPrompt;
    }

    const QString cmd = QString("\"%1\" chat -q %2").arg(st.executablePath, quoteCmdArg(fullPrompt));
    QString out;
    QString err;
    const bool ok = runProcessNonElevated(cmd, QDir::homePath(), &out, 90000, &err);

    if (ok && !out.isEmpty()) {
        if (okOut) *okOut = true;
        return out;
    }
    if (!out.isEmpty()) {
        // Иногда CLI возвращает текст с ненулевым кодом или предупреждением
        if (okOut) *okOut = true;
        return out;
    }
    if (!err.isEmpty()) {
        return "Hermes Agent: " + err;
    }
    return "Hermes Agent не вернул ответ. Проверьте настройки провайдера в «Stereo Agent → Модели» и нажмите «Синхронизировать конфиг».";
}
