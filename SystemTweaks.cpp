#include "SystemTweaks.h"
#include <windows.h>
#include <shlobj.h>
#include <QProcess>
#include <QDir>
#include <QFile>
#include <QByteArray>
#include <QSettings>
#include <QDateTime>
#include <QThread>

namespace {
    constexpr wchar_t kFileSystemPolicyPath[] = L"SYSTEM\\CurrentControlSet\\Control\\FileSystem";
    constexpr wchar_t kLongPathsValueName[]   = L"LongPathsEnabled";

    DWORD readDword(HKEY root, const QString& subKey, const wchar_t* valName, DWORD fallback) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey.toStdWString().c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
            return fallback;
        }
        DWORD val = fallback;
        DWORD sz = sizeof(val);
        DWORD type = 0;
        if (RegQueryValueExW(hKey, valName, nullptr, &type, reinterpret_cast<LPBYTE>(&val), &sz) != ERROR_SUCCESS || type != REG_DWORD) {
            val = fallback;
        }
        RegCloseKey(hKey);
        return val;
    }

    QString readStr(HKEY root, const QString& subKey, const wchar_t* valName, const QString& fallback) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey.toStdWString().c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
            return fallback;
        }
        wchar_t buf[512]{};
        DWORD sz = sizeof(buf) - sizeof(wchar_t);
        DWORD type = 0;
        if (RegQueryValueExW(hKey, valName, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &sz) != ERROR_SUCCESS ||
            (type != REG_SZ && type != REG_EXPAND_SZ)) {
            RegCloseKey(hKey);
            return fallback;
        }
        RegCloseKey(hKey);
        return QString::fromWCharArray(buf);
    }

    DWORD readBinaryFirstDword(HKEY root, const QString& subKey, const wchar_t* valName, DWORD fallback) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey.toStdWString().c_str(), 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
            return fallback;
        }
        BYTE buf[8]{};
        DWORD sz = sizeof(buf);
        DWORD type = 0;
        DWORD result = fallback;
        if (RegQueryValueExW(hKey, valName, nullptr, &type, buf, &sz) == ERROR_SUCCESS) {
            if (type == REG_DWORD && sz >= sizeof(DWORD)) {
                result = *reinterpret_cast<DWORD*>(buf);
            } else if (type == REG_BINARY && sz >= 4) {
                result = *reinterpret_cast<DWORD*>(buf);
            }
        }
        RegCloseKey(hKey);
        return result;
    }

    bool writeDword(HKEY root, const QString& subKey, const wchar_t* valName, DWORD val, QString* errOut = nullptr) {
        HKEY hKey = nullptr;
        LONG res = RegCreateKeyExW(root, subKey.toStdWString().c_str(), 0, nullptr,
                                   REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hKey, nullptr);
        if (res != ERROR_SUCCESS) {
            if (errOut) *errOut = QString("Ошибка доступа к реестру (код %1). Требуются права администратора.").arg(res);
            return false;
        }
        res = RegSetValueExW(hKey, valName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
        RegCloseKey(hKey);
        if (res != ERROR_SUCCESS) {
            if (errOut) *errOut = QString("Ошибка записи DWORD (код %1).").arg(res);
            return false;
        }
        return true;
    }

    bool writeStr(HKEY root, const QString& subKey, const wchar_t* valName, const QString& val, QString* errOut = nullptr) {
        HKEY hKey = nullptr;
        LONG res = RegCreateKeyExW(root, subKey.toStdWString().c_str(), 0, nullptr,
                                   REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hKey, nullptr);
        if (res != ERROR_SUCCESS) {
            if (errOut) *errOut = QString("Ошибка доступа к реестру (код %1).").arg(res);
            return false;
        }
        std::wstring w = val.toStdWString();
        res = RegSetValueExW(hKey, valName, 0, REG_SZ,
                             reinterpret_cast<const BYTE*>(w.c_str()),
                             static_cast<DWORD>((w.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(hKey);
        return (res == ERROR_SUCCESS);
    }

    bool deleteValue(HKEY root, const QString& subKey, const wchar_t* valName) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey.toStdWString().c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
            return true;
        }
        LONG res = RegDeleteValueW(hKey, valName);
        RegCloseKey(hKey);
        return (res == ERROR_SUCCESS || res == ERROR_FILE_NOT_FOUND);
    }

    bool hasValue(HKEY root, const QString& subKey, const wchar_t* valName) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) return false;
        LONG res = RegQueryValueExW(hKey, valName, nullptr, nullptr, nullptr, nullptr);
        RegCloseKey(hKey);
        return (res == ERROR_SUCCESS);
    }

    HKEY hiveFromName(const QString& hive) {
        return hive.compare("HKLM", Qt::CaseInsensitive) == 0 ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    }

    bool runPowerCfg(const QStringList& args, QString* errOut = nullptr) {
        QProcess p;
        p.start("powercfg.exe", args);
        if (!p.waitForFinished(8000) || p.exitCode() != 0) {
            if (errOut) *errOut = "Не удалось выполнить powercfg.exe (проверьте права администратора).";
            return false;
        }
        return true;
    }
}

bool SystemTweaks::isRunningAsAdmin() {
    BOOL isAdmin = FALSE;
    PSID adminGroup = nullptr;
    SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&ntAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                 0, 0, 0, 0, 0, 0, &adminGroup)) {
        CheckTokenMembership(nullptr, adminGroup, &isAdmin);
        FreeSid(adminGroup);
    }
    return (isAdmin == TRUE);
}

