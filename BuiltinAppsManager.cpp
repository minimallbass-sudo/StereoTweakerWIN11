#include "BuiltinAppsManager.h"
#include "WinVersionInfo.h"
#include <windows.h>
#include <QProcess>
#include <QFileInfo>
#include <QFileIconProvider>
#include <QHash>
#include <QPainter>
#include <QPixmap>
#include <QDir>
#include <QSettings>
#include <QRegularExpression>

namespace {
    QString runPowerShell(const QString& script, int timeoutMs = 45000) {
        QProcess proc;
        QStringList args = {
            "-NoProfile",
            "-NonInteractive",
            "-Command", script
        };
        proc.start("powershell.exe", args);
        if (!proc.waitForStarted(4000)) {
            return "ERR:Не удалось запустить powershell.exe";
        }
        if (!proc.waitForFinished(timeoutMs)) {
            proc.kill();
            return "ERR:Превышено время ожидания выполнения команды";
        }
        QString stdOut = QString::fromLocal8Bit(proc.readAllStandardOutput()).trimmed();
        QString stdErr = QString::fromLocal8Bit(proc.readAllStandardError()).trimmed();
        if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
            return "ERR:" + (stdErr.isEmpty() ? stdOut : stdErr);
        }
        return stdOut;
    }

    QString oneDriveSetupPath() {
        QString win = qEnvironmentVariable("SystemRoot", "C:\\Windows");
        QString local = qEnvironmentVariable("LOCALAPPDATA");
        const QStringList candidates = {
            win + "\\System32\\OneDriveSetup.exe",
            win + "\\SysWOW64\\OneDriveSetup.exe",
            local + "\\Microsoft\\OneDrive\\Update\\OneDriveSetup.exe"
        };
        for (const QString& p : candidates) {
            if (!p.isEmpty() && QFileInfo::exists(p)) return p;
        }
        return QString();
    }

    bool isOneDriveInstalled() {
        QString local = qEnvironmentVariable("LOCALAPPDATA") + "\\Microsoft\\OneDrive\\OneDrive.exe";
        return QFileInfo::exists(local) ||
               QFileInfo::exists("C:\\Program Files\\Microsoft OneDrive\\OneDrive.exe") ||
               QFileInfo::exists("C:\\Program Files (x86)\\Microsoft OneDrive\\OneDrive.exe");
    }

    bool isEdgeInstalled() {
        return QFileInfo::exists("C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe") ||
               QFileInfo::exists("C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe");
    }

    bool isCopilotEnabled() {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\WindowsCopilot", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
            DWORD val = 0, sz = sizeof(val), type = 0;
            LONG r = RegQueryValueExW(hKey, L"TurnOffWindowsCopilot", nullptr, &type, reinterpret_cast<LPBYTE>(&val), &sz);
            RegCloseKey(hKey);
            if (r == ERROR_SUCCESS && type == REG_DWORD && val == 1) return false;
        }
        return true;
    }

    bool setCopilotPolicy(bool enable) {
        HKEY hKey = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\WindowsCopilot", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
            return false;
        }
        DWORD off = enable ? 0 : 1;
        RegSetValueExW(hKey, L"TurnOffWindowsCopilot", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&off), sizeof(off));
        RegCloseKey(hKey);

        HKEY hAdv = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hAdv, nullptr) == ERROR_SUCCESS) {
            DWORD showBtn = enable ? 1 : 0;
            RegSetValueExW(hAdv, L"ShowCopilotButton", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&showBtn), sizeof(showBtn));
            RegCloseKey(hAdv);
        }
        return true;
    }
}

