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

namespace {
    QString runPowerShell(const QString& script, int timeoutMs = 45000) {
        QProcess proc;
        QStringList args = {
            "-NoProfile",
            "-NonInteractive",
            "-ExecutionPolicy", "Bypass",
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
        QString p1 = win + "\\System32\\OneDriveSetup.exe";
        if (QFileInfo::exists(p1)) return p1;
        QString p2 = win + "\\SysWOW64\\OneDriveSetup.exe";
        if (QFileInfo::exists(p2)) return p2;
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

    // Ключевые системные и часто запрашиваемые
    apps.append({"ms_store", "Microsoft Store (Магазин Windows)", "Официальный магазин приложений Windows 11 (удаление / восстановление через winget или wsreset -i)", "Система / ИИ", "*Microsoft.WindowsStore*", "9WZDNCRFJBMP", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"onedrive", "Microsoft OneDrive", "Облачная синхронизация файлов OneDrive (полное удаление / установка)", "Интернет", "", "Microsoft.OneDrive", "", BuiltinAppKind::OneDriveApp, false});
    apps.append({"edge", "Microsoft Edge", "Встроенный браузер Windows 11 (удаление / установка через winget)", "Интернет", "", "Microsoft.Edge", "", BuiltinAppKind::EdgeBrowser, false});
    apps.append({"copilot", "Windows Copilot", "Встроенный ИИ-помощник Copilot (отключение политикой + удаление пакета)", "Система / ИИ", "*Microsoft.Copilot*", "9NHT9RB2F4HD", "", BuiltinAppKind::CopilotApp, false});
    apps.append({"recall_ai", "Microsoft Recall / Windows AI", "Пакеты локальных ИИ-компонентов и Recall (если установлены)", "Система / ИИ", "*MicrosoftWindows.Client.AIX*", "", "", BuiltinAppKind::AppxStoreApp, false});

    // Игры / Xbox
    apps.append({"xbox_app", "Xbox", "Приложение Xbox и Game Pass", "Игры / Xbox", "*Microsoft.GamingApp*", "9MV0B5HZVK9Z", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"xbox_gamebar", "Xbox Game Bar", "Игровой оверлей (Win + G) для записи и FPS", "Игры / Xbox", "*Microsoft.XboxGamingOverlay*", "9NZKPSTSNW4P", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"xbox_identity", "Xbox Identity Provider", "Авторизация Xbox Live для игр из Store", "Игры / Xbox", "*Microsoft.XboxIdentityProvider*", "9WZDNCRD1HKW", "", BuiltinAppKind::AppxStoreApp, false});

    // Мультимедиа
    apps.append({"photos", "Фотографии Windows", "Стандартный просмотрщик фото и видео", "Мультимедиа", "*Microsoft.Windows.Photos*", "9WZDNCRFJBH4", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"paint", "Paint (новый)", "Графический редактор Windows 11", "Мультимедиа", "*Microsoft.Paint*", "9PCFS5B6T72H", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"snipping_tool", "Ножницы и запись экрана", "Скриншоты и запись экрана", "Мультимедиа", "*Microsoft.ScreenSketch*", "9MZ95KL8MR0L", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"camera", "Камера Windows", "Работа с веб-камерой", "Мультимедиа", "*Microsoft.WindowsCamera*", "9WZDNCRFJBBG", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"movies_tv", "Кино и ТВ", "Видеоплеер Windows 11", "Мультимедиа", "*ZuneVideo*", "9WZDNCRFJ3P2", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"media_player_new", "Медиаплеер (новый)", "Современный аудио/видео плеер Win 11", "Мультимедиа", "*Microsoft.ZuneMusic*", "9WZDNCRFJ3PT", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"clipchamp", "Microsoft Clipchamp", "Встроенный облачный видеоредактор", "Мультимедиа", "*Clipchamp*", "9P1J8S7CCW2L", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"soundrecorder", "Звукозапись (Sound Recorder)", "Диктофон Windows 11", "Мультимедиа", "*WindowsSoundRecorder*", "9WZDNCRFHWKN", "", BuiltinAppKind::AppxStoreApp, false});

    // Утилиты и офис
    apps.append({"notepad", "Блокнот (Notepad)", "Новый Блокнот с вкладками Windows 11", "Утилиты", "*Microsoft.WindowsNotepad*", "9MSMLRH6LZF3", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"terminal", "Терминал Windows", "Современная консоль PowerShell/CMD", "Утилиты", "*Microsoft.WindowsTerminal*", "Microsoft.WindowsTerminal", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"calculator", "Калькулятор Windows", "Стандартный калькулятор", "Утилиты", "*Microsoft.WindowsCalculator*", "9WZDNCRFHVN5", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"clock", "Часы (Alarms & Clock)", "Будильник, таймер и фокус-сессии", "Утилиты", "*Microsoft.WindowsAlarms*", "9WZDNCRFJ3PR", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"sticky_notes", "Записки (Sticky Notes)", "Стикеры на рабочем столе", "Утилиты", "*Microsoft.MicrosoftStickyNotes*", "9NBLGGH4QGHW", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"devhome", "Dev Home", "Панель разработчика Microsoft", "Утилиты", "*Microsoft.Windows.DevHome*", "9N8MHTPHNGVV", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"power_automate", "Power Automate Desktop", "Автоматизация рутинных действий", "Утилиты", "*Microsoft.PowerAutomateDesktop*", "9NFTCH6J7FHV", "", BuiltinAppKind::AppxStoreApp, false});

    // Интернет, связь и лишнее
    apps.append({"mail_calendar", "Outlook / Почта и Календарь", "Встроенный почтовый клиент Windows 11", "Интернет", "*OutlookForWindows*", "9NRX6320RG2B", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"teams", "Microsoft Teams", "Корпоративный чат и звонки", "Интернет", "*MSTeams*", "XP8BT8DW290MPQ", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"phone_link", "Связь с телефоном", "Синхронизация уведомлений и SMS со смартфоном", "Интернет", "*Microsoft.YourPhone*", "9NMPJ99VJBWV", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"maps", "Карты Windows", "Стандартное приложение карт", "Интернет", "*WindowsMaps*", "9WZDNCRFHVJL", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"weather", "Погода (MSN)", "Погода и новости", "Интернет", "*BingWeather*", "9WZDNCRFHV9K", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"news", "Новости (Microsoft Start)", "Лента новостей Microsoft", "Интернет", "*BingNews*", "9WZDNCRFHVFW", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"tips", "Советы (Get Started)", "Обучающие карточки Windows", "Утилиты", "*Microsoft.Getstarted*", "9WZDNCRFJ3Q2", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"feedback", "Центр отзывов (Feedback Hub)", "Отправка отзывов в Microsoft", "Утилиты", "*WindowsFeedbackHub*", "9NBLGGH4R32N", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"get_help", "Техническая поддержка (Get Help)", "Встроенная справка Microsoft", "Утилиты", "*Microsoft.GetHelp*", "9PKDZBMV1H3T", "", BuiltinAppKind::AppxStoreApp, false});
    apps.append({"quick_assist", "Быстрая помощь (Quick Assist)", "Удалённая помощь Windows", "Утилиты", "*QuickAssist*", "9P7BP5VNWKX5", "", BuiltinAppKind::AppxStoreApp, false});

    // Дополнительные компоненты Windows
    apps.append({"mediaplayer", "Windows Media Player (старый)", "Классический компонент проигрывателя", "Компоненты Windows", "", "", "WindowsMediaPlayer", BuiltinAppKind::OptionalFeature, false});
    if (WinVersionInfo::current().hasWordPadFeature()) {
        apps.append({"wordpad", "WordPad", "Встроенный текстовый редактор (только для Win 11 21H2–23H2)", "Компоненты Windows", "", "", "Microsoft-Windows-WordPad-FoD", BuiltinAppKind::OptionalFeature, false});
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
    }
    return apps;
}

bool BuiltinAppsManager::setAppPresent(BuiltinAppEntry& app, bool present, QString* outputOrError) {
    if (app.kind == BuiltinAppKind::OneDriveApp) {
        if (!present) {
            QString setup = oneDriveSetupPath();
            QProcess::execute("taskkill", {"/f", "/im", "OneDrive.exe"});
            if (setup.isEmpty()) {
                if (outputOrError) *outputOrError = "OneDriveSetup.exe не найден (возможно, уже удалён).";
                return false;
            }
            QProcess::execute(setup, {"/uninstall"});
            app.installedOrEnabled = false;
            if (outputOrError) *outputOrError = "OneDrive удалён.";
            return true;
        }
        QString setup = oneDriveSetupPath();
        if (!setup.isEmpty()) {
            QProcess::startDetached(setup, {});
            app.installedOrEnabled = true;
            if (outputOrError) *outputOrError = "Запущена установка OneDrive.";
            return true;
        }
        QString r = runPowerShell("winget install --id Microsoft.OneDrive --exact --accept-source-agreements --accept-package-agreements --silent", 120000);
        if (r.startsWith("ERR:")) {
            if (outputOrError) *outputOrError = r.mid(4);
            return false;
        }
        app.installedOrEnabled = true;
        if (outputOrError) *outputOrError = "OneDrive установлен через winget.";
        return true;
    }

    if (app.kind == BuiltinAppKind::EdgeBrowser) {
        if (!present) {
            QString script =
                "$edge = Get-ChildItem 'C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\*\\Installer\\setup.exe' -ErrorAction SilentlyContinue | Select-Object -First 1; "
                "if (-not $edge) { throw 'Установщик Edge не найден'; } "
                "Start-Process -FilePath $edge.FullName -ArgumentList '--uninstall','--system-level','--verbose-logging','--force-uninstall' -Wait";
            QString r = runPowerShell(script, 90000);
            if (r.startsWith("ERR:")) {
                if (outputOrError) *outputOrError = "Не удалось удалить Edge: " + r.mid(4);
                return false;
            }
            app.installedOrEnabled = false;
            if (outputOrError) *outputOrError = "Microsoft Edge удалён (примечание: некоторые системные WebView2-окна используют отдельный пакет EdgeWebView).";
            return true;
        }
        QString r = runPowerShell("winget install --id Microsoft.Edge --exact --accept-source-agreements --accept-package-agreements --silent", 120000);
        if (r.startsWith("ERR:")) {
            if (outputOrError) *outputOrError = r.mid(4);
            return false;
        }
        app.installedOrEnabled = true;
        if (outputOrError) *outputOrError = "Microsoft Edge установлен.";
        return true;
    }

    if (app.kind == BuiltinAppKind::CopilotApp) {
        setCopilotPolicy(present);
        if (!present) {
            runPowerShell("Get-AppxPackage -Name '*Microsoft.Copilot*' -AllUsers -ErrorAction SilentlyContinue | Remove-AppxPackage -ErrorAction SilentlyContinue", 45000);
        } else {
            runPowerShell("winget install --id 9NHT9RB2F4HD --exact --accept-source-agreements --accept-package-agreements --silent", 90000);
        }
        app.installedOrEnabled = present;
        if (outputOrError) *outputOrError = present ? "Windows Copilot включён." : "Windows Copilot отключён и удалён.";
        return true;
    }

    QString cmd;
    if (app.kind == BuiltinAppKind::AppxStoreApp) {
        if (!present) {
            cmd = QString("Get-AppxPackage -Name '%1' -AllUsers -ErrorAction SilentlyContinue | Remove-AppxPackage -ErrorAction Stop").arg(app.appxFilter);
        } else if (app.id == "ms_store") {
            cmd = "wsreset -i";
        } else if (!app.wingetId.isEmpty()) {
            cmd = QString("winget install --id %1 --exact --accept-source-agreements --accept-package-agreements --silent").arg(app.wingetId);
        } else {
            if (outputOrError) *outputOrError = "Для этого компонента не задан идентификатор восстановления.";
            return false;
        }
    } else {
        cmd = present
            ? QString("Enable-WindowsOptionalFeature -Online -FeatureName '%1' -NoRestart -ErrorAction Stop").arg(app.optionalFeature)
            : QString("Disable-WindowsOptionalFeature -Online -FeatureName '%1' -NoRestart -ErrorAction Stop").arg(app.optionalFeature);
    }

    QString res = runPowerShell(cmd, 90000);
    if (res.startsWith("ERR:")) {
        if (outputOrError) *outputOrError = res.mid(4);
        return false;
    }

    app.installedOrEnabled = present;
    if (outputOrError) {
        *outputOrError = present
            ? QString("Готово: «%1» включён/установлен.").arg(app.title)
            : QString("Готово: «%1» отключён/удалён.").arg(app.title);
    }
    return true;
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