bool SystemTweaks::isLongPathsEnabled() {
    return readDword(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Control\\FileSystem", kLongPathsValueName, 0) == 1;
}

bool SystemTweaks::setLongPathsEnabled(bool enabled, QString* errorOut) {
    return writeDword(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Control\\FileSystem", kLongPathsValueName, enabled ? 1 : 0, errorOut);
}

QVector<SystemTweakItem> SystemTweaks::loadAllTweaks() {
    QVector<SystemTweakItem> list;

    // 1. Файловая система
    list.append({
        "long_paths", "Файловая система",
        "Длинные пути Win32 (до 32 767 символов)",
        "Снимает стандартное ограничение Windows в 260 символов на путь к файлу.",
        "Нужно разработчикам и при работе с глубокой вложенностью папок и архивов.",
        "При отключении программы с глубокими путями могут выдавать ошибки копирования и сборки.",
        isLongPathsEnabled()
    });

    // 2. Ярлыки
    bool noSuffix = (readBinaryFirstDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer", L"link", 1) == 0);
    list.append({
        "shortcut_suffix", "Ярлыки",
        "Добавлять «— ярлык» к новым ярлыкам",
        "Автоматически дописывает суффикс «— ярлык» при создании нового ярлыка.",
        "Исключает совпадение имён, если ярлык создаётся рядом с оригинальным файлом.",
        "При отключении новые ярлыки будут создаваться с чистым именем без лишней приписки.",
        !noSuffix
    });

    // 3. Производительность и питание
    bool animOn = (readStr(HKEY_CURRENT_USER, "Control Panel\\Desktop\\WindowMetrics", L"MinAnimate", "1") != "0");
    list.append({
        "perf_animations", "Производительность",
        "Анимации сворачивания и эффекты окон",
        "Плавные анимации открытия и сворачивания окон Windows 11.",
        "Делает интерфейс визуально плавным.",
        "При отключении окна открываются мгновенно, снижается нагрузка на GPU и ускоряется отклик интерфейса.",
        animOn
    });

    bool hiberOn = (readDword(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Control\\Power", L"HibernateEnabled", 1) == 1);
    list.append({
        "power_hibernation", "Питание",
        "Гибернация и быстрый запуск (hiberfil.sys)",
        "Сохраняет состояние ОЗУ на диск (файл hiberfil.sys занимает несколько ГБ).",
        "Позволяет выключить ПК без потери открытых окон и ускоряет холодный старт.",
        "При отключении мгновенно освобождается 6–12 ГБ на диске C:, но пропадёт пункт «Гибернация» и «Быстрый запуск».",
        hiberOn
    });

    bool sleepEnabled = (readDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FlyoutMenuSettings", L"ShowSleepOption", 1) == 1);
    list.append({
        "power_sleep", "Питание",
        "Спящий режим в меню «Пуск»",
        "Отображает кнопку «Спящий режим» в меню выключения Windows.",
        "Позволяет быстро усыпить ПК с минимальным энергопотреблением.",
        "При отключении кнопка сна скроется из меню Пуск, что защитит от случайного нажатия.",
        sleepEnabled
    });

    // 4. Рабочий стол и виджеты
    bool showHidden = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"Hidden", 2) == 1);
    list.append({
        "desktop_hidden", "Рабочий стол",
        "Показывать скрытые файлы и папки",
        "Отображает системные и скрытые папки (AppData, .git и др.) в Проводнике.",
        "Необходимо для настройки программ, чистки кэша и разработки.",
        "При отключении скрытые папки снова станут невидимыми, чтобы их нельзя было случайно удалить.",
        showHidden
    });

    DWORD dshPol = readDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Dsh", L"AllowNewsAndInterests", 99);
    bool widgetsOn = (dshPol != 99)
        ? (dshPol != 0)
        : (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"TaskbarDa", 1) == 1);
    list.append({
        "taskbar_widgets", "Виджеты",
        "Виджеты (Погода и новости) на панели задач",
        "Показывает кнопку виджетов в левом углу панели задач и держит фоновый процесс WebView2.",
        "Быстрый просмотр погоды, пробок и ленты MSN.",
        "При отключении освобождается ОЗУ и пропадает навязчивая лента новостей (обходит блокировку UCPD через политику Dsh).",
        widgetsOn
    });
    list.last().osSupport = "win11";

    // 4.1 Панель задач (дополнительные настройки)
    bool tbLeft = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"TaskbarAl", 1) == 0);
    list.append({
        "taskbar_align_left", "Панель задач",
        "Выравнивание панели задач по левому краю",
        "Переносит кнопку «Пуск» и значки панели задач влево (классический вид Windows 10).",
        "Привычное фиксированное расположение кнопки «Пуск» в левом углу экрана.",
        "При отключении значки вернутся в центр панели задач Windows 11.",
        tbLeft
    });
    list.last().osSupport = "win11";

    bool tbSeconds = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"ShowSecondsInSystemClock", 0) == 1);
    list.append({
        "taskbar_seconds", "Панель задач",
        "Показывать секунды в часах на панели задач",
        "Отображает точное время с секундами (ЧЧ:ММ:СС) в системном трее.",
        "Удобно для точного контроля времени, стримов и отладки.",
        "При отключении часы вернутся к формату ЧЧ:ММ.",
        tbSeconds
    });

    bool tbEndTask = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced\\TaskbarDeveloperSettings", L"TaskbarEndTask", 0) == 1);
    list.append({
        "taskbar_end_task", "Панель задач",
        "Пункт «Завершить задачу» по ПКМ на панели задач",
        "Добавляет быструю команду принудительного закрытия зависшей программы прямо в меню её значка на панели задач.",
        "Позволяет мгновенно закрывать зависшие окна без открытия Диспетчера задач.",
        "При отключении пункт скроется из контекстного меню панели задач.",
        tbEndTask
    });
    list.last().osSupport = "win11";

    bool tbSearch = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Search", L"SearchboxTaskbarMode", 1) != 0);
    list.append({
        "taskbar_search_box", "Панель задач",
        "Кнопка / поле поиска на панели задач",
        "Отображает значок или строку поиска рядом с кнопкой «Пуск».",
        "Быстрый клик мышью для поиска файлов и программ.",
        "При отключении освобождается место на панели задач (поиск всё равно работает через клавишу Win).",
        tbSearch
    });

    bool tbTaskView = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"ShowTaskViewButton", 1) == 1);
    list.append({
        "taskbar_taskview", "Панель задач",
        "Кнопка «Представление задач» на панели задач",
        "Показывает кнопку переключения виртуальных рабочих столов.",
        "Удобно, если вы пользуетесь несколькими рабочими столами мышкой.",
        "При отключении кнопка скроется (сочетание Win + Tab продолжит работать).",
        tbTaskView
    });

    // 4.2 Проводник
    bool showExt = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"HideFileExt", 1) == 0);
    list.append({
        "explorer_extensions", "Проводник",
        "Показывать расширения файлов (.exe, .txt, .png)",
        "Всегда отображает реальное расширение в конце имени файла.",
        "Защищает от поддельных файлов (напр. document.pdf.exe) и удобно при работе.",
        "При отключении Windows снова скроет известные расширения.",
        showExt
    });

    bool openThisPc = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"LaunchTo", 2) == 1);
    list.append({
        "explorer_this_pc", "Проводник",
        "Открывать Проводник сразу в «Этот компьютер»",
        "При нажатии Win + E сразу показывает диски C:/D: вместо раздела «Главная».",
        "Быстрый доступ к дискам без лишнего клика и списка недавних файлов.",
        "При отключении Проводник будет открываться на вкладке «Главная».",
        openThisPc
    });

    bool expCompact = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"UseCompactMode", 0) == 1);
    list.append({
        "explorer_compact", "Проводник",
        "Компактный режим списков в Проводнике",
        "Уменьшает отступы между файлами и папками в Проводнике Windows 11.",
        "На одном экране помещается заметно больше файлов.",
        "При отключении вернутся увеличенные сенсорные отступы Windows 11.",
        expCompact
    });
    list.last().osSupport = "win11";

    bool snapAssist = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"SnapAssist", 1) == 1);
    list.append({
        "explorer_snap_assist", "Проводник",
        "Подсказки Snap Assist при прикреплении окон",
        "Предлагает выбрать второе окно рядом при перетаскивании окна к краю экрана.",
        "Удобно для быстрой работы с двумя окнами на одном мониторе.",
        "При отключении окна просто прикрепляются к краю без всплывающего выбора.",
        snapAssist
    });

    // 4.3 Игры и Производительность
    bool gameMode = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\GameBar", L"AutoGameModeEnabled", 1) == 1);
    list.append({
        "gaming_game_mode", "Игры",
        "Игровой режим Windows 11 (Game Mode)",
        "Снижает фоновую активность Windows Update и уведомлений во время запуска игр.",
        "Стабилизирует время кадра (1% Low FPS) в играх.",
        "При отключении Windows не будет автоматически переключаться в игровой приоритет.",
        gameMode
    });

    bool hagsOn = (readDword(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", 1) == 2);
    list.append({
        "gaming_hags", "Игры",
        "Аппаратное планирование GPU (HAGS)",
        "Передаёт управление очередями видеопамяти самой видеокарте (требуется для DLSS 3 Frame Generation).",
        "Снижает задержку ввода и открывает генерацию кадров на RTX 40/50 (требуется перезагрузка).",
        "При отключении планирование графики вернётся к CPU.",
        hagsOn
    });

    bool transpOn = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency", 1) == 1);
    list.append({
        "perf_transparency", "Оформление",
        "Эффекты прозрачности Mica и Acrylic",
        "Включает полупрозрачность окон, меню «Пуск» и панели задач Windows 11.",
        "Фирменный стеклянный дизайн Windows 11 и StereoTweaker.",
        "При отключении снижается нагрузка на встроенную графику и экономится батарея ноутбука.",
        transpOn
    });

    bool darkApps = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", 0) == 0);
    list.append({
        "theme_dark_apps", "Оформление",
        "Тёмная тема приложений Windows 11",
        "Переключает Проводник, Параметры и UWP-приложения в тёмную тему.",
        "Снижает нагрузку на глаза вечером и лучше сочетается с Liquid Glass.",
        "При отключении приложения перейдут на светлую тему.",
        darkApps
    });

    bool darkSys = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", 0) == 0);
    list.append({
        "theme_dark_system", "Оформление",
        "Тёмная тема панели задач и меню «Пуск»",
        "Делает панель задач, трей и меню «Пуск» тёмными.",
        "Единый строгий тёмный стиль оболочки Windows 11.",
        "При отключении панель задач станет светлой.",
        darkSys
    });

    // 4.4 Приватность и Система (дополнительно)
    bool bingSearch = (readDword(HKEY_CURRENT_USER, "Software\\Policies\\Microsoft\\Windows\\Explorer", L"DisableSearchBoxSuggestions", 0) == 0);
    list.append({
        "privacy_bing_search", "Конфиденциальность",
        "Веб-поиск Bing в меню «Пуск»",
        "Отправляет ваши поисковые запросы из меню «Пуск» в интернет (Bing).",
        "Показывает результаты из сети прямо в поиске Windows.",
        "При отключении поиск в меню «Пуск» ищет только локальные файлы и программы — работает в разы быстрее!",
        bingSearch
    });

    bool verboseBoot = (readDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"VerboseStatus", 0) == 1);
    list.append({
        "security_verbose_status", "Производительность",
        "Подробные статусы при загрузке и выключении Windows",
        "Вместо простого «Подождите» показывает, какая именно служба запускается или останавливается.",
        "Помогает сразу понять, что тормозит загрузку или выключение ПК.",
        "При отключении вернутся стандартные короткие надписи Windows.",
        verboseBoot
    });

    // 5. UAC (Контроль учётных записей) и безопасность
    const QString uacKey = "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System";
    bool uacLua = (readDword(HKEY_LOCAL_MACHINE, uacKey, L"EnableLUA", 1) == 1);
    list.append({
        "uac_enable_lua", "UAC и безопасность",
        "UAC — Контроль учётных записей Windows",
        "Главный переключатель UAC (EnableLUA). При отключении все программы запускаются с правами администратора без запросов.",
        "Защищает систему от скрытого запуска программ с правами администратора.",
        "При отключении полностью убирает запросы UAC (требуется перезагрузка; некоторые UWP-приложения могут требовать UAC).",
        uacLua
    });

    bool uacSecureDesktop = (readDword(HKEY_LOCAL_MACHINE, uacKey, L"PromptOnSecureDesktop", 1) == 1);
    list.append({
        "uac_secure_desktop", "UAC и безопасность",
        "Затемнение экрана при запросе UAC (Secure Desktop)",
        "Переводит экран в защищённый затемнённый режим при появлении окна подтверждения UAC.",
        "Не позволяет сторонним программам нажимать кнопки в окне UAC.",
        "При отключении окно UAC появляется мгновенно без затемнения и подвисания экрана.",
        uacSecureDesktop
    });

    bool uacAdminPrompt = (readDword(HKEY_LOCAL_MACHINE, uacKey, L"ConsentPromptBehaviorAdmin", 5) != 0);
    list.append({
        "uac_admin_prompt", "UAC и безопасность",
        "Запрос подтверждения UAC для администратора",
        "Показывать окно «Разрешить этому приложению вносить изменения?» при запуске от администратора.",
        "Предупреждает перед каждым изменением системы.",
        "При отключении администратор получает права мгновенно без всплывающего окна UAC (при этом UWP-приложения продолжают работать!).",
        uacAdminPrompt
    });

    bool uacInstDetect = (readDword(HKEY_LOCAL_MACHINE, uacKey, L"EnableInstallerDetection", 1) == 1);
    list.append({
        "uac_installer_detect", "UAC и безопасность",
        "Автоопределение установщиков UAC (Installer Detection)",
        "Автоматически запрашивает повышение прав для файлов с именами setup, install, update и т.д.",
        "Помогает старым установщикам корректно получать права администратора.",
        "При отключении Windows перестаёт навязчиво запрашивать права на обычные файлы со словом setup/update в названии.",
        uacInstDetect
    });

    // 5.5 Защитник Windows (Microsoft Defender)
    const QString defRoot = "SOFTWARE\\Policies\\Microsoft\\Windows Defender";
    const QString defRt = defRoot + "\\Real-Time Protection";
    const QString defSpy = defRoot + "\\Spynet";

    bool defRtOn = (readDword(HKEY_LOCAL_MACHINE, defRt, L"DisableRealtimeMonitoring", 0) == 0);
    list.append({
        "defender_realtime", "Защитник Windows",
        "Защита в реальном времени (Real-Time Protection)",
        "Постоянное фоновое сканирование запускаемых файлов и скачиваний антивирусом Microsoft Defender.",
        "Базовая защита от вирусов в реальном времени.",
        "При отключении снижается нагрузка на диск и ЦП (для полного срабатывания отключите «Защиту от подделки / Tamper Protection» в Безопасности Windows).",
        defRtOn
    });

    bool defAntiSpyOn = (readDword(HKEY_LOCAL_MACHINE, defRoot, L"DisableAntiSpyware", 0) == 0);
    list.append({
        "defender_antispyware", "Защитник Windows",
        "Политика антивируса Microsoft Defender",
        "Глобальный политический переключатель Microsoft Defender (DisableAntiSpyware).",
        "Держит встроенный антивирус Windows активным.",
        "При отключении деактивирует политику Defender (требуется отключённый Tamper Protection и перезагрузка).",
        defAntiSpyOn
    });

    bool defCloudOn = (readDword(HKEY_LOCAL_MACHINE, defSpy, L"SpynetReporting", 2) != 0);
    list.append({
        "defender_cloud", "Защитник Windows",
        "Облачная защита Microsoft Defender (MAPS)",
        "Отправляет метаданные неизвестных файлов в облако Microsoft для быстрой проверки.",
        "Ускоряет обнаружение новых угроз.",
        "При отключении Defender работает локально без постоянной отправки данных о файлах в облако.",
        defCloudOn
    });

    bool defSamplesOn = (readDword(HKEY_LOCAL_MACHINE, defSpy, L"SubmitSamplesConsent", 1) != 2);
    list.append({
        "defender_samples", "Защитник Windows",
        "Автоматическая отправка образцов файлов в Microsoft",
        "Разрешает Защитнику Windows отправлять подозрительные файлы на серверы Microsoft.",
        "Помогает Microsoft анализировать неизвестные программы.",
        "При отключении запрещает автоматическую отправку ваших файлов в Microsoft (SubmitSamplesConsent = 2).",
        defSamplesOn
    });

    bool smartScreenOn = (readDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"EnableSmartScreen", 1) != 0);
    list.append({
        "defender_smartscreen", "Защитник Windows",
        "Фильтр SmartScreen для приложений и файлов",
        "Показывает синее окно «Система Windows защитила ваш компьютер» при запуске неподписанных .exe.",
        "Предупреждает о неизвестных файлах из интернета.",
        "При отключении убирает блокировку SmartScreen при запуске своих и сторонних утилит.",
        smartScreenOn
    });

    bool defPuaOn = (readDword(HKEY_LOCAL_MACHINE, defRoot, L"PUAProtection", 1) != 0);
    list.append({
        "defender_pua", "Защитник Windows",
        "Блокировка потенциально нежелательных программ (PUA)",
        "Блокирует утилиты, активаторы, твикеры и рекламные установщики как PUA.",
        "Защищает от случайной установки рекламного ПО.",
        "При отключении уменьшает количество ложных срабатываний на системные утилиты и твикеры.",
        defPuaOn
    });

    // 6. Контекстное меню по умолчанию
    bool isClassic = hasValue(HKEY_CURRENT_USER, "Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}\\InprocServer32", nullptr);
    list.append({
        "default_context_menu", "Контекстное меню",
        "Классическое контекстное меню по умолчанию",
        "Заменяет урезанное меню Windows 11 на полное классическое меню сразу по ПКМ.",
        "Показывает все программы и быстрые команды StereoTweaker без нажатия «Показать дополнительные параметры».",
        "При отключении вернётся стандартное компактное меню Windows 11 (требуется перезапуск Проводника).",
        isClassic
    });
    list.last().osSupport = "win11";

    // 6.1 Специфичные настройки Windows 10
    bool w10News = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Feeds", L"ShellFeedsTaskbarViewMode", 0) != 2);
    list.append({
        "win10_news_interests", "Виджеты",
        "Новости и интересы на панели задач (Windows 10)",
        "Отображает погоду и всплывающую ленту MSN в правой части панели задач Windows 10.",
        "Быстрый доступ к прогнозу погоды и новостям.",
        "При отключении освобождается место в трее и снижается фоновая нагрузка на ОЗУ.",
        w10News
    });
    list.last().osSupport = "win10";

    bool w10Cortana = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"ShowCortanaButton", 1) == 1);
    list.append({
        "win10_cortana_button", "Панель задач",
        "Кнопка Cortana на панели задач (Windows 10)",
        "Показывает иконку голосового помощника Cortana рядом с полем поиска.",
        "Быстрый запуск Cortana одним кликом.",
        "При отключении освобождается место на панели задач (полезно в регионах без поддержки Cortana).",
        w10Cortana
    });
    list.last().osSupport = "win10";

    bool w10People = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced\\People", L"PeopleBand", 0) == 1);
    list.append({
        "win10_people_bar", "Панель задач",
        "Панель «Люди» (People) в трее (Windows 10)",
        "Отображает иконку контактов в системном трее Windows 10.",
        "Быстрый доступ к закреплённым контактам и почте.",
        "При отключении убирает лишнюю иконку из панели задач.",
        w10People
    });
    list.last().osSupport = "win10";

    bool w10MeetNow = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer", L"HideSCAMeetNow", 0) == 0);
    list.append({
        "win10_meet_now", "Панель задач",
        "Кнопка «Собрание» (Meet Now) в трее (Windows 10)",
        "Отображает значок видеозвонков Skype Meet Now в системном трее.",
        "Быстрый старт онлайн-встречи без установки приложений.",
        "При отключении скрывает иконку камеры из области уведомлений.",
        w10MeetNow
    });
    list.last().osSupport = "win10";

    bool w10Timeline = (readDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"EnableActivityFeed", 1) != 0);
    list.append({
        "win10_timeline", "Конфиденциальность",
        "Журнал действий (Timeline) в Win + Tab (Windows 10)",
        "Сохраняет историю открытых файлов и программ для показа временной шкалы в представлении задач.",
        "Позволяет вернуться к документам, с которыми вы работали несколько дней назад.",
        "При отключении повышает приватность и ускоряет открытие Win + Tab.",
        w10Timeline
    });
    list.last().osSupport = "win10";

    bool w10ActionCenter = (readDword(HKEY_CURRENT_USER, "Software\\Policies\\Microsoft\\Windows\\Explorer", L"DisableNotificationCenter", 0) == 0);
    list.append({
        "win10_action_center", "Оформление",
        "Центр уведомлений (Action Center) (Windows 10)",
        "Отображает значок уведомлений и быстрых переключателей в правом углу панели задач.",
        "Быстрый доступ к уведомлениям, Wi-Fi, ночному свету и яркости.",
        "При отключении полностью скрывает значок и боковую панель уведомлений (требуется перезапуск Проводника).",
        w10ActionCenter
    });
    list.last().osSupport = "win10";

    bool w10ClassicVol = (readDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\MTCUVC", L"EnableMtcUvc", 1) == 0);
    list.append({
        "win10_classic_volume", "Оформление",
        "Классический регулятор громкости (Windows 10)",
        "Возвращает компактный вертикальный микшер громкости в стиле Windows 7/8 вместо горизонтального Win 10.",
        "Открывается быстрее и занимает меньше места на экране.",
        "При отключении вернётся стандартный ползунок громкости Windows 10.",
        w10ClassicVol
    });
    list.last().osSupport = "win10";

    bool w10SearchHl = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\SearchSettings", L"IsDynamicSearchBoxEnabled", 1) != 0);
    list.append({
        "win10_search_highlights", "Реклама",
        "Подсветка поиска (Search Highlights) (Windows 10)",
        "Показывает картинки праздников, тренды и промо-подсказки внутри строки поиска Windows 10.",
        "Визуальные иллюстрации и события дня в поиске.",
        "При отключении строка поиска становится чистой, строгой и без лишних баннеров.",
        w10SearchHl
    });
    list.last().osSupport = "win10";

    // 6. Конфиденциальность и реклама
    bool telemetryOn = (readDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection", L"AllowTelemetry", 1) != 0);
    list.append({
        "privacy_telemetry", "Конфиденциальность",
        "Сбор диагностических данных (телеметрия)",
        "Отправка сведений об использовании системы и ошибках на серверы Microsoft.",
        "Используется Microsoft для анализа сбоев и программы Windows Insider.",
        "При отключении система перестанет отправлять телеметрию в фоне (минимум трафика и выше приватность).",
        telemetryOn
    });

    bool adsOn = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SubscribedContent-338389Enabled", 1) == 1);
    list.append({
        "privacy_ads", "Реклама",
        "Рекламные советы и рекомендации Windows",
        "Показы рекомендаций приложений в меню «Пуск», на экране блокировки и в Параметрах.",
        "Знакомит пользователей с сервисами Microsoft 365 и приложениями Store.",
        "При отключении исчезнут рекламные баннеры, советы и автоматическая подгрузка промо-приложений.",
        adsOn
    });

    // 7. Буфер обмена
    bool clipHistory = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Clipboard", L"EnableClipboardHistory", 0) == 1);
    list.append({
        "clipboard_history", "Буфер обмена",
        "Журнал буфера обмена (Win + V)",
        "Сохраняет историю скопированных текстов, ссылок и скриншотов.",
        "Позволяет вставлять ранее скопированные фрагменты нажатием Win + V.",
        "При отключении Windows хранит только последний скопированный элемент (выше приватность для паролей).",
        clipHistory
    });

    // Пользовательские твики из QSettings
    QSettings st("StereoTipLab", "StereoTweaker");
    int customCount = st.beginReadArray("CustomTweaks");
    for (int i = 0; i < customCount; ++i) {
        st.setArrayIndex(i);
        SystemTweakItem ct;
        ct.id = st.value("id").toString();
        ct.category = st.value("category", "Пользовательские").toString();
        ct.title = st.value("title").toString();
        ct.description = st.value("description").toString();
        ct.whyNeeded = "Пользовательский твик реестра.";
        ct.consequences = QString("%1\\%2 → %3").arg(ct.regHive.isEmpty() ? st.value("regHive").toString() : ct.regHive,
                                                     st.value("regPath").toString(),
                                                     st.value("regValueName").toString());
        ct.isCustom = true;
        ct.regHive = st.value("regHive", "HKCU").toString();
        ct.regPath = st.value("regPath").toString();
        ct.regValueName = st.value("regValueName").toString();
        ct.regType = st.value("regType", "DWORD").toString();
        ct.enabledVal = st.value("enabledVal", "1").toString();
        ct.disabledVal = st.value("disabledVal", "0").toString();

        HKEY root = hiveFromName(ct.regHive);
        if (ct.regType == "SZ") {
            ct.isEnabled = (readStr(root, ct.regPath, ct.regValueName.toStdWString().c_str(), ct.disabledVal) == ct.enabledVal);
        } else {
            ct.isEnabled = (readDword(root, ct.regPath, ct.regValueName.toStdWString().c_str(), static_cast<DWORD>(ct.disabledVal.toUInt())) == static_cast<DWORD>(ct.enabledVal.toUInt()));
        }
        if (!ct.id.isEmpty() && !ct.title.isEmpty()) {
            list.append(ct);
        }
    }
    st.endArray();

    return list;
}

void SystemTweaks::rebuildIconCacheAndRestartExplorer() {
    QProcess::execute("taskkill", {"/f", "/im", "explorer.exe"});
    QThread::msleep(900);

    const QString localApp = qEnvironmentVariable("LOCALAPPDATA");
    // Удаляем ОБА кэша: скрытый %LOCALAPPDATA%\IconCache.db И все iconcache_*.db / thumbcache_*.db
    const QString legacyCache = QDir::toNativeSeparators(localApp + "\\IconCache.db");
    QProcess::execute("cmd.exe", {"/c", "attrib -h -s -r \"" + legacyCache + "\" & del /f /q \"" + legacyCache + "\""});

    const QString explorerCache = QDir::toNativeSeparators(localApp + "\\Microsoft\\Windows\\Explorer");
    QProcess::execute("cmd.exe", {"/c",
        "del /f /a /q \"" + explorerCache + "\\iconcache*\" & del /f /a /q \"" + explorerCache + "\\thumbcache*\""});

    // Повторная попытка через Qt на случай, если какие-то файлы ещё остались
    QDir dir(explorerCache);
    if (dir.exists()) {
        const QStringList masks = {"iconcache_*.db", "thumbcache_*.db"};
        for (const QFileInfo& fi : dir.entryInfoList(masks, QDir::Files | QDir::Hidden | QDir::System)) {
            QFile::setPermissions(fi.absoluteFilePath(), QFile::WriteUser | QFile::ReadUser);
            QFile::remove(fi.absoluteFilePath());
        }
    }

    QThread::msleep(250);
    QProcess::startDetached("explorer.exe");
    QProcess::startDetached("ie4uinit.exe", {"-show"});
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr, nullptr);
}