QVector<BuiltinAppEntry> BuiltinAppsManager::loadApps() {
    QVector<BuiltinAppEntry> apps;
    const bool isWin10 = WinVersionInfo::current().isWin10();
    const QString osLabel = isWin10 ? "Windows 10" : "Windows 11";

    // Ключевые системные и часто запрашиваемые
    apps.append({"ms_store", "Microsoft Store (Магазин Windows)", "Официальный магазин приложений " + osLabel + " (удаление / восстановление через winget или wsreset -i)", "Система / ИИ", "*Microsoft.WindowsStore*", "9WZDNCRFJBMP", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"onedrive", "Microsoft OneDrive", "Облачная синхронизация файлов OneDrive (полное удаление / установка)", "Интернет", "", "Microsoft.OneDrive", "", BuiltinAppKind::OneDriveApp, false});
    apps.append({"edge", "Microsoft Edge", "Встроенный браузер " + osLabel + " (удаление / установка через winget)", "Интернет", "", "Microsoft.Edge", "", BuiltinAppKind::EdgeBrowser, false});
    if (!isWin10) {
        apps.append({"copilot", "Windows Copilot", "Встроенный ИИ-помощник Copilot (отключение политикой + удаление пакета)", "Система / ИИ", "*Microsoft.Copilot*", "9NHT9RB2F4HD", "", BuiltinAppKind::CopilotApp, false});
        apps.append({"recall_ai", "Microsoft Recall / Windows AI", "Пакеты локальных ИИ-компонентов и Recall (если установлены)", "Система / ИИ", "*MicrosoftWindows.Client.AIX*", "", "", BuiltinAppKind::AppxStoreApp, false});
    } else {
        apps.append({"cortana_w10", "Cortana (Windows 10)", "Голосовой помощник Cortana для Windows 10 (полное удаление пакета)", "Система / ИИ", "*Microsoft.549981C3F5F10*", "9NFFX4SZZ23L", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"mixed_reality_w10", "Портал смешанной реальности (Mixed Reality)", "Встроенное VR/AR-приложение Windows 10", "Система / ИИ", "*Microsoft.MixedReality.Portal*", "9NG1H8B3ZC7M", "", BuiltinAppKind::AppxStoreApp, false});
    }

    // Игры / Xbox
    apps.append({"xbox_app", "Xbox", "Приложение Xbox и Game Pass", "Игры / Xbox", "*Microsoft.GamingApp*", "9MV0B5HZVK9Z", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"xbox_gamebar", "Xbox Game Bar", "Игровой оверлей (Win + G) для записи и FPS", "Игры / Xbox", "*Microsoft.XboxGamingOverlay*", "9NZKPSTSNW4P", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"xbox_identity", "Xbox Identity Provider", "Авторизация Xbox Live для игр из Store", "Игры / Xbox", "*Microsoft.XboxIdentityProvider*", "9WZDNCRD1HKW", "", BuiltinAppKind::AppxStoreApp, false});
    if (isWin10) {
        apps.append({"xbox_companion_w10", "Компаньон консоли Xbox (Win 10)", "Классическое приложение Xbox Console Companion в Windows 10", "Игры / Xbox", "*Microsoft.XboxApp*", "9WZDNCRFJBD8", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"solitaire_w10", "Microsoft Solitaire Collection", "Предустановленный сборник пасьянсов Windows 10", "Игры / Xbox", "*Microsoft.MicrosoftSolitaireCollection*", "9WZDNCRFHWD2", "", BuiltinAppKind::AppxStoreApp, false});
    }

    // Мультимедиа
    apps.append({"photos", "Фотографии Windows", "Стандартный просмотрщик фото и видео", "Мультимедиа", "*Microsoft.Windows.Photos*", "9WZDNCRFJBH4", "", BuiltinAppKind::AppxStoreApp, false});
    if (!isWin10) {
        apps.append({"paint", "Paint (новый)", "Графический редактор Windows 11", "Мультимедиа", "*Microsoft.Paint*", "9PCFS5B6T72H", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"clipchamp", "Microsoft Clipchamp", "Встроенный облачный видеоредактор", "Мультимедиа", "*Clipchamp*", "9P1J8S7CCW2L", "", BuiltinAppKind::AppxStoreApp, false});
    } else {
        apps.append({"paint3d_w10", "Paint 3D (Windows 10)", "Встроенный 3D-редактор Paint 3D", "Мультимедиа", "*Microsoft.MSPaint*", "9NBLGGH5FV99", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"viewer3d_w10", "Средство просмотра 3D (3D Viewer)", "Просмотр 3D-моделей Windows 10", "Мультимедиа", "*Microsoft.Microsoft3DViewer*", "9NBLGGH42THS", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"print3d_w10", "Print 3D (Windows 10)", "Подготовка моделей к 3D-печати", "Мультимедиа", "*Microsoft.Print3D*", "", "", BuiltinAppKind::AppxStoreApp, false});
    }
    apps.append({"snipping_tool", isWin10 ? "Набросок на фрагменте экрана" : "Ножницы и запись экрана", "Скриншоты и разметка экрана", "Мультимедиа", "*Microsoft.ScreenSketch*", "9MZ95KL8MR0L", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"camera", "Камера Windows", "Работа с веб-камерой", "Мультимедиа", "*Microsoft.WindowsCamera*", "9WZDNCRFJBBG", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"movies_tv", "Кино и ТВ", "Видеоплеер " + osLabel, "Мультимедиа", "*ZuneVideo*", "9WZDNCRFJ3P2", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"media_player_new", isWin10 ? "Музыка Groove (Windows 10)" : "Медиаплеер (новый)", isWin10 ? "Стандартный аудиоплеер Groove Music" : "Современный аудио/видео плеер Win 11", "Мультимедиа", "*Microsoft.ZuneMusic*", "9WZDNCRFJ3PT", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"soundrecorder", "Звукозапись (Sound Recorder)", "Диктофон " + osLabel, "Мультимедиа", "*WindowsSoundRecorder*", "9WZDNCRFHWKN", "", BuiltinAppKind::AppxStoreApp, false});

    // Утилиты и офис
    if (!isWin10) {
        apps.append({"notepad", "Блокнот (Notepad)", "Новый Блокнот с вкладками Windows 11", "Утилиты", "*Microsoft.WindowsNotepad*", "9MSMLRH6LZF3", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"devhome", "Dev Home", "Панель разработчика Microsoft", "Утилиты", "*Microsoft.Windows.DevHome*", "9N8MHTPHNGVV", "", BuiltinAppKind::AppxStoreApp, false});
    } else {
        apps.append({"onenote_w10", "OneNote для Windows 10", "Встроенный блокнот заметок Microsoft OneNote", "Утилиты", "*Microsoft.Office.OneNote*", "", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"office_hub_w10", "Microsoft Office Hub (Get Office)", "Предустановленный хаб Microsoft 365 / Office", "Утилиты", "*Microsoft.MicrosoftOfficeHub*", "9WZDNCRD29V9", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"wallet_w10", "Microsoft Wallet (Кошелёк)", "Встроенный платёжный сервис Windows 10", "Утилиты", "*Microsoft.Wallet*", "", "", BuiltinAppKind::AppxStoreApp, false});
    }
    apps.append({"terminal", "Терминал Windows", "Современная консоль PowerShell/CMD", "Утилиты", "*Microsoft.WindowsTerminal*", "Microsoft.WindowsTerminal", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"calculator", "Калькулятор Windows", "Стандартный калькулятор", "Утилиты", "*Microsoft.WindowsCalculator*", "9WZDNCRFHVN5", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"clock", "Часы (Alarms & Clock)", "Будильник, таймер и фокус-сессии", "Утилиты", "*Microsoft.WindowsAlarms*", "9WZDNCRFJ3PR", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"sticky_notes", "Записки (Sticky Notes)", "Стикеры на рабочем столе", "Утилиты", "*Microsoft.MicrosoftStickyNotes*", "9NBLGGH4QGHW", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"power_automate", "Power Automate Desktop", "Автоматизация рутинных действий", "Утилиты", "*Microsoft.PowerAutomateDesktop*", "9NFTCH6J7FHV", "", BuiltinAppKind::AppxStoreApp, false});

    // Интернет, связь и лишнее
    if (isWin10) {
        apps.append({"mail_w10", "Почта и Календарь (Windows 10)", "Классическое UWP-приложение «Почта и Календарь»", "Интернет", "*microsoft.windowscommunicationsapps*", "9WZDNCRFHVQM", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"people_w10", "Люди (Microsoft People)", "Контакты и панель «Люди» в Windows 10", "Интернет", "*Microsoft.People*", "9NBLGGH10PG8", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"skype_w10", "Skype (встроенный)", "Предустановленный Skype из Microsoft Store", "Интернет", "*Microsoft.SkypeApp*", "9WZDNCRFJ364", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"messaging_w10", "Сообщения (Microsoft Messaging)", "Встроенный клиент SMS/сообщений Windows 10", "Интернет", "*Microsoft.Messaging*", "9WZDNCRFJBQ6", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"oneconnect_w10", "Мобильные планы (OneConnect)", "Подключение мобильного интернета Windows 10", "Интернет", "*Microsoft.OneConnect*", "", "", BuiltinAppKind::AppxStoreApp, false});
    } else {
        apps.append({"mail_calendar", "Outlook / Почта и Календарь", "Встроенный почтовый клиент Windows 11", "Интернет", "*OutlookForWindows*", "9NRX6320RG2B", "", BuiltinAppKind::AppxStoreApp, false});
        apps.append({"teams", "Microsoft Teams", "Корпоративный чат и звонки", "Интернет", "*MSTeams*", "XP8BT8DW290MPQ", "", BuiltinAppKind::AppxStoreApp, false});
    }
    apps.append({"phone_link", isWin10 ? "Ваш телефон (Your Phone)" : "Связь с телефоном", "Синхронизация уведомлений и SMS со смартфоном", "Интернет", "*Microsoft.YourPhone*", "9NMPJ99VJBWV", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"maps", "Карты Windows", "Стандартное приложение карт", "Интернет", "*WindowsMaps*", "9WZDNCRFHVJL", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"weather", "Погода (MSN)", "Погода и новости", "Интернет", "*BingWeather*", "9WZDNCRFHV9K", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"news", "Новости (Microsoft Start)", "Лента новостей Microsoft", "Интернет", "*BingNews*", "9WZDNCRFHVFW", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"tips", "Советы (Get Started)", "Обучающие карточки Windows", "Утилиты", "*Microsoft.Getstarted*", "9WZDNCRFJ3Q2", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"feedback", "Центр отзывов (Feedback Hub)", "Отправка отзывов в Microsoft", "Утилиты", "*WindowsFeedbackHub*", "9NBLGGH4R32N", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"get_help", "Техническая поддержка (Get Help)", "Встроенная справка Microsoft", "Утилиты", "*Microsoft.GetHelp*", "9PKDZBMV1H3T", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"quick_assist", "Быстрая помощь (Quick Assist)", "Удалённая помощь Windows", "Утилиты", "*QuickAssist*", "9P7BP5VNWKX5", "", BuiltinAppKind::AppxStoreApp, false});

    // Дополнительные компоненты Windows
    apps.append({"mediaplayer", "Windows Media Player (старый)", "Классический компонент проигрывателя", "Компоненты Windows", "", "", "WindowsMediaPlayer", BuiltinAppKind::OptionalFeature, false});
    if (isWin10) {
        apps.append({"ie11_w10", "Internet Explorer 11 (Windows 10)", "Устаревший встроенный браузер IE11 (компонент Windows 10)", "Компоненты Windows", "", "", "Internet-Explorer-Optional-amd64", BuiltinAppKind::OptionalFeature, false});
    }
    if (WinVersionInfo::current().hasWordPadFeature() || isWin10) {
        apps.append({"wordpad", "WordPad", "Встроенный текстовый редактор (Windows 10 и Win 11 21H2–23H2)", "Компоненты Windows", "", "", "Microsoft-Windows-WordPad-FoD", BuiltinAppKind::OptionalFeature, false});
    }

    // Проверка фактического состояния одним PowerShell-запросом
    QString checkScript = "$pkgs = Get-AppxPackage -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Name; $out = @(); ";
    for (const auto& a : apps) {
        if (a.kind == BuiltinAppKind::AppxStoreApp || a.kind == BuiltinAppKind::CopilotApp) {
            if (!a.appxFilter.isEmpty()) {
                QString pat = a.appxFilter;
                checkScript += QString("$m = ($pkgs -like '%1').Count -gt 0; $out += '%2=' + ($(if($m){'1'}else{'0'})); ").arg(pat, a.id);
            }
        } else if (a.kind == BuiltinAppKind::OptionalFeature) {
            checkScript += QString("$f = Get-WindowsOptionalFeature -Online -FeatureName '%1' -ErrorAction SilentlyContinue; $out += '%2=' + ($(if($f -and $f.State -eq 'Enabled'){'1'}else{'0'})); ").arg(a.optionalFeature, a.id);
        }
    }
    checkScript += "$out -join ';'";

    QString res = runPowerShell(checkScript, 35000);
    if (!res.startsWith("ERR:")) {
        for (const QString& token : res.split(';', Qt::SkipEmptyParts)) {
            int eq = token.indexOf('=');
            if (eq <= 0) continue;
            QString key = token.left(eq);
            bool active = (token.mid(eq + 1).trimmed() == "1");
            for (auto& a : apps) {
                if (a.id == key) a.installedOrEnabled = active;
            }
        }
    }

    for (auto& a : apps) {
        if (a.kind == BuiltinAppKind::OneDriveApp) a.installedOrEnabled = isOneDriveInstalled();
        else if (a.kind == BuiltinAppKind::EdgeBrowser) a.installedOrEnabled = isEdgeInstalled();
        else if (a.kind == BuiltinAppKind::CopilotApp) a.installedOrEnabled = a.installedOrEnabled || isCopilotEnabled();

        QSettings st("StereoTipLab", "StereoTweaker");
        bool isFrozen = st.value("BuiltinFrozen/" + a.id, false).toBool();
        if (!a.installedOrEnabled) {
            a.state = BuiltinAppState::Removed;
        } else if (isFrozen) {
            a.state = BuiltinAppState::Frozen;
        } else {
            a.state = BuiltinAppState::Installed;
        }
    }
    return apps;
}

