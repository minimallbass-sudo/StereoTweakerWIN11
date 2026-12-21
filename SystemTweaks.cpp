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
                                   REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr);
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

    bool widgetsOn = (readDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"TaskbarDa", 1) == 1);
    list.append({
        "taskbar_widgets", "Виджеты",
        "Виджеты (Погода и новости) на панели задач",
        "Показывает кнопку виджетов в левом углу панели задач и держит фоновый процесс WebView2.",
        "Быстрый просмотр погоды, пробок и ленты MSN.",
        "При отключении освобождается ОЗУ и пропадает навязчивая лента новостей при случайном наведении мыши.",
        widgetsOn
    });

    // 5. Контекстное меню по умолчанию
    bool isClassic = hasValue(HKEY_CURRENT_USER, "Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}\\InprocServer32", nullptr);
    list.append({
        "default_context_menu", "Контекстное меню",
        "Классическое контекстное меню по умолчанию",
        "Заменяет урезанное меню Windows 11 на полное классическое меню сразу по ПКМ.",
        "Показывает все программы и быстрые команды StereoTweaker без нажатия «Показать дополнительные параметры».",
        "При отключении вернётся стандартное компактное меню Windows 11 (требуется перезапуск Проводника).",
        isClassic
    });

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
        ok = writeDword(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                        L"TaskbarDa", enabled ? 1 : 0, errorOut);
    } else if (item.id == "default_context_menu") {
        if (enabled) {
            ok = writeStr(HKEY_CURRENT_USER, "Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}\\InprocServer32",
                          nullptr, "", errorOut);
        } else {
            LONG res = RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}");
            ok = (res == ERROR_SUCCESS || res == ERROR_FILE_NOT_FOUND);
        }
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