bool SystemTweaks::addCustomTweak(const SystemTweakItem& item, QString* errorOut) {
    if (item.title.trimmed().isEmpty() || item.regPath.trimmed().isEmpty() || item.regValueName.trimmed().isEmpty()) {
        if (errorOut) *errorOut = "Заполните название, путь в реестре и имя параметра.";
        return false;
    }

    QSettings st("StereoTipLab", "StereoTweaker");
    QVector<SystemTweakItem> existing;
    int count = st.beginReadArray("CustomTweaks");
    for (int i = 0; i < count; ++i) {
        st.setArrayIndex(i);
        SystemTweakItem ct;
        ct.id = st.value("id").toString();
        ct.category = st.value("category").toString();
        ct.title = st.value("title").toString();
        ct.description = st.value("description").toString();
        ct.regHive = st.value("regHive").toString();
        ct.regPath = st.value("regPath").toString();
        ct.regValueName = st.value("regValueName").toString();
        ct.regType = st.value("regType").toString();
        ct.enabledVal = st.value("enabledVal").toString();
        ct.disabledVal = st.value("disabledVal").toString();
        existing.append(ct);
    }
    st.endArray();

    SystemTweakItem added = item;
    if (added.id.isEmpty()) {
        added.id = "custom_" + QString::number(QDateTime::currentMSecsSinceEpoch());
    }
    if (added.category.trimmed().isEmpty()) added.category = "Пользовательские";
    existing.append(added);

    st.beginWriteArray("CustomTweaks");
    for (int i = 0; i < existing.size(); ++i) {
        st.setArrayIndex(i);
        st.setValue("id", existing[i].id);
        st.setValue("category", existing[i].category);
        st.setValue("title", existing[i].title);
        st.setValue("description", existing[i].description);
        st.setValue("regHive", existing[i].regHive);
        st.setValue("regPath", existing[i].regPath);
        st.setValue("regValueName", existing[i].regValueName);
        st.setValue("regType", existing[i].regType);
        st.setValue("enabledVal", existing[i].enabledVal);
        st.setValue("disabledVal", existing[i].disabledVal);
    }
    st.endArray();
    st.sync();
    return true;
}