bool BuiltinAppsManager::setAppState(BuiltinAppEntry& app, BuiltinAppState targetState,
                                     ProgressFn onProgress, QString* outputOrError) {
    auto report = [&](int pct, const QString& st) {
        if (onProgress) onProgress(qBound(0, pct, 100), st);
    };
    QSettings st("StereoTipLab", "StereoTweaker");

    // === 1. РЕЖИМ «ЗАМОРОЖЕН» (быстро, без удаления пакетов) ===
    if (targetState == BuiltinAppState::Frozen) {
        report(25, "Заморозка фоновых процессов «" + app.title + "»…");
        if (!app.installedOrEnabled) {
            if (outputOrError) *outputOrError = "Сначала установите «" + app.title + "», чтобы заморозить его.";
            return false;
        }
        if (app.kind == BuiltinAppKind::OneDriveApp) {
            QProcess::execute("taskkill", {"/f", "/im", "OneDrive.exe"});
            runPowerShell("New-Item -Path 'HKLM:\\SOFTWARE\\Policies\\Microsoft\\Windows\\OneDrive' -Force | Out-Null; Set-ItemProperty -Path 'HKLM:\\SOFTWARE\\Policies\\Microsoft\\Windows\\OneDrive' -Name 'DisableFileSyncNGSC' -Type DWord -Value 1", 10000);
        } else if (app.kind == BuiltinAppKind::EdgeBrowser) {
            QProcess::execute("taskkill", {"/f", "/im", "msedge.exe"});
            runPowerShell("New-Item -Path 'HKLM:\\SOFTWARE\\Policies\\Microsoft\\Edge' -Force | Out-Null; Set-ItemProperty -Path 'HKLM:\\SOFTWARE\\Policies\\Microsoft\\Edge' -Name 'StartupBoostEnabled' -Type DWord -Value 0; Set-ItemProperty -Path 'HKLM:\\SOFTWARE\\Policies\\Microsoft\\Edge' -Name 'BackgroundModeEnabled' -Type DWord -Value 0", 10000);
        } else if (app.kind == BuiltinAppKind::CopilotApp) {
            setCopilotPolicy(false);
        } else if (app.kind == BuiltinAppKind::AppxStoreApp && !app.appxFilter.isEmpty()) {
            QString ps = QString(
                "Get-AppxPackage -Name '%1' -ErrorAction SilentlyContinue | ForEach-Object { "
                "  $p = 'HKCU:\\Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications\\' + $_.PackageFamilyName; "
                "  New-Item -Path $p -Force -ErrorAction SilentlyContinue | Out-Null; "
                "  Set-ItemProperty -Path $p -Name 'Disabled' -Type DWord -Value 1 -ErrorAction SilentlyContinue; "
                "  Set-ItemProperty -Path $p -Name 'DisabledByUser' -Type DWord -Value 1 -ErrorAction SilentlyContinue; "
                "}").arg(app.appxFilter);
            runPowerShell(ps, 12000);
        }
        st.setValue("BuiltinFrozen/" + app.id, true);
        st.sync();
        app.state = BuiltinAppState::Frozen;
        report(100, "Заморожено");
        if (outputOrError) *outputOrError = QString("❄ «%1» заморожен (фоновая работа и автозапуск остановлены, пакет сохранён).").arg(app.title);
        return true;
    }

    // === 2. РАЗМОРОЗКА (если был Заморожен и выбран Установлен) ===
    if (targetState == BuiltinAppState::Installed && app.state == BuiltinAppState::Frozen && app.installedOrEnabled) {
        report(40, "Разморозка «" + app.title + "»…");
        if (app.kind == BuiltinAppKind::OneDriveApp) {
            runPowerShell("Remove-ItemProperty -Path 'HKLM:\\SOFTWARE\\Policies\\Microsoft\\Windows\\OneDrive' -Name 'DisableFileSyncNGSC' -ErrorAction SilentlyContinue", 8000);
        } else if (app.kind == BuiltinAppKind::EdgeBrowser) {
            runPowerShell("Remove-ItemProperty -Path 'HKLM:\\SOFTWARE\\Policies\\Microsoft\\Edge' -Name 'StartupBoostEnabled' -ErrorAction SilentlyContinue; Remove-ItemProperty -Path 'HKLM:\\SOFTWARE\\Policies\\Microsoft\\Edge' -Name 'BackgroundModeEnabled' -ErrorAction SilentlyContinue", 8000);
        } else if (app.kind == BuiltinAppKind::CopilotApp) {
            setCopilotPolicy(true);
        } else if (app.kind == BuiltinAppKind::AppxStoreApp && !app.appxFilter.isEmpty()) {
            QString ps = QString(
                "Get-AppxPackage -Name '%1' -ErrorAction SilentlyContinue | ForEach-Object { "
                "  $p = 'HKCU:\\Software\\Microsoft\\Windows\\CurrentVersion\\BackgroundAccessApplications\\' + $_.PackageFamilyName; "
                "  Set-ItemProperty -Path $p -Name 'Disabled' -Type DWord -Value 0 -ErrorAction SilentlyContinue; "
                "  Set-ItemProperty -Path $p -Name 'DisabledByUser' -Type DWord -Value 0 -ErrorAction SilentlyContinue; "
                "}").arg(app.appxFilter);
            runPowerShell(ps, 10000);
        }
        st.remove("BuiltinFrozen/" + app.id);
        st.sync();
        app.state = BuiltinAppState::Installed;
        report(100, "Активно");
        if (outputOrError) *outputOrError = QString("🟢 «%1» разморожен и снова активен.").arg(app.title);
        return true;
    }

    // === 3. ПОЛНОЕ УДАЛЕНИЕ (Removed) — чётко и быстро ===
    if (targetState == BuiltinAppState::Removed) {
        st.remove("BuiltinFrozen/" + app.id);
        st.sync();
        report(20, "Удаление «" + app.title + "»…");

        if (app.kind == BuiltinAppKind::OneDriveApp) {
            {
                QProcess tk;
                tk.start("taskkill.exe", {"/f", "/im", "OneDrive.exe"});
                tk.waitForFinished(5000);
            }
            report(40, "Деинсталляция OneDrive…");
            QString setup = oneDriveSetupPath();
            if (!setup.isEmpty()) {
                QProcess uninst;
                uninst.start(setup, {"/uninstall"});
                if (uninst.waitForStarted(5000)) {
                    if (!uninst.waitForFinished(60000)) {
                        uninst.kill();
                        uninst.waitForFinished(3000);
                    }
                }
            }
            if (isOneDriveInstalled()) {
                report(70, "Дополнительное удаление OneDrive через winget…");
                runPowerShell("winget uninstall --id Microsoft.OneDrive --silent --accept-source-agreements 2>$null", 45000);
            }
            report(88, "Очистка автозапуска OneDrive…");
            runPowerShell(
                "Remove-ItemProperty -Path 'HKCU:\\Software\\Microsoft\\Windows\\CurrentVersion\\Run' -Name 'OneDrive' -ErrorAction SilentlyContinue; "
                "Remove-ItemProperty -Path 'HKLM:\\Software\\Microsoft\\Windows\\CurrentVersion\\Run' -Name 'OneDrive' -ErrorAction SilentlyContinue",
                8000);
            bool stillThere = isOneDriveInstalled();
            app.installedOrEnabled = stillThere;
            app.state = stillThere ? BuiltinAppState::Installed : BuiltinAppState::Removed;
            report(100, stillThere ? "Требуется перезагрузка" : "Удалён");
            if (outputOrError) {
                *outputOrError = stillThere
                    ? "⚠ Деинсталляция OneDrive выполнена, но часть файлов занята — перезагрузите ПК или повторите."
                    : "🔴 OneDrive полностью удалён.";
            }
            return !stillThere;
        }

        if (app.kind == BuiltinAppKind::EdgeBrowser) {
            QProcess::execute("taskkill", {"/f", "/im", "msedge.exe"});
            report(50, "Удаление Microsoft Edge…");
            QString script =
                "$edge = Get-ChildItem 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\*\\Installer\\setup.exe' -ErrorAction SilentlyContinue | Select-Object -First 1; "
                "if ($edge) { Start-Process -FilePath $edge.FullName -ArgumentList '--uninstall','--system-level','--verbose-logging','--force-uninstall' -Wait } "
                "else { winget uninstall --id Microsoft.Edge --silent --accept-source-agreements 2>$null }";
            runPowerShell(script, 90000);
            app.installedOrEnabled = false;
            app.state = BuiltinAppState::Removed;
            report(100, "Удалён");
            if (outputOrError) *outputOrError = "🔴 Microsoft Edge удалён.";
            return true;
        }

        if (app.kind == BuiltinAppKind::CopilotApp) {
            setCopilotPolicy(false);
            report(60, "Удаление пакетов Copilot…");
            runPowerShell("Get-AppxPackage -Name '*Microsoft.Copilot*' -AllUsers -ErrorAction SilentlyContinue | Remove-AppxPackage -AllUsers -ErrorAction SilentlyContinue; Get-AppxProvisionedPackage -Online -ErrorAction SilentlyContinue | Where-Object { $_.DisplayName -like '*Copilot*' } | Remove-AppxProvisionedPackage -Online -ErrorAction SilentlyContinue", 45000);
            app.installedOrEnabled = false;
            app.state = BuiltinAppState::Removed;
            report(100, "Удалён");
            if (outputOrError) *outputOrError = "🔴 Windows Copilot отключён и удалён.";
            return true;
        }

        if (app.kind == BuiltinAppKind::AppxStoreApp) {
            report(45, "Удаление Appx-пакетов «" + app.title + "»…");
            QString ps = QString(
                "Get-AppxPackage -Name '%1' -ErrorAction SilentlyContinue | Remove-AppxPackage -ErrorAction SilentlyContinue; "
                "Get-AppxPackage -Name '%1' -AllUsers -ErrorAction SilentlyContinue | Remove-AppxPackage -AllUsers -ErrorAction SilentlyContinue; "
                "Get-AppxProvisionedPackage -Online -ErrorAction SilentlyContinue | Where-Object { $_.DisplayName -like '%1' -or $_.PackageName -like '%1' } | Remove-AppxProvisionedPackage -Online -ErrorAction SilentlyContinue"
            ).arg(app.appxFilter);
            runPowerShell(ps, 60000);
            app.installedOrEnabled = false;
            app.state = BuiltinAppState::Removed;
            report(100, "Удалён");
            if (outputOrError) *outputOrError = QString("🔴 «%1» удалён для всех пользователей.").arg(app.title);
            return true;
        }

        // OptionalFeature
        report(50, "Отключение компонента Windows…");
        QString res = runPowerShell(QString("Disable-WindowsOptionalFeature -Online -FeatureName '%1' -NoRestart -ErrorAction SilentlyContinue").arg(app.optionalFeature), 60000);
        Q_UNUSED(res);
        app.installedOrEnabled = false;
        app.state = BuiltinAppState::Removed;
        report(100, "Удалён");
        if (outputOrError) *outputOrError = QString("🔴 Компонент «%1» отключён.").arg(app.title);
        return true;
    }

    // === 4. ТИХАЯ УСТАНОВКА ИЗ РЕЖИМА «УДАЛЁН» → «УСТАНОВЛЕН» С ЖИВЫМ % ПРОГРЕССА ===
    st.remove("BuiltinFrozen/" + app.id);
    st.sync();
    report(8, "Подготовка тихой установки «" + app.title + "»…");

    QString wgId = app.wingetId;
    if (app.kind == BuiltinAppKind::OneDriveApp) wgId = "Microsoft.OneDrive";
    else if (app.kind == BuiltinAppKind::EdgeBrowser) wgId = "Microsoft.Edge";
    else if (app.kind == BuiltinAppKind::CopilotApp) { setCopilotPolicy(true); wgId = "9NHT9RB2F4HD"; }

    if (app.kind == BuiltinAppKind::OptionalFeature) {
        report(35, "Включение компонента Windows…");
        runPowerShell(QString("Enable-WindowsOptionalFeature -Online -FeatureName '%1' -NoRestart -ErrorAction SilentlyContinue").arg(app.optionalFeature), 90000);
        app.installedOrEnabled = true;
        app.state = BuiltinAppState::Installed;
        report(100, "Установлен");
        if (outputOrError) *outputOrError = QString("🟢 Компонент «%1» включён.").arg(app.title);
        return true;
    }

    if (app.id == "ms_store") {
        report(40, "Восстановление Microsoft Store (wsreset -i)…");
        QProcess::startDetached("wsreset.exe", {"-i"});
        Sleep(1200);
        app.installedOrEnabled = true;
        app.state = BuiltinAppState::Installed;
        report(100, "Установлен");
        if (outputOrError) *outputOrError = "🟢 Запущено тихое восстановление Microsoft Store (wsreset -i).";
        return true;
    }

    if (!wgId.isEmpty()) {
        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        QStringList args = {"install", "--id", wgId, "--exact", "--silent",
                            "--accept-source-agreements", "--accept-package-agreements", "--disable-interactivity"};
        proc.start("winget.exe", args);
        if (proc.waitForStarted(6000)) {
            int curPct = 12;
            report(curPct, "Загрузка «" + app.title + "»…");
            QRegularExpression rePct("(\\d{1,3})\\s*%");
            while (!proc.waitForFinished(350)) {
                QString chunk = QString::fromUtf8(proc.readAll());
                auto it = rePct.globalMatch(chunk);
                int parsed = -1;
                while (it.hasNext()) {
                    int v = it.next().captured(1).toInt();
                    if (v >= 0 && v <= 100) parsed = v;
                }
                if (parsed > curPct) curPct = qMin(96, parsed);
                else if (curPct < 88) curPct += 3;
                report(curPct, QString("Установка «%1» (%2%)…").arg(app.title).arg(curPct));
            }
            int rc = proc.exitCode();
            if (rc == 0) {
                app.installedOrEnabled = true;
                app.state = BuiltinAppState::Installed;
                report(100, "Установлен");
                if (outputOrError) *outputOrError = QString("🟢 «%1» тихо установлен.").arg(app.title);
                return true;
            }
        }
    }

    // Резерв: если winget не сработал — пробуем перерегистрировать системный AppxManifest
    if (app.kind == BuiltinAppKind::AppxStoreApp && !app.appxFilter.isEmpty()) {
        report(65, "Восстановление системного пакета Appx…");
        runPowerShell(QString("Get-AppxPackage -AllUsers -Name '%1' | ForEach-Object { Add-AppxPackage -DisableDevelopmentMode -Register ($_.InstallLocation + '\\AppXManifest.xml') -ErrorAction SilentlyContinue }").arg(app.appxFilter), 45000);
        app.installedOrEnabled = true;
        app.state = BuiltinAppState::Installed;
        report(100, "Установлен");
        if (outputOrError) *outputOrError = QString("🟢 «%1» восстановлен.").arg(app.title);
        return true;
    }

    if (outputOrError) *outputOrError = QString("Не удалось установить «%1» (проверьте интернет и winget).").arg(app.title);
    return false;
}