bool SystemTweaks::removeCustomTweak(const QString& id, QString* errorOut) {
    QSettings st("StereoTipLab", "StereoTweaker");
    QVector<SystemTweakItem> kept;
    int count = st.beginReadArray("CustomTweaks");
    bool found = false;
    for (int i = 0; i < count; ++i) {
        st.setArrayIndex(i);
        QString curId = st.value("id").toString();
        if (curId == id) {
            found = true;
            continue;
        }
        SystemTweakItem ct;
        ct.id = curId;
        ct.category = st.value("category").toString();
        ct.title = st.value("title").toString();
        ct.description = st.value("description").toString();
        ct.regHive = st.value("regHive").toString();
        ct.regPath = st.value("regPath").toString();
        ct.regValueName = st.value("regValueName").toString();
        ct.regType = st.value("regType").toString();
        ct.enabledVal = st.value("enabledVal").toString();
        ct.disabledVal = st.value("disabledVal").toString();
        kept.append(ct);
    }
    st.endArray();

    if (!found) {
        if (errorOut) *errorOut = "Пользовательский твик не найден.";
        return false;
    }

    st.remove("CustomTweaks");
    st.beginWriteArray("CustomTweaks");
    for (int i = 0; i < kept.size(); ++i) {
        st.setArrayIndex(i);
        st.setValue("id", kept[i].id);
        st.setValue("category", kept[i].category);
        st.setValue("title", kept[i].title);
        st.setValue("description", kept[i].description);
        st.setValue("regHive", kept[i].regHive);
        st.setValue("regPath", kept[i].regPath);
        st.setValue("regValueName", kept[i].regValueName);
        st.setValue("regType", kept[i].regType);
        st.setValue("enabledVal", kept[i].enabledVal);
        st.setValue("disabledVal", kept[i].disabledVal);
    }
    st.endArray();
    st.sync();
    return true;
}