bool BuiltinAppsManager::setAppPresent(BuiltinAppEntry& app, bool present, QString* outputOrError) {
    return setAppState(app, present ? BuiltinAppState::Installed : BuiltinAppState::Removed, nullptr, outputOrError);
}

QIcon BuiltinAppsManager::iconForApp(const BuiltinAppEntry& app) {
    static QHash<QString, QIcon> cache;
    if (cache.contains(app.id)) return cache.value(app.id);

    static QFileIconProvider provider;
    auto tryExe = [&](const QString& path) -> QIcon {
        if (!path.isEmpty() && QFileInfo::exists(path)) {
            QIcon ic = provider.icon(QFileInfo(path));
            if (!ic.isNull()) return ic;
        }
        return QIcon();
    };

    QString pf = qEnvironmentVariable("ProgramFiles", "C:\\Program Files");
    QString pf86 = qEnvironmentVariable("ProgramFiles(x86)", "C:\\Program Files (x86)");
    QString local = qEnvironmentVariable("LOCALAPPDATA");
    QString win = qEnvironmentVariable("WINDIR", "C:\\Windows");

    QIcon real;
    if (app.id == "edge") real = tryExe(pf86 + "\\Microsoft\\Edge\\Application\\msedge.exe");
    else if (app.id == "onedrive") {
        real = tryExe(local + "\\Microsoft\\OneDrive\\OneDrive.exe");
        if (real.isNull()) real = tryExe(pf + "\\Microsoft OneDrive\\OneDrive.exe");
    } else if (app.id == "notepad") real = tryExe(win + "\\System32\\notepad.exe");
    else if (app.id == "calculator") real = tryExe(win + "\\System32\\calc.exe");
    else if (app.id == "paint") real = tryExe(win + "\\System32\\mspaint.exe");
    else if (app.id == "snipping_tool") real = tryExe(win + "\\System32\\SnippingTool.exe");
    else if (app.id == "terminal") real = tryExe(local + "\\Microsoft\\WindowsApps\\wt.exe");
    else if (app.id == "ms_store") real = tryExe(win + "\\System32\\wsreset.exe");
    else if (app.id == "quick_assist") real = tryExe(win + "\\System32\\quickassist.exe");
    else if (app.id == "media_player_legacy") real = tryExe(pf + "\\Windows Media Player\\wmplayer.exe");

    // Пробуем найти реальный Logo PNG в Appx-директории C:\Program Files\WindowsApps
    if (real.isNull() && !app.appxFilter.isEmpty()) {
        QString filterClean = app.appxFilter;
        filterClean.remove('*');
        QDir appsDir("C:\\Program Files\\WindowsApps");
        if (appsDir.exists()) {
            const QStringList matches = appsDir.entryList({app.appxFilter}, QDir::Dirs | QDir::NoDotAndDotDot);
            if (!matches.isEmpty()) {
                QDir pkgDir(appsDir.filePath(matches.first()) + "\\Assets");
                if (pkgDir.exists()) {
                    const QStringList pngs = pkgDir.entryList({"*Square44x44Logo*.png", "*AppList*.png", "*StoreLogo*.png"}, QDir::Files);
                    for (const QString& png : pngs) {
                        QPixmap pm(pkgDir.filePath(png));
                        if (!pm.isNull()) { real = QIcon(pm); break; }
                    }
                }
            }
        }
        Q_UNUSED(filterClean);
    }

    if (real.isNull()) {
        // Чёткая цветная иконка Fluent в качестве красивого фолбэка
        QPixmap pm(36, 36);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        QColor c("#60CDFF");
        if (app.category.contains("Игры")) c = QColor("#6CCB5F");
        else if (app.category.contains("ИИ")) c = QColor("#B4A0FF");
        else if (app.category.contains("Мультимедиа")) c = QColor("#FF9F43");
        else if (app.category.contains("Интернет")) c = QColor("#4FA3FF");
        else if (app.category.contains("Компонент")) c = QColor("#FCE100");
        p.setBrush(c);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(2, 2, 32, 32), 9, 9);
        p.setPen(QColor("#0F172A"));
        p.setFont(QFont("Segoe UI", 13, QFont::Bold));
        QString letter = app.title.trimmed().isEmpty() ? "W" : app.title.trimmed().left(1).toUpper();
        p.drawText(pm.rect(), Qt::AlignCenter, letter);
        real = QIcon(pm);
    }

    cache.insert(app.id, real);
    return real;
}

QVector<BuiltinAppProfile> BuiltinAppsManager::profiles() {
    return {
        {
            "gamer", "🎮 Геймер",
            "Убирает Copilot, OneDrive, Новости, Погоду, Карты, Советы, Clipchamp, Teams, Power Automate, Feedback. Оставляет Store, Xbox, Game Bar, Терминал и базовые утилиты.",
            {"copilot", "onedrive", "news", "weather", "maps", "tips", "clipchamp", "teams", "power_automate", "feedback", "get_help", "quick_assist"},
            {"ms_store", "xbox_app", "xbox_gamebar", "xbox_identity", "terminal", "calculator", "notepad", "snipping_tool", "photos"}
        },
        {
            "editor", "🎬 Монтажёр / Видео",
            "Убирает Copilot, Xbox, Новости, Погоду, Карты, Советы, Teams, Feedback. Оставляет Фотографии, Clipchamp, Звукозапись, Ножницы, Store и Терминал.",
            {"copilot", "xbox_app", "xbox_gamebar", "news", "weather", "maps", "tips", "teams", "feedback", "get_help", "quick_assist", "power_automate"},
            {"ms_store", "photos", "clipchamp", "soundrecorder", "snipping_tool", "media_player_new", "terminal", "calculator"}
        },
        {
            "artist", "🎨 Художник / Дизайнер",
            "Убирает Xbox, Copilot, Новости, Погоду, Карты, Советы, Feedback, Power Automate. Оставляет Paint, Фотографии, Ножницы, Записки, Store и OneDrive.",
            {"copilot", "xbox_app", "xbox_gamebar", "news", "weather", "maps", "tips", "feedback", "get_help", "power_automate"},
            {"ms_store", "paint", "photos", "snipping_tool", "sticky_notes", "onedrive", "calculator"}
        },
        {
            "minimal", "⚡ Максимум скорости (Минимализм)",
            "Удаляет почти весь лишний софт (OneDrive, Copilot, Xbox, Новости, Погоду, Карты, Teams, Clipchamp, Советы, Feedback, Power Automate, Помощь). Оставляет Store, Терминал, Блокнот и Калькулятор.",
            {"onedrive", "copilot", "recall_ai", "xbox_app", "xbox_gamebar", "news", "weather", "maps", "tips", "teams", "clipchamp", "feedback", "get_help", "quick_assist", "power_automate", "mail_calendar", "phone_link"},
            {"ms_store", "terminal", "notepad", "calculator", "snipping_tool"}
        },
        {
            "office", "💼 Офис / Учёба",
            "Убирает Xbox, Новости, Советы, Feedback, Clipchamp. Оставляет Outlook, OneDrive, Teams, Edge, Записки, Ножницы, Калькулятор и Блокнот.",
            {"xbox_app", "xbox_gamebar", "news", "tips", "feedback", "clipchamp"},
            {"ms_store", "onedrive", "mail_calendar", "teams", "edge", "sticky_notes", "snipping_tool", "calculator", "notepad"}
        }
    };
}

int BuiltinAppsManager::applyProfile(const QString& profileId, QString* summaryOut) {
    const auto allProfiles = profiles();
    BuiltinAppProfile chosen;
    bool found = false;
    for (const auto& p : allProfiles) {
        if (p.id == profileId) {
            chosen = p;
            found = true;
            break;
        }
    }
    if (!found) {
        if (summaryOut) *summaryOut = "Профиль не найден.";
        return 0;
    }

    auto apps = loadApps();
    int removed = 0;
    for (auto& a : apps) {
        if (chosen.removeIds.contains(a.id) && a.installedOrEnabled) {
            if (setAppPresent(a, false, nullptr)) removed++;
        }
    }
    if (summaryOut) {
        *summaryOut = QString("Профиль «%1» применён: удалено/отключено %2 лишних программ.").arg(chosen.titleRu).arg(removed);
    }
    return removed;
}