bool SystemTweaks::setTweakEnabled(SystemTweakItem& item, bool enabled, QString* errorOut) {
    bool ok = false;

    if (item.id == "long_paths") {
        ok = setLongPathsEnabled(enabled, errorOut);
    } else if (item.id == "shortcut_suffix") {
        const QString key = "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer";
        if (enabled) ok = deleteValue(HKEY_CURRENT_USER, key, L"link");
        else ok = writeDword(HKEY_CURRENT_USER, key, L"link", 0, errorOut);
    } else if (item.id == "perf_animations") {
        ok = writeStr(HKEY_CURRENT_USER, "Control Panel\\Desktop\\WindowMetrics", L"MinAnimate", enabled ? "1" : "0", errorOut);
    } else if (item.id == "power_hibernation") {
        ok = runPowerCfg({"/h", enabled ? "on" : "off"}, errorOut);
    } else if (item.id == "power_sleep") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FlyoutMenuSettings",
                        L"ShowSleepOption", enabled ? 1 : 0, errorOut);
    } else if (item.id == "desktop_hidden") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                        L"Hidden", enabled ? 1 : 2, errorOut);
    } else if (item.id == "taskbar_widgets") {
        // В Windows 11 23H2/24H2 прямой доступ к HKCU\...\TaskbarDa блокируется драйвером UCPD (код 5).
        // Используем официальную политику HKLM\SOFTWARE\Policies\Microsoft\Dsh\AllowNewsAndInterests,
        // а TaskbarDa обновляем дополнительно без провала при ошибке UCPD.
        QString polErr;
        bool polOk = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Dsh",
                                L"AllowNewsAndInterests", enabled ? 1 : 0, &polErr);
        QString hkcuErr;
        bool hkcuOk = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                                 L"TaskbarDa", enabled ? 1 : 0, &hkcuErr);
        ok = polOk || hkcuOk;
        if (!ok && errorOut) {
            *errorOut = polErr.isEmpty() ? hkcuErr : polErr;
        }
    } else if (item.id == "taskbar_align_left") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                        L"TaskbarAl", enabled ? 0 : 1, errorOut);
    } else if (item.id == "taskbar_seconds") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                        L"ShowSecondsInSystemClock", enabled ? 1 : 0, errorOut);
    } else if (item.id == "taskbar_end_task") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced\\TaskbarDeveloperSettings",
                        L"TaskbarEndTask", enabled ? 1 : 0, errorOut);
    } else if (item.id == "taskbar_search_box") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Search",
                        L"SearchboxTaskbarMode", enabled ? 1 : 0, errorOut);
    } else if (item.id == "taskbar_taskview") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                        L"ShowTaskViewButton", enabled ? 1 : 0, errorOut);
    } else if (item.id == "explorer_extensions") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                        L"HideFileExt", enabled ? 0 : 1, errorOut);
    } else if (item.id == "explorer_this_pc") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                        L"LaunchTo", enabled ? 1 : 2, errorOut);
    } else if (item.id == "explorer_compact") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                        L"UseCompactMode", enabled ? 1 : 0, errorOut);
    } else if (item.id == "explorer_snap_assist") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                        L"SnapAssist", enabled ? 1 : 0, errorOut);
    } else if (item.id == "gaming_game_mode") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\GameBar",
                        L"AutoGameModeEnabled", enabled ? 1 : 0, errorOut);
    } else if (item.id == "gaming_hags") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers",
                        L"HwSchMode", enabled ? 2 : 1, errorOut);
    } else if (item.id == "perf_transparency") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                        L"EnableTransparency", enabled ? 1 : 0, errorOut);
    } else if (item.id == "theme_dark_apps") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                        L"AppsUseLightTheme", enabled ? 0 : 1, errorOut);
    } else if (item.id == "theme_dark_system") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                        L"SystemUsesLightTheme", enabled ? 0 : 1, errorOut);
    } else if (item.id == "privacy_bing_search") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Policies\\Microsoft\\Windows\\Explorer",
                        L"DisableSearchBoxSuggestions", enabled ? 0 : 1, errorOut);
    } else if (item.id == "security_verbose_status") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
                        L"VerboseStatus", enabled ? 1 : 0, errorOut);
    } else if (item.id == "uac_enable_lua") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
                        L"EnableLUA", enabled ? 1 : 0, errorOut);
    } else if (item.id == "uac_secure_desktop") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
                        L"PromptOnSecureDesktop", enabled ? 1 : 0, errorOut);
    } else if (item.id == "uac_admin_prompt") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
                        L"ConsentPromptBehaviorAdmin", enabled ? 5 : 0, errorOut);
    } else if (item.id == "uac_installer_detect") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
                        L"EnableInstallerDetection", enabled ? 1 : 0, errorOut);
    } else if (item.id == "defender_realtime") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows Defender\\Real-Time Protection",
                        L"DisableRealtimeMonitoring", enabled ? 0 : 1, errorOut);
        writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows Defender\\Real-Time Protection",
                   L"DisableBehaviorMonitoring", enabled ? 0 : 1);
    } else if (item.id == "defender_antispyware") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows Defender",
                        L"DisableAntiSpyware", enabled ? 0 : 1, errorOut);
    } else if (item.id == "defender_cloud") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows Defender\\Spynet",
                        L"SpynetReporting", enabled ? 2 : 0, errorOut);
    } else if (item.id == "defender_samples") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows Defender\\Spynet",
                        L"SubmitSamplesConsent", enabled ? 1 : 2, errorOut);
    } else if (item.id == "defender_smartscreen") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows\\System",
                        L"EnableSmartScreen", enabled ? 1 : 0, errorOut);
    } else if (item.id == "defender_pua") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows Defender",
                        L"PUAProtection", enabled ? 1 : 0, errorOut);
    } else if (item.id == "default_context_menu") {
        if (enabled) {
            ok = writeStr(HKEY_CURRENT_USER, "Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}\\InprocServer32",
                          nullptr, "", errorOut);
        } else {
            LONG res = RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}");
            ok = (res == ERROR_SUCCESS || res == ERROR_FILE_NOT_FOUND);
        }
    } else if (item.id == "win10_news_interests") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Feeds",
                        L"ShellFeedsTaskbarViewMode", enabled ? 0 : 2, errorOut);
    } else if (item.id == "win10_cortana_button") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                        L"ShowCortanaButton", enabled ? 1 : 0, errorOut);
    } else if (item.id == "win10_people_bar") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced\\People",
                        L"PeopleBand", enabled ? 1 : 0, errorOut);
    } else if (item.id == "win10_meet_now") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer",
                        L"HideSCAMeetNow", enabled ? 0 : 1, errorOut);
    } else if (item.id == "win10_timeline") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows\\System",
                        L"EnableActivityFeed", enabled ? 1 : 0, errorOut);
        writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows\\System",
                   L"PublishUserActivities", enabled ? 1 : 0);
        writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows\\System",
                   L"UploadUserActivities", enabled ? 1 : 0);
    } else if (item.id == "win10_action_center") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Policies\\Microsoft\\Windows\\Explorer",
                        L"DisableNotificationCenter", enabled ? 0 : 1, errorOut);
    } else if (item.id == "win10_classic_volume") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\MTCUVC",
                        L"EnableMtcUvc", enabled ? 0 : 1, errorOut);
    } else if (item.id == "win10_search_highlights") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\SearchSettings",
                        L"IsDynamicSearchBoxEnabled", enabled ? 1 : 0, errorOut);
    } else if (item.id == "privacy_telemetry") {
        ok = writeDword(HKEY_LOCAL_MACHINE, "SOFTWARE\\Policies\\Microsoft\\Windows\\DataCollection",
                        L"AllowTelemetry", enabled ? 1 : 0, errorOut);
    } else if (item.id == "privacy_ads") {
        const QString cdm = "Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager";
        DWORD v = enabled ? 1 : 0;
        ok = writeDword(HKEY_CURRENT_USER, cdm, L"SubscribedContent-338389Enabled", v, errorOut);
        writeDword(HKEY_CURRENT_USER, cdm, L"SubscribedContent-338388Enabled", v);
        writeDword(HKEY_CURRENT_USER, cdm, L"SystemPaneSuggestionsEnabled", v);
        writeDword(HKEY_CURRENT_USER, cdm, L"SoftLandingEnabled", v);
    } else if (item.id == "clipboard_history") {
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Clipboard", L"EnableClipboardHistory", enabled ? 1 : 0, errorOut);
    } else if (item.isCustom) {
        HKEY root = hiveFromName(item.regHive);
        QString valStr = enabled ? item.enabledVal : item.disabledVal;
        if (item.regType == "SZ") {
            ok = writeStr(root, item.regPath, item.regValueName.toStdWString().c_str(), valStr, errorOut);
        } else {
            ok = writeDword(root, item.regPath, item.regValueName.toStdWString().c_str(), static_cast<DWORD>(valStr.toUInt()), errorOut);
        }
    }

    if (ok) {
        item.isEnabled = enabled;
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
    return ok;
}