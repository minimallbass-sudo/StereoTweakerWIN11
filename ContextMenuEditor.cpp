#include "ContextMenuEditor.h"
#include <QSettings>
#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <QFileInfo>
#include <QDir>
#include <QStandardPaths>
#include <QDateTime>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <vector>

namespace {
    constexpr wchar_t kClassicMenuClsidPath[] = L"Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}\\InprocServer32";
    constexpr wchar_t kClassicMenuRootPath[]  = L"Software\\Classes\\CLSID\\{86ca1aa0-34aa-4e8b-a509-50c905bae2a2}";
    constexpr wchar_t kBlockedShellExtPath[]  = L"Software\\Microsoft\\Windows\\CurrentVersion\\Shell Extensions\\Blocked";
    constexpr DWORD kCmdFlagSepBefore = 0x20; // ECF_SEPARATORBEFORE
    constexpr DWORD kCmdFlagSepAfter  = 0x40; // ECF_SEPARATORAFTER

    void notifyShellChanged() {
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }

    QString expandEnv(const QString& input) {
        if (!input.contains('%')) return input;
        std::wstring wIn = input.toStdWString();
        DWORD needed = ExpandEnvironmentStringsW(wIn.c_str(), nullptr, 0);
        if (needed == 0 || needed > 4096) return input;
        std::vector<wchar_t> buf(needed + 1, L'\0');
        DWORD written = ExpandEnvironmentStringsW(wIn.c_str(), buf.data(), needed);
        if (written == 0) return input;
        return QString::fromWCharArray(buf.data());
    }

    QString readRegString(HKEY root, const QString& subKey, const wchar_t* valueName = nullptr, bool expand = true) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
            return QString();
        }
        DWORD type = 0;
        DWORD sz = 0;
        LONG probe = RegQueryValueExW(hKey, valueName, nullptr, &type, nullptr, &sz);
        if (probe != ERROR_SUCCESS || sz == 0 || sz > 65536 || (type != REG_SZ && type != REG_EXPAND_SZ)) {
            RegCloseKey(hKey);
            return QString();
        }

        size_t wcharCount = (sz / sizeof(wchar_t)) + 2;
        std::vector<wchar_t> buf(wcharCount, L'\0');
        DWORD readBytes = sz;
        QString out;
        if (RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(buf.data()), &readBytes) == ERROR_SUCCESS) {
            size_t len = wcsnlen(buf.data(), readBytes / sizeof(wchar_t));
            out = QString::fromWCharArray(buf.data(), static_cast<int>(len));
            if (expand && type == REG_EXPAND_SZ) {
                out = expandEnv(out);
            }
        }
        RegCloseKey(hKey);
        return out;
    }

    bool readRegDword(HKEY root, const QString& subKey, const wchar_t* valueName, DWORD& outVal) {
        outVal = 0;
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
            return false;
        }
        DWORD type = 0;
        DWORD sz = sizeof(DWORD);
        DWORD val = 0;
        LONG res = RegQueryValueExW(hKey, valueName, nullptr, &type, reinterpret_cast<LPBYTE>(&val), &sz);
        RegCloseKey(hKey);
        if (res == ERROR_SUCCESS && type == REG_DWORD) {
            outVal = val;
            return true;
        }
        return false;
    }

    bool hasRegValue(HKEY root, const QString& subKey, const wchar_t* valueName) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
            return false;
        }
        DWORD type = 0;
        DWORD sz = 0;
        LONG res = RegQueryValueExW(hKey, valueName, nullptr, &type, nullptr, &sz);
        RegCloseKey(hKey);
        return (res == ERROR_SUCCESS);
    }

    bool writeRegStr(HKEY hKey, const wchar_t* name, const QString& val) {
        std::wstring w = val.toStdWString();
        return RegSetValueExW(hKey, name, 0, REG_SZ,
                              reinterpret_cast<const BYTE*>(w.c_str()),
                              static_cast<DWORD>((w.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    }

    bool writeRegDword(HKEY hKey, const wchar_t* name, DWORD val) {
        return RegSetValueExW(hKey, name, 0, REG_DWORD,
                              reinterpret_cast<const BYTE*>(&val), sizeof(val)) == ERROR_SUCCESS;
    }

    QString stripMnemonic(QString s) {
        s.replace("&&", QChar(0x0001));
        s.remove('&');
        s.replace(QChar(0x0001), "&");
        return s.trimmed();
    }

    QString resolveMenuTitle(const QString& raw, const QString& fallback) {
        QString src = raw.trimmed();
        if (src.isEmpty()) return stripMnemonic(fallback);
        if (src.startsWith('@')) {
            QString resolved = ContextMenuEditor::resolveIndirectString(src);
            if (!resolved.isEmpty() && !resolved.startsWith('@')) {
                return stripMnemonic(resolved);
            }
        }
        return stripMnemonic(src);
    }

    QString stripOrderPrefix(const QString& keyName) {
        static const QRegularExpression re("^\\d{2,3}_");
        QString stripped = keyName;
        stripped.remove(re);
        return stripped.isEmpty() ? keyName : stripped;
    }

    QString parentRegPath(const QString& fullPath) {
        int pos = fullPath.lastIndexOf('\\');
        return (pos > 0) ? fullPath.left(pos) : QString();
    }

    bool copyRegTree(HKEY srcRoot, const QString& srcPath, HKEY dstRoot, const QString& dstPath, LONG* errOut = nullptr) {
        HKEY hSrc = nullptr;
        LONG r = RegOpenKeyExW(srcRoot, srcPath.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hSrc);
        if (r != ERROR_SUCCESS) {
            if (errOut) *errOut = r;
            return false;
        }
        HKEY hDst = nullptr;
        r = RegCreateKeyExW(dstRoot, dstPath.toStdWString().c_str(), 0, nullptr,
                            REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS | KEY_WOW64_64KEY, nullptr, &hDst, nullptr);
        if (r != ERROR_SUCCESS) {
            RegCloseKey(hSrc);
            if (errOut) *errOut = r;
            return false;
        }
        r = RegCopyTreeW(hSrc, nullptr, hDst);
        RegCloseKey(hDst);
        RegCloseKey(hSrc);
        if (errOut) *errOut = r;
        return (r == ERROR_SUCCESS);
    }

    QStringList splitClsids(const QString& clsidField) {
        QStringList list;
        for (QString part : clsidField.split(';', Qt::SkipEmptyParts)) {
            part = part.trimmed();
            if (!part.isEmpty()) {
                if (!part.startsWith('{')) part.prepend('{');
                if (!part.endsWith('}')) part.append('}');
                list.append(part);
            }
        }
        return list;
    }

    bool isClsidBlocked(const QString& clsidField) {
        QStringList clsids = splitClsids(clsidField);
        if (clsids.isEmpty()) return false;

        const QString blockedPath = QString::fromWCharArray(kBlockedShellExtPath);
        for (const QString& c : clsids) {
            if (hasRegValue(HKEY_CURRENT_USER, blockedPath, c.toStdWString().c_str())) {
                return true;
            }
        }
        return false;
    }

    QStringList collectPackageClsids(HKEY root, const QString& pkgKeyPrefix, const QString& pkgStr) {
        QStringList found;
        QString classSubPath = QString("%1\\%2\\Class").arg(pkgKeyPrefix, pkgStr);
        HKEY hClassRoot = nullptr;
        if (RegOpenKeyExW(root, classSubPath.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hClassRoot) != ERROR_SUCCESS) {
            return found;
        }

        wchar_t clsidBuf[128];
        DWORD idx = 0;
        while (true) {
            DWORD cLen = 128;
            if (RegEnumKeyExW(hClassRoot, idx++, clsidBuf, &cLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
                break;
            }
            QString clsid = QString::fromWCharArray(clsidBuf, static_cast<int>(cLen)).trimmed();
            if (!clsid.isEmpty()) {
                if (!clsid.startsWith('{')) clsid.prepend('{');
                if (!clsid.endsWith('}')) clsid.append('}');
                QString fullCls = classSubPath + "\\" + clsid;
                QString dllPath = readRegString(root, fullCls, L"DllPath");
                if (!dllPath.isEmpty() && !found.contains(clsid, Qt::CaseInsensitive)) {
                    found.append(clsid);
                }
            }
        }
        RegCloseKey(hClassRoot);
        return found;
    }

    QString readPackageDisplayName(HKEY root, const QString& pkgKeyPrefix, const QString& pkgStr) {
        QString serverKey = QString("%1\\%2\\Server\\0").arg(pkgKeyPrefix, pkgStr);
        QString name = readRegString(root, serverKey, L"DisplayName");
        if (name.isEmpty()) name = readRegString(root, serverKey, L"ApplicationDisplayName");
        if (name.startsWith("ms-resource:", Qt::CaseInsensitive) || name.startsWith('@')) {
            QString resolved = ContextMenuEditor::resolveIndirectString(name);
            if (!resolved.isEmpty() && !resolved.startsWith("ms-resource:", Qt::CaseInsensitive) && !resolved.startsWith('@')) {
                name = resolved;
            } else {
                name.clear();
            }
        }
        return name.trimmed();
    }

    QString detectAppName(const QString& title, const QString& command, const QString& clsid, const QString& keyName) {
        QString combined = (command + " " + title + " " + keyName).toLower();
        if (combined.contains("nanazip")) return "NanaZip";
        if (combined.contains("7z") || combined.contains("7-zip")) return "7-Zip";
        if (combined.contains("winrar") || combined.contains("rar.exe")) return "WinRAR";
        if (combined.contains("code.exe") || combined.contains("vscode") || combined.contains("visual studio code") || combined.contains("anycode")) return "VS Code / Dev";
        if (combined.contains("cursor")) return "Cursor";
        if (combined.contains("git_gui") || combined.contains("git_shell") || combined.contains("git-bash")) return "Git";
        if (combined.contains("xnview")) return "XnView MP";
        if (combined.contains("treesize")) return "TreeSize Free";
        if (combined.contains("notepad++")) return "Notepad++";
        if (combined.contains("notepad")) return "Блокнот";
        if (combined.contains("powershell") || combined.contains("wt.exe") || combined.contains("cmd.exe")) return "Терминал";
        if (combined.contains("wsl")) return "WSL";
        if (combined.contains("nvidia") || combined.contains("nvapp") || combined.contains("nvcpl")) return "NVIDIA";
        if (combined.contains("onedrive") || combined.contains("filesyncex")) return "OneDrive";
        if (combined.contains("drivefs") || combined.contains("google drive")) return "Google Drive";
        if (combined.contains("vlc")) return "VLC";
        if (combined.contains("photoshop")) return "Photoshop";
        if (combined.contains("premiere")) return "Premiere Pro";
        if (combined.contains("davinci") || combined.contains("resolve")) return "DaVinci Resolve";
        if (combined.contains("stereotree")) return "StereoTree";
        if (combined.contains("display.dll") || combined.contains("themecpl.dll")) return "Windows 11";
        if (combined.contains("defender") || clsid.contains("09A47860-11B0-4DA5-AFA5-26D86198A780", Qt::CaseInsensitive)) return "Defender";
        if (combined.contains("phone") || combined.contains("телефон")) return "Связь с телефоном";

        int exePos = command.indexOf(".exe", 0, Qt::CaseInsensitive);
        if (exePos > 0) {
            int start = command.lastIndexOf('\\', exePos);
            if (start < 0) start = command.lastIndexOf('/', exePos);
            if (start < 0) start = command.lastIndexOf('"', exePos);
            QString exeName = command.mid(start + 1, exePos - start + 3).trimmed();
            if (!exeName.isEmpty()) return exeName;
        }
        return !clsid.isEmpty() ? "Расширение" : "Система";
    }

    QString friendlyNameForKnownClsid(const QString& clsid, const QString& fallbackKey) {
        if (clsid.compare("{09A47860-11B0-4DA5-AFA5-26D86198A780}", Qt::CaseInsensitive) == 0)
            return "Сканировать с помощью Microsoft Defender";
        if (clsid.compare("{E2BF9676-5F8F-435C-97EB-11607A5BEDF7}", Qt::CaseInsensitive) == 0)
            return "Поделиться";
        if (clsid.compare("{679f85cb-0220-4080-b29b-5540cc05aab6}", Qt::CaseInsensitive) == 0)
            return "Добавить в избранное";
        if (clsid.compare("{a2a9545d-a0c2-42b4-9708-a0b2badd77c8}", Qt::CaseInsensitive) == 0)
            return "Закрепить на начальном экране";
        if (clsid.compare("{596AB062-B4D2-4215-9F74-E9109B0A8153}", Qt::CaseInsensitive) == 0)
            return "Восстановить прежнюю версию";
        if (clsid.compare("{7BA4C740-9E81-11CF-99D3-00AA004AE837}", Qt::CaseInsensitive) == 0)
            return "Отправить";
        if (clsid.compare("{D969A300-E7FF-11d0-A93B-00A0C90F2719}", Qt::CaseInsensitive) == 0)
            return "Создать";
        if (clsid.compare("{F81E9010-6EA4-11CE-A7FF-00AA003CA9F6}", Qt::CaseInsensitive) == 0)
            return "Предоставить доступ";
        if (clsid.compare("{09799AFB-AD67-11d1-ABCD-00C04FC30936}", Qt::CaseInsensitive) == 0)
            return "Открыть с помощью";

        QString kLow = fallbackKey.trimmed().toLower();
        if (kLow.contains("filesyncex")) return "OneDrive (синхронизация)";
        if (kLow.contains("drivefs")) return "Google Диск";
        if (kLow.contains("nvappdesktopcontext")) return "NVIDIA App";
        if (kLow.contains("nvcpldesktopcontext")) return "Панель управления NVIDIA";
        if (kLow == "workfolders") return "Рабочие папки";
        if (kLow == "sharing") return "Предоставить доступ";
        if (kLow == "new") return "Создать";
        if (kLow.contains("7-zip")) return "7-Zip";
        if (kLow.contains("winrar")) return "WinRAR";
        if (kLow.contains("teracopy")) return "TeraCopy";
        if (kLow.contains("ultraiso")) return "UltraISO";
        if (kLow.contains("tortoise")) return fallbackKey.trimmed();

        if (!clsid.isEmpty()) {
            QString clsDesc = readRegString(HKEY_CLASSES_ROOT, "CLSID\\" + clsid, nullptr);
            if (!clsDesc.isEmpty() && !clsDesc.startsWith('{') && clsDesc.size() < 64) {
                return resolveMenuTitle(clsDesc, fallbackKey.trimmed());
            }
        }
        return fallbackKey.trimmed();
    }

    QString defaultIconForSystemId(const QString& id) {
        if (id == "display") return "%SystemRoot%\\System32\\display.dll,-1";
        if (id == "personalize") return "%SystemRoot%\\System32\\themecpl.dll,-1";
        if (id == "refresh") return "shell32.dll,-16739";
        if (id == "new") return "shell32.dll,-319";
        if (id == "open") return "shell32.dll,-1";
        if (id == "open_with") return "shell32.dll,-134";
        if (id == "share") return "imageres.dll,-5313";
        if (id == "copy_path") return "shell32.dll,-16763";
        if (id == "props" || id == "props_bg") return "shell32.dll,-24";
        if (id == "compress") return "imageres.dll,-174";
        return QString();
    }

    QVector<MenuSubItem> defaultSubItemsForSystem(const QString& id) {
        QVector<MenuSubItem> subs;
        if (id == "open_with") {
            subs.append({"Выбрать другое приложение", "", "other_app", "", true, true});
        } else if (id == "share") {
            subs.append({"Быстрый доступ поблизости", "", "nearby", "", true, true});
            subs.append({"Почта / Контакты", "", "mail", "", true, true});
        } else if (id == "compress") {
            subs.append({"ZIP-архив (.zip)", "", "zip", "", true, true});
            subs.append({"7Z-архив (.7z)", "", "7z", "", true, true});
            subs.append({"TAR-архив (.tar)", "", "tar", "", true, true});
        } else if (id == "view") {
            subs.append({"Крупные значки", "", "large", "", true, true});
            subs.append({"Обычные значки", "", "medium", "", true, true});
            subs.append({"Мелкие значки", "", "small", "", true, true});
            subs.append({"Выровнять по сетке", "", "snap_grid", "", true, true});
        } else if (id == "sort") {
            subs.append({"По имени", "", "name", "", true, true});
            subs.append({"По размеру", "", "size", "", true, true});
            subs.append({"По типу элемента", "", "type", "", true, true});
            subs.append({"По дате изменения", "", "date", "", true, true});
        } else if (id == "new") {
            subs.append({"Папка", "", "folder", "shell32.dll,3", true, true});
            subs.append({"Ярлык", "", "shortcut", "shell32.dll,263", true, true});
            subs.append({"Текстовый документ", "", "txt", "notepad.exe,0", true, true});
        }
        return subs;
    }

    void appendBuiltinWin11Items(ContextTarget target, MenuViewLayer layer, QVector<ScannedMenuEntry>& out) {
        const bool isModern = (layer == MenuViewLayer::ModernWin11);
        auto addSys = [&](const QString& id, const QString& title, const QString& shortcut,
                          bool sub, int sortGroup, bool sepAfter = false,
                          const QString& clsid = QString(), const QString& icon = QString()) {
            ScannedMenuEntry e;
            e.title = title;
            e.rawTitle = title;
            e.verbKeyName = "00_sys_" + id;
            e.shortcutHint = shortcut;
            e.appName = "Windows 11";
            e.iconPath = icon.isEmpty() ? defaultIconForSystemId(id) : icon;
            e.clsid = clsid;
            e.hiveName = "SYS";
            e.regKeyPath = "SYS::" + id;
            e.scopeLabel = "Системное";
            e.category = MenuEntryCategory::SystemBuiltin;
            e.sortGroup = sortGroup;
            e.separatorAfter = sepAfter;
            e.hasSubmenu = sub;
            e.isHandler = !clsid.isEmpty();
            e.worksInModernMenu = true;
            e.isClassicOnly = false;
            e.isModernVisible = clsid.isEmpty() ? true : !isClsidBlocked(clsid);
            e.isClassicVisible = e.isModernVisible;
            e.canToggle = !clsid.isEmpty();
            e.canEdit = false;
            e.canReorder = false;
            e.canRenameKey = false;
            e.canDeletePermanently = false;
            e.menuLayerNote = clsid.isEmpty()
                ? "Встроенный пункт Проводника Windows 11 (нельзя скрыть через реестр)."
                : "Системный CLSID — можно скрывать через Shell Extensions\\Blocked (действует и в новом, и в классическом меню).";
            if (sub) {
                e.subItems = defaultSubItemsForSystem(id);
            }
            out.append(e);
        };

        if (target == ContextTarget::DesktopBackground) {
            addSys("view", "Вид", "", true, 1);
            addSys("sort", "Сортировка", "", true, 1);
            addSys("refresh", "Обновить", "F5", false, 1, true);
            addSys("new", "Создать", "", true, 2, true);
        } else if (target == ContextTarget::FolderBackground) {
            addSys("view", "Вид", "", true, 1);
            addSys("sort", "Сортировка", "", true, 1);
            addSys("group", "Группировка", "", true, 1);
            addSys("refresh", "Обновить", "F5", false, 1, true);
            addSys("new", "Создать", "", true, 2, true);
            addSys("props_bg", "Свойства", "Alt+Enter", false, 3);
        } else {
            addSys("open", "Открыть", "Enter", false, 0);
            if (target != ContextTarget::Folders) {
                addSys("open_with", "Открыть с помощью", "", true, 1, false, "{09799AFB-AD67-11d1-ABCD-00C04FC30936}");
            }
            addSys("fav", "Добавить в избранное", "", false, 1, false, "{679f85cb-0220-4080-b29b-5540cc05aab6}");
            if (isModern) {
                addSys("share", "Поделиться", "", true, 1, false, "{E2BF9676-5F8F-435C-97EB-11607A5BEDF7}");
                addSys("compress", "Сжать до...", "", true, 1);
            }
            addSys("copy_path", "Копировать как путь", "Ctrl+Shift+C", false, 1, true);
            addSys("props", "Свойства", "Alt+Enter", false, 3);
        }
    }

    struct PkgRule {
        QString matchSubstr;
        QString title;
        QString appName;
        bool hasSub;
        bool files;
        bool folders;
        bool background;
        QVector<MenuSubItem> subs;
    };

    void scanPackagedComRoot(HKEY root, const QString& hiveName, const QString& pkgKeyPrefix,
                             ContextTarget target, QVector<ScannedMenuEntry>& out) {
        HKEY hPkgRoot = nullptr;
        if (RegOpenKeyExW(root, pkgKeyPrefix.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hPkgRoot) != ERROR_SUCCESS) {
            return;
        }

        const QVector<PkgRule> rules = {
            {"nanazip", "NanaZip", "NanaZip", true, true, true, false, {
                {"Извлечь здесь", "", "extract_here", "", true, true},
                {"Извлечь в папку", "", "extract_folder", "", true, true},
                {"Добавить в архив...", "", "add_archive", "", true, true}
            }},
            {"winrar", "WinRAR", "WinRAR", true, true, true, false, {
                {"Извлечь файлы...", "", "extract_files", "", true, true},
                {"Извлечь здесь", "", "extract_here", "", true, true},
                {"Добавить в архив...", "", "add_rar", "", true, true}
            }},
            {"7zip", "7-Zip", "7-Zip", true, true, true, false, {
                {"Распаковать здесь", "", "extract_here", "", true, true},
                {"Добавить в архив...", "", "add_archive", "", true, true}
            }},
            {"windowsterminal", "Открыть в Терминале", "Терминал", false, false, true, true, {}},
            {"windowsnotepad", "Изменить в Блокноте", "Блокнот", false, true, false, false, {}},
            {"microsoft.paint", "Изменить в Paint", "Paint", false, true, false, false, {}},
            {"windows.photos", "Открыть в Фотографиях", "Фотографии", false, true, false, false, {}},
            {"clipchamp", "Изменить в Clipchamp", "Clipchamp", false, true, false, false, {}},
            {"visualstudiocode", "Открыть в Code", "VS Code", false, true, true, true, {}},
            {"treesizefreecontextmenu", "TreeSize Free", "TreeSize Free", false, false, true, true, {}},
            {"onedrivesync", "OneDrive", "OneDrive", true, true, true, false, {
                {"Всегда хранить на этом устройстве", "", "keep", "", true, true},
                {"Освободить место", "", "free", "", true, true}
            }},
            {"yourphone", "Отправить на телефон", "Связь с телефоном", false, true, false, false, {}},
            {"phoneexperience", "Отправить на телефон", "Связь с телефоном", false, true, false, false, {}},
            {"hoptodesk.sendmenu", "Отправить через HopToDesk", "HopToDesk", false, true, false, false, {}},
            {"notepad++", "Изменить в Notepad++", "Notepad++", false, true, false, false, {}},
            {"powertoys", "PowerToys", "PowerToys", true, true, true, false, {}},
            {"sharex", "Загрузить в ShareX", "ShareX", false, true, false, false, {}},
            {"peazip", "PeaZip", "PeaZip", true, true, true, false, {}},
            {"bandizip", "Bandizip", "Bandizip", true, true, true, false, {}}
        };

        const bool isBg = (target == ContextTarget::DesktopBackground || target == ContextTarget::FolderBackground);
        const bool isFolder = (target == ContextTarget::Folders);
        const bool isFile = (target == ContextTarget::AllFiles || target == ContextTarget::FileExtension);

        wchar_t pkgName[512];
        DWORD idx = 0;
        while (true) {
            DWORD len = 512;
            if (RegEnumKeyExW(hPkgRoot, idx++, pkgName, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
                break;
            }
            QString pkgStr = QString::fromWCharArray(pkgName, static_cast<int>(len));
            QString pkgLower = pkgStr.toLower();

            const PkgRule* matched = nullptr;
            for (const auto& r : rules) {
                if (pkgLower.contains(r.matchSubstr)) {
                    matched = &r;
                    break;
                }
            }
            if (!matched) continue;

            if ((isBg && !matched->background) ||
                (isFolder && !matched->folders) ||
                (isFile && !matched->files)) {
                continue;
            }

            QStringList allClsids = collectPackageClsids(root, pkgKeyPrefix, pkgStr);
            if (allClsids.isEmpty()) continue;

            QString displayTitle = matched->title;
            QString serverDisp = readPackageDisplayName(root, pkgKeyPrefix, pkgStr);
            QString appName = !serverDisp.isEmpty() ? serverDisp : matched->appName;

            bool merged = false;
            for (auto& existing : out) {
                if (existing.title == displayTitle && existing.category == MenuEntryCategory::ModernPackage) {
                    QStringList mergedList = splitClsids(existing.clsid);
                    for (const QString& c : allClsids) {
                        if (!mergedList.contains(c, Qt::CaseInsensitive)) {
                            mergedList.append(c);
                        }
                    }
                    existing.clsid = mergedList.join(';');
                    existing.isModernVisible = !isClsidBlocked(existing.clsid);
                    existing.isClassicVisible = existing.isModernVisible;
                    merged = true;
                    break;
                }
            }
            if (merged) continue;

            ScannedMenuEntry entry;
            entry.title = displayTitle;
            entry.rawTitle = pkgStr;
            entry.verbKeyName = displayTitle;
            entry.appName = appName;
            entry.clsid = allClsids.join(';');
            entry.hiveName = hiveName;
            entry.regKeyPath = pkgKeyPrefix + "\\" + pkgStr;
            entry.scopeLabel = "Новое меню Win 11";
            entry.category = MenuEntryCategory::ModernPackage;
            entry.sortGroup = 2;
            entry.hasSubmenu = matched->hasSub;
            entry.isHandler = true;
            entry.worksInModernMenu = true;
            entry.isClassicOnly = false;
            entry.isModernVisible = !isClsidBlocked(entry.clsid);
            entry.isClassicVisible = entry.isModernVisible;
            entry.canToggle = true;
            entry.canEdit = false;
            entry.canReorder = false;
            entry.canRenameKey = false;
            entry.canDeletePermanently = false;
            entry.menuLayerNote = "Работает прямо в новом меню Windows 11! Снятие галочки блокирует CLSID через Shell Extensions\\Blocked (нужен перезапуск Проводника).";
            entry.subItems = matched->subs;
            out.append(entry);
        }

        RegCloseKey(hPkgRoot);
    }

    void appendModernPackagedExtensions(ContextTarget target, QVector<ScannedMenuEntry>& out) {
        scanPackagedComRoot(HKEY_LOCAL_MACHINE, "HKLM", "SOFTWARE\\Classes\\PackagedCom\\Package", target, out);
        scanPackagedComRoot(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\PackagedCom\\Package", target, out);
    }

    QVector<MenuSubItem> readShellSubItems(HKEY hRoot, const QString& itemKeyPath) {
        QVector<MenuSubItem> result;
        QString disabledRaw = readRegString(hRoot, itemKeyPath, L"StereoDisabledSubs", false);
        QStringList disabledSet = disabledRaw.split(";;", Qt::SkipEmptyParts);

        QString subCmds = readRegString(hRoot, itemKeyPath, L"SubCommands", false);
        if (!subCmds.isEmpty()) {
            QStringList parts = subCmds.split(";;", Qt::SkipEmptyParts);
            for (int i = 0; i < parts.size(); ++i) {
                QString pStr = parts[i].trimmed();
                QString title = pStr.section('|', 0, 0).trimmed();
                QString cmd = pStr.section('|', 1).trimmed();
                if (title.isEmpty()) title = pStr;
                QString id = QString::number(i);
                result.append({resolveMenuTitle(title, title), cmd, id, QString(), !disabledSet.contains(id), false});
            }
        }

        QString nestedShell = itemKeyPath + "\\shell";
        HKEY hSubShell = nullptr;
        if (RegOpenKeyExW(hRoot, nestedShell.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hSubShell) == ERROR_SUCCESS) {
            wchar_t subName[256];
            DWORD idx = 0;
            while (true) {
                DWORD len = 256;
                if (RegEnumKeyExW(hSubShell, idx++, subName, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
                    break;
                }
                QString kName = QString::fromWCharArray(subName, static_cast<int>(len));
                QString subPath = nestedShell + "\\" + kName;
                QString sRaw = readRegString(hRoot, subPath, L"MUIVerb", false);
                if (sRaw.isEmpty()) sRaw = readRegString(hRoot, subPath, nullptr, false);
                QString sTitle = resolveMenuTitle(sRaw, kName);
                QString sCmd = readRegString(hRoot, subPath + "\\command", nullptr);
                QString sIcon = readRegString(hRoot, subPath, L"Icon");
                result.append({sTitle, sCmd, kName, sIcon, !disabledSet.contains(kName), false});
            }
            RegCloseKey(hSubShell);
        }

        return result;
    }

    void scanShellBranch(HKEY hRoot, const QString& hiveName, const QString& shellKeyPath,
                         const QString& scopeLabel, QVector<ScannedMenuEntry>& out) {
        HKEY hShell = nullptr;
        if (RegOpenKeyExW(hRoot, shellKeyPath.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hShell) != ERROR_SUCCESS) {
            return;
        }

        wchar_t subName[256];
        DWORD idx = 0;
        while (true) {
            DWORD len = 256;
            if (RegEnumKeyExW(hShell, idx++, subName, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
                break;
            }
            QString keyName = QString::fromWCharArray(subName, static_cast<int>(len));
            if (keyName.startsWith('.') || keyName.compare("EditStickers", Qt::CaseInsensitive) == 0) {
                continue;
            }

            QString fullItemPath = shellKeyPath + "\\" + keyName;

            QString rawTitle = readRegString(hRoot, fullItemPath, L"MUIVerb", false);
            if (rawTitle.isEmpty()) rawTitle = readRegString(hRoot, fullItemPath, nullptr, false);
            QString title = resolveMenuTitle(rawTitle, keyName);

            QString cmd = readRegString(hRoot, fullItemPath + "\\command", nullptr);
            if (cmd.isEmpty()) {
                cmd = readRegString(hRoot, fullItemPath + "\\shell\\open\\command", nullptr);
            }
            QString iconPath = readRegString(hRoot, fullItemPath, L"Icon");
            QString position = readRegString(hRoot, fullItemPath, L"Position", false);
            QString appliesTo = readRegString(hRoot, fullItemPath, L"AppliesTo", false);

            DWORD cmdFlags = 0;
            readRegDword(hRoot, fullItemPath, L"CommandFlags", cmdFlags);
            bool sepBefore = ((cmdFlags & kCmdFlagSepBefore) != 0) || hasRegValue(hRoot, fullItemPath, L"SeparatorBefore");
            bool sepAfter  = ((cmdFlags & kCmdFlagSepAfter) != 0)  || hasRegValue(hRoot, fullItemPath, L"SeparatorAfter");

            bool isExtended = hasRegValue(hRoot, fullItemPath, L"Extended");
            bool hasUac     = hasRegValue(hRoot, fullItemPath, L"HasLUAShield");
            bool noWorkDir  = hasRegValue(hRoot, fullItemPath, L"NoWorkingDirectory");
            bool legacyDisabled = hasRegValue(hRoot, fullItemPath, L"LegacyDisable");
            bool progOnly   = hasRegValue(hRoot, fullItemPath, L"ProgrammaticAccessOnly");

            DWORD hideVel = 0;
            bool hiddenByVel = readRegDword(hRoot, fullItemPath, L"HideBasedOnVelocityId", hideVel) && hideVel == 0x639bc8;

            const bool isDesktopSys = (keyName.compare("Display", Qt::CaseInsensitive) == 0 ||
                                       keyName.compare("Personalize", Qt::CaseInsensitive) == 0);
            if (keyName.compare("Display", Qt::CaseInsensitive) == 0 && iconPath.isEmpty()) {
                iconPath = "%SystemRoot%\\System32\\display.dll,-1";
            } else if (keyName.compare("Personalize", Qt::CaseInsensitive) == 0 && iconPath.isEmpty()) {
                iconPath = "%SystemRoot%\\System32\\themecpl.dll,-1";
            }

            QVector<MenuSubItem> subs = readShellSubItems(hRoot, fullItemPath);
            bool hasSub = !subs.isEmpty() ||
                          hasRegValue(hRoot, fullItemPath, L"SubCommands") ||
                          hasRegValue(hRoot, fullItemPath, L"ExtendedSubCommandsKey");

            int sortGroup = 2;
            if (position.compare("Top", Qt::CaseInsensitive) == 0) sortGroup = 0;
            else if (position.compare("Bottom", Qt::CaseInsensitive) == 0 || isDesktopSys) sortGroup = 3;

            const bool isRunAs = (keyName.compare("runas", Qt::CaseInsensitive) == 0);
            const bool isCoreFolderVerb = (hiveName == "HKLM" &&
                shellKeyPath.contains("\\Folder\\shell", Qt::CaseInsensitive) &&
                (keyName.compare("open", Qt::CaseInsensitive) == 0 ||
                 keyName.compare("explore", Qt::CaseInsensitive) == 0 ||
                 keyName.compare("opennewprocess", Qt::CaseInsensitive) == 0 ||
                 keyName.compare("opennewtab", Qt::CaseInsensitive) == 0 ||
                 keyName.compare("opennewwindow", Qt::CaseInsensitive) == 0));

            ScannedMenuEntry entry;
            entry.title = title;
            entry.rawTitle = rawTitle.isEmpty() ? keyName : rawTitle;
            entry.verbKeyName = keyName;
            entry.command = cmd;
            entry.iconPath = iconPath;
            entry.position = position;
            entry.appliesTo = appliesTo;
            entry.hiveName = hiveName;
            entry.regKeyPath = fullItemPath;
            entry.scopeLabel = scopeLabel;
            entry.category = (isDesktopSys || isCoreFolderVerb) ? MenuEntryCategory::SystemBuiltin : MenuEntryCategory::CustomOrShell;
            entry.sortGroup = sortGroup;
            entry.separatorBefore = sepBefore;
            entry.separatorAfter = sepAfter;
            entry.isExtended = isExtended;
            entry.hasUacShield = hasUac;
            entry.noWorkingDirectory = noWorkDir;
            entry.isHiddenByVelocity = hiddenByVel;
            entry.hasSubmenu = hasSub;
            entry.isHandler = false;
            entry.worksInModernMenu = isDesktopSys;
            entry.isClassicOnly = !isDesktopSys;
            entry.isModernVisible = isDesktopSys ? (!legacyDisabled && !progOnly) : false;
            entry.isClassicVisible = !legacyDisabled && !hiddenByVel;
            entry.canToggle = !isRunAs && !isCoreFolderVerb;
            entry.canEdit = !isRunAs && !isCoreFolderVerb;
            entry.canReorder = !isRunAs && !isCoreFolderVerb;
            entry.canRenameKey = (hiveName == "HKCU" && !isRunAs && !isDesktopSys && !isCoreFolderVerb);
            entry.canDeletePermanently = !isRunAs && !isDesktopSys && !isCoreFolderVerb;
            entry.appName = detectAppName(title, cmd + " " + rawTitle, QString(), keyName);
            entry.menuLayerNote = isDesktopSys
                ? "Системный пункт рабочего стола Windows 11 (отображается и в новом, и в классическом меню)."
                : (hiveName == "HKCU"
                    ? "Классический shell-пункт (в Windows 11 находится за «Показать дополнительные параметры» / Shift+F10). Можно менять порядок (переименование ключа), название, команду, иконку, позицию и разделители."
                    : "Классический shell-пункт HKLM (за «Показать дополнительные параметры» / Shift+F10). Для изменения нужны права администратора или нажмите «Дублировать в HKCU».");
            entry.subItems = subs;

            out.append(entry);
        }

        RegCloseKey(hShell);
    }

    void scanHandlersBranch(HKEY hRoot, const QString& hiveName, const QString& handlersKeyPath,
                            const QString& scopeLabel, QVector<ScannedMenuEntry>& out) {
        HKEY hHandlers = nullptr;
        if (RegOpenKeyExW(hRoot, handlersKeyPath.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hHandlers) != ERROR_SUCCESS) {
            return;
        }

        wchar_t subName[256];
        DWORD idx = 0;
        while (true) {
            DWORD len = 256;
            if (RegEnumKeyExW(hHandlers, idx++, subName, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
                break;
            }
            QString keyName = QString::fromWCharArray(subName, static_cast<int>(len));
            QString fullItemPath = handlersKeyPath + "\\" + keyName;

            QString clsid = readRegString(hRoot, fullItemPath, nullptr, false).trimmed();
            if (clsid.isEmpty() && keyName.startsWith('{')) {
                clsid = keyName;
            }

            if (keyName.trimmed().compare("New", Qt::CaseInsensitive) == 0 &&
                clsid.compare("{D969A300-E7FF-11d0-A93B-00A0C90F2719}", Qt::CaseInsensitive) == 0) {
                continue;
            }

            QString title = friendlyNameForKnownClsid(clsid, keyName);
            bool blocked = isClsidBlocked(clsid);

            ScannedMenuEntry entry;
            entry.title = title;
            entry.rawTitle = keyName;
            entry.verbKeyName = keyName.trimmed();
            entry.clsid = clsid;
            entry.hiveName = hiveName;
            entry.regKeyPath = fullItemPath;
            entry.scopeLabel = scopeLabel;
            entry.category = MenuEntryCategory::CustomOrShell;
            entry.sortGroup = 2;
            entry.isHandler = true;
            entry.worksInModernMenu = false;
            entry.isClassicOnly = true;
            entry.isModernVisible = !blocked;
            entry.isClassicVisible = !blocked;
            entry.canToggle = !clsid.isEmpty();
            entry.canEdit = false;
            entry.canReorder = false;
            entry.canRenameKey = false;
            entry.canDeletePermanently = true;
            entry.appName = detectAppName(title, QString(), clsid, keyName);
            entry.menuLayerNote = "Классический COM-обработчик (shellex). Показывается в классическом меню / «Показать дополнительные параметры». Блокируется через Shell Extensions\\Blocked (порядок задаётся самой оболочкой Windows).";

            out.append(entry);
        }

        RegCloseKey(hHandlers);
    }

    QString resolveProgIdForExt(const QString& ext) {
        if (ext.isEmpty() || !ext.startsWith('.')) return QString();
        QString userChoiceKey = QString("Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\%1\\UserChoice").arg(ext);
        QString progId = readRegString(HKEY_CURRENT_USER, userChoiceKey, L"ProgId", false);
        if (!progId.isEmpty()) return progId;

        progId = readRegString(HKEY_CURRENT_USER, "Software\\Classes\\" + ext, nullptr, false);
        if (!progId.isEmpty()) return progId;

        return readRegString(HKEY_CLASSES_ROOT, ext, nullptr, false);
    }

    QString targetRegistryShellPath(ContextTarget target, const QString& extOrFile) {
        switch (target) {
        case ContextTarget::DesktopBackground:
            return "Software\\Classes\\DesktopBackground\\Shell";
        case ContextTarget::FolderBackground:
            return "Software\\Classes\\Directory\\Background\\shell";
        case ContextTarget::Folders:
            return "Software\\Classes\\Directory\\shell";
        case ContextTarget::AllFiles:
            return "Software\\Classes\\*\\shell";
        case ContextTarget::FileExtension: {
            QString ext = ContextMenuEditor::normalizeExt(extOrFile);
            if (ext.isEmpty()) ext = ".txt";
            return QString("Software\\Classes\\SystemFileAssociations\\%1\\shell").arg(ext);
        }
        }
        return "Software\\Classes\\*\\shell";
    }
}

QString ContextMenuEditor::resolveIndirectString(const QString& input) {
    QString trimmed = input.trimmed();
    if (trimmed.isEmpty()) return QString();
    if (!trimmed.startsWith('@') && !trimmed.startsWith("ms-resource:", Qt::CaseInsensitive)) {
        return trimmed;
    }

    std::wstring wSrc = trimmed.toStdWString();
    wchar_t outBuf[1024] = {};
    HRESULT hr = SHLoadIndirectString(wSrc.c_str(), outBuf, 1024, nullptr);
    if (SUCCEEDED(hr) && outBuf[0] != L'\0') {
        return QString::fromWCharArray(outBuf).trimmed();
    }
    return trimmed;
}

QString ContextMenuEditor::normalizeExt(const QString& extOrFilePath) {
    QString trimmed = extOrFilePath.trimmed();
    if (trimmed.isEmpty()) return QString();

    if (trimmed.contains('\\') || trimmed.contains('/')) {
        QFileInfo fi(trimmed);
        QString suf = fi.suffix().toLower();
        return suf.isEmpty() ? QString() : ("." + suf);
    }

    if (!trimmed.startsWith('.')) {
        trimmed.prepend('.');
    }
    return trimmed.toLower();
}

QString ContextMenuEditor::readDefaultAppForExt(const QString& extOrFile) {
    QString ext = normalizeExt(extOrFile);
    if (ext.isEmpty()) return QString();
    QString progId = resolveProgIdForExt(ext);
    if (progId.isEmpty()) return QString();

    QString friendly = readRegString(HKEY_CLASSES_ROOT, progId, L"FriendlyTypeName", false);
    if (!friendly.isEmpty()) return resolveMenuTitle(friendly, progId);

    QString defName = readRegString(HKEY_CLASSES_ROOT, progId, nullptr, false);
    if (!defName.isEmpty() && !defName.startsWith('{')) return resolveMenuTitle(defName, progId);

    QString cmd = readRegString(HKEY_CLASSES_ROOT, progId + "\\shell\\open\\command", nullptr);
    return detectAppName(progId, cmd, QString(), progId);
}

QString ContextMenuEditor::targetDisplayName(ContextTarget target, const QString& extOrFile) {
    switch (target) {
    case ContextTarget::DesktopBackground: return "Рабочий стол (фон)";
    case ContextTarget::FolderBackground:  return "Фон внутри папки";
    case ContextTarget::Folders:           return "Папка (Directory)";
    case ContextTarget::AllFiles:          return "Все файлы (*)";
    case ContextTarget::FileExtension: {
        QString trimmed = extOrFile.trimmed();
        if (trimmed.contains('\\') || trimmed.contains('/')) {
            QFileInfo fi(trimmed);
            QString ext = normalizeExt(trimmed);
            return ext.isEmpty() ? fi.fileName() : QString("%1 (%2)").arg(fi.fileName(), ext);
        }
        QString ext = normalizeExt(trimmed);
        return ext.isEmpty() ? "Формат файла" : QString("Формат %1").arg(ext);
    }
    }
    return "Контекст";
}

QVector<ScannedMenuEntry> ContextMenuEditor::scanEntriesForTarget(ContextTarget target,
                                                                  const QString& extOrFile,
                                                                  MenuViewLayer layer) {
    QVector<ScannedMenuEntry> entries;

    appendBuiltinWin11Items(target, layer, entries);
    appendModernPackagedExtensions(target, entries);

    if (target == ContextTarget::DesktopBackground) {
        scanShellBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\DesktopBackground\\Shell", "Рабочий стол", entries);
        scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\DesktopBackground\\Shell", "Рабочий стол", entries);
        scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\DesktopBackground\\shellex\\ContextMenuHandlers", "Обработчик стола", entries);
        scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\DesktopBackground\\shellex\\ContextMenuHandlers", "Обработчик стола", entries);
        scanShellBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\Directory\\Background\\shell", "Фон / Стол", entries);
        scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\Directory\\Background\\shell", "Фон / Стол", entries);
        scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\Directory\\Background\\shellex\\ContextMenuHandlers", "Обработчик фона", entries);
        scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\Directory\\Background\\shellex\\ContextMenuHandlers", "Обработчик фона", entries);
    } else if (target == ContextTarget::FolderBackground) {
        scanShellBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\Directory\\Background\\shell", "Фон папки", entries);
        scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\Directory\\Background\\shell", "Фон папки", entries);
        scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\Directory\\Background\\shellex\\ContextMenuHandlers", "Обработчик фона", entries);
        scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\Directory\\Background\\shellex\\ContextMenuHandlers", "Обработчик фона", entries);
    } else if (target == ContextTarget::Folders) {
        // Windows объединяет Directory, Folder и AllFilesystemObjects для всех папок!
        scanShellBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\Directory\\shell", "Папки (Directory)", entries);
        scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\Directory\\shell", "Папки (Directory)", entries);
        scanShellBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\Folder\\shell", "Папки (Folder)", entries);
        scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\Folder\\shell", "Папки (Folder)", entries);
        scanShellBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\AllFilesystemObjects\\shell", "Файлы и папки", entries);
        scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\AllFilesystemObjects\\shell", "Файлы и папки", entries);
        scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\Directory\\shellex\\ContextMenuHandlers", "Обработчик папок", entries);
        scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\Directory\\shellex\\ContextMenuHandlers", "Обработчик папок", entries);
        scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\Folder\\shellex\\ContextMenuHandlers", "Обработчик Folder", entries);
        scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\Folder\\shellex\\ContextMenuHandlers", "Обработчик Folder", entries);
        scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\AllFilesystemObjects\\shellex\\ContextMenuHandlers", "Обработчик ФС", entries);
        scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\AllFilesystemObjects\\shellex\\ContextMenuHandlers", "Обработчик ФС", entries);
    } else if (target == ContextTarget::FileExtension) {
        QString ext = normalizeExt(extOrFile);
        if (!ext.isEmpty()) {
            QString sfaPath = QString("Software\\Classes\\SystemFileAssociations\\%1").arg(ext);
            scanShellBranch(HKEY_CURRENT_USER, "HKCU", sfaPath + "\\shell", "Формат " + ext, entries);
            scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", sfaPath + "\\shell", "Формат " + ext, entries);
            scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", sfaPath + "\\shellex\\ContextMenuHandlers", "Обработчик " + ext, entries);
            scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", sfaPath + "\\shellex\\ContextMenuHandlers", "Обработчик " + ext, entries);

            QString progId = resolveProgIdForExt(ext);
            if (!progId.isEmpty()) {
                QString progPath = "Software\\Classes\\" + progId;
                scanShellBranch(HKEY_CURRENT_USER, "HKCU", progPath + "\\shell", "Тип " + progId, entries);
                scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", progPath + "\\shell", "Тип " + progId, entries);
                scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", progPath + "\\shellex\\ContextMenuHandlers", "Обработчик " + progId, entries);
                scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", progPath + "\\shellex\\ContextMenuHandlers", "Обработчик " + progId, entries);
            }
        }
        scanShellBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\*\\shell", "Все файлы", entries);
        scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\*\\shell", "Все файлы", entries);
        scanShellBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\AllFilesystemObjects\\shell", "Файлы и папки", entries);
        scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\AllFilesystemObjects\\shell", "Файлы и папки", entries);
        scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\*\\shellex\\ContextMenuHandlers", "Все файлы", entries);
        scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\*\\shellex\\ContextMenuHandlers", "Все файлы", entries);
        scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\AllFilesystemObjects\\shellex\\ContextMenuHandlers", "Обработчик ФС", entries);
        scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\AllFilesystemObjects\\shellex\\ContextMenuHandlers", "Обработчик ФС", entries);
    } else {
        scanShellBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\*\\shell", "Все файлы", entries);
        scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\*\\shell", "Все файлы", entries);
        scanShellBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\AllFilesystemObjects\\shell", "Файлы и папки", entries);
        scanShellBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\AllFilesystemObjects\\shell", "Файлы и папки", entries);
        scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\*\\shellex\\ContextMenuHandlers", "Все файлы", entries);
        scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\*\\shellex\\ContextMenuHandlers", "Все файлы", entries);
        scanHandlersBranch(HKEY_CURRENT_USER, "HKCU", "Software\\Classes\\AllFilesystemObjects\\shellex\\ContextMenuHandlers", "Обработчик ФС", entries);
        scanHandlersBranch(HKEY_LOCAL_MACHINE, "HKLM", "Software\\Classes\\AllFilesystemObjects\\shellex\\ContextMenuHandlers", "Обработчик ФС", entries);
    }

    // Фильтруем строго по выбранному слою меню!
    if (layer == MenuViewLayer::ModernWin11) {
        QVector<ScannedMenuEntry> filtered;
        filtered.reserve(entries.size());
        for (const auto& e : entries) {
            if (e.worksInModernMenu) filtered.append(e);
        }
        entries = std::move(filtered);
    } else if (layer == MenuViewLayer::ClassicFull) {
        // В классическом меню (без Shift) не показываются скрытые velocity-флагом пункты
        QVector<ScannedMenuEntry> filtered;
        filtered.reserve(entries.size());
        for (const auto& e : entries) {
            if (e.isHiddenByVelocity) continue;
            if (e.category == MenuEntryCategory::ModernPackage) continue; // PackagedCom IExplorerCommand живут в Modern Win 11
            filtered.append(e);
        }
        entries = std::move(filtered);
    }

    // Реальная сортировка Проводника Windows:
    // Group 0 (Top): по алфавиту verbKeyName
    // Group 1 (Primary SYS): фиксированный системный порядок
    // Group 2 (Extensions / Shell / Shellex): Modern -> Shell (алфавит verbKeyName!) -> Shellex (алфавит)
    // Group 3 (Bottom): по алфавиту verbKeyName
    std::stable_sort(entries.begin(), entries.end(), [](const ScannedMenuEntry& a, const ScannedMenuEntry& b) {
        if (a.sortGroup != b.sortGroup) return a.sortGroup < b.sortGroup;
        if (a.sortGroup == 1) return false; // сохраняем реальный порядок системных пунктов

        if (a.isHiddenByVelocity != b.isHiddenByVelocity) return !a.isHiddenByVelocity;
        if (a.isExtended != b.isExtended) return !a.isExtended;
        if (a.category != b.category) return static_cast<int>(a.category) < static_cast<int>(b.category);
        if (a.isHandler != b.isHandler) return !a.isHandler;
        return QString::compare(a.verbKeyName, b.verbKeyName, Qt::CaseInsensitive) < 0;
    });

    if (layer == MenuViewLayer::ModernWin11) {
        ScannedMenuEntry more;
        more.title = "Показать дополнительные параметры";
        more.verbKeyName = "zz_show_more";
        more.shortcutHint = "Shift+F10";
        more.appName = "Windows 11";
        more.hiveName = "SYS";
        more.regKeyPath = "SYS::show_more";
        more.scopeLabel = "Переход к классике";
        more.category = MenuEntryCategory::SystemBuiltin;
        more.sortGroup = 4;
        more.separatorBefore = true;
        more.isShowMoreOptions = true;
        more.worksInModernMenu = true;
        more.isModernVisible = true;
        more.isClassicVisible = false;
        more.canToggle = false;
        more.canEdit = false;
        more.canReorder = false;
        more.canRenameKey = false;
        more.canDeletePermanently = false;
        more.menuLayerNote = "Нажмите, чтобы перейти к классическому меню (где отображаются все shell/shellex-пункты).";
        entries.append(more);
    }

    // Применяем сохранённые пользовательские названия и разделители для ВСЕХ потребителей (список + песочница)
    // Порядок пунктов остаётся строго реальным порядком Windows Explorer (Position + алфавит ключей 01_, 02_...),
    // чтобы список, песочница и реальное меню Windows совпадали 1-в-1!
    auto entryStableKey = [](const ScannedMenuEntry& e) -> QString {
        return e.hiveName + "|" + (e.regKeyPath.isEmpty() ? e.title : e.regKeyPath);
    };
    QSettings st("StereoTipLab", "StereoTweaker");
    for (auto& e : entries) {
        const QString k = entryStableKey(e);
        const QString customTitle = st.value("ContextCustomTitles/" + k).toString().trimmed();
        if (!customTitle.isEmpty()) e.title = customTitle;
        if (st.contains("ContextCustomSepBefore/" + k)) e.separatorBefore = st.value("ContextCustomSepBefore/" + k).toBool();
        if (st.contains("ContextCustomSepAfter/" + k)) e.separatorAfter = st.value("ContextCustomSepAfter/" + k).toBool();
    }

    return entries;
}

QVector<InstalledAppCandidate> ContextMenuEditor::scanInstalledCandidates() {
    QVector<InstalledAppCandidate> list;

    auto findExe = [](const QStringList& paths, const QString& exeName) -> QString {
        for (const QString& p : paths) {
            if (QFileInfo::exists(p)) return QDir::toNativeSeparators(p);
        }
        return QStandardPaths::findExecutable(exeName);
    };

    {
        InstalledAppCandidate c;
        c.id = "notepad";
        c.displayTitle = "Открыть в Блокноте";
        c.appName = "Блокнот";
        c.executablePath = "notepad.exe";
        c.fileCommand = "notepad.exe \"%1\"";
        c.folderCommand = "notepad.exe";
        c.backgroundCommand = "notepad.exe";
        c.iconPath = "notepad.exe,0";
        c.isInstalled = true;
        list.append(c);
    }

    {
        QString wt = findExe({}, "wt.exe");
        if (!wt.isEmpty()) {
            InstalledAppCandidate c;
            c.id = "wt";
            c.displayTitle = "Открыть в Терминале";
            c.appName = "Windows Terminal";
            c.executablePath = wt;
            c.fileCommand = QString("\"%1\" -d \"%V\"").arg(wt);
            c.folderCommand = QString("\"%1\" -d \"%2\"").arg(wt, "%1");
            c.backgroundCommand = QString("\"%1\" -d \"%V\"").arg(wt);
            c.iconPath = "imageres.dll,263";
            c.defaultSubItems = {
                QString("Терминал здесь|\"%1\" -d \"%V\"").arg(wt),
                QString("PowerShell|powershell.exe -NoExit -Command \"Set-Location '%V'\"")
            };
            c.isInstalled = true;
            list.append(c);
        }
    }

    {
        QString localApp = qEnvironmentVariable("LOCALAPPDATA");
        QString progFiles = qEnvironmentVariable("ProgramFiles");
        QString code = findExe({
            localApp + "\\Programs\\Microsoft VS Code\\Code.exe",
            progFiles + "\\Microsoft VS Code\\Code.exe"
        }, "code.exe");
        if (!code.isEmpty()) {
            InstalledAppCandidate c;
            c.id = "vscode";
            c.displayTitle = "Открыть в VS Code";
            c.appName = "VS Code";
            c.executablePath = code;
            c.fileCommand = QString("\"%1\" \"%2\"").arg(code, "%1");
            c.folderCommand = QString("\"%1\" \"%2\"").arg(code, "%1");
            c.backgroundCommand = QString("\"%1\" \"%V\"").arg(code);
            c.iconPath = QString("\"%1\",0").arg(code);
            c.isInstalled = true;
            list.append(c);
        }
    }

    {
        QString progFiles = qEnvironmentVariable("ProgramFiles");
        QString winrar = findExe({
            progFiles + "\\WinRAR\\WinRAR.exe",
            "C:\\Program Files (x86)\\WinRAR\\WinRAR.exe"
        }, "WinRAR.exe");
        if (!winrar.isEmpty()) {
            InstalledAppCandidate c;
            c.id = "winrar";
            c.displayTitle = "WinRAR";
            c.appName = "WinRAR";
            c.executablePath = winrar;
            c.fileCommand = QString("\"%1\" \"%2\"").arg(winrar, "%1");
            c.folderCommand = QString("\"%1\" \"%2\"").arg(winrar, "%1");
            c.backgroundCommand = QString("\"%1\" \"%V\"").arg(winrar);
            c.iconPath = QString("\"%1\",0").arg(winrar);
            c.defaultSubItems = {
                QString("Извлечь файлы...|\"%1\" x \"%2\"").arg(winrar, "%1"),
                QString("Добавить в архив...|\"%1\" a \"%2.rar\" \"%2\"").arg(winrar, "%1")
            };
            c.isInstalled = true;
            list.append(c);
        }
    }

    {
        InstalledAppCandidate c;
        c.id = "cmd";
        c.displayTitle = "Командная строка";
        c.appName = "CMD";
        c.executablePath = "cmd.exe";
        c.fileCommand = "cmd.exe /k";
        c.folderCommand = "cmd.exe /k cd /d \"%1\"";
        c.backgroundCommand = "cmd.exe /k cd /d \"%V\"";
        c.iconPath = "cmd.exe,0";
        c.isInstalled = true;
        list.append(c);
    }

    return list;
}

bool ContextMenuEditor::setEntryModernVisible(const ScannedMenuEntry& entry, bool visible, QString* errorOut) {
    if (entry.isShowMoreOptions) {
        if (errorOut) *errorOut = "Пункт «Показать дополнительные параметры» отключается переключением на «Классическое меню» глобально.";
        return false;
    }

    if (entry.isHandler && !entry.clsid.isEmpty()) {
        QStringList clsids = splitClsids(entry.clsid);
        if (clsids.isEmpty()) {
            if (errorOut) *errorOut = "У этого расширения не найден CLSID для блокировки.";
            return false;
        }

        HKEY hBlocked = nullptr;
        DWORD disp = 0;
        LONG res = RegCreateKeyExW(HKEY_CURRENT_USER, kBlockedShellExtPath, 0, nullptr,
                                   REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hBlocked, &disp);
        if (res != ERROR_SUCCESS) {
            if (errorOut) *errorOut = QString("Ошибка доступа к Shell Extensions\\Blocked (код %1)").arg(res);
            return false;
        }

        bool allOk = true;
        LONG lastErr = ERROR_SUCCESS;
        for (const QString& clsid : clsids) {
            std::wstring wClsid = clsid.toStdWString();
            LONG r = ERROR_SUCCESS;
            if (!visible) {
                wchar_t emptyVal[] = L"";
                r = RegSetValueExW(hBlocked, wClsid.c_str(), 0, REG_SZ,
                                   reinterpret_cast<const BYTE*>(emptyVal), sizeof(emptyVal));
            } else {
                r = RegDeleteValueW(hBlocked, wClsid.c_str());
                if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
            }
            if (r != ERROR_SUCCESS) {
                allOk = false;
                lastErr = r;
            }
        }
        RegCloseKey(hBlocked);

        if (!allOk) {
            if (errorOut) *errorOut = QString("Ошибка записи в Blocked (код %1)").arg(lastErr);
            return false;
        }

        notifyShellChanged();
        return true;
    }

    if (entry.hiveName == "SYS") {
        if (errorOut) *errorOut = "Этот системный пункт фиксирован оболочкой Проводника Windows 11.";
        return false;
    }

    if (entry.verbKeyName.compare("runas", Qt::CaseInsensitive) == 0) {
        if (errorOut) *errorOut = "Защита: пункт «Запуск от имени администратора» (runas) нельзя скрыть.";
        return false;
    }

    HKEY root = (entry.hiveName == "HKLM") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    HKEY hKey = nullptr;
    LONG openRes = RegOpenKeyExW(root, entry.regKeyPath.toStdWString().c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hKey);
    if (openRes != ERROR_SUCCESS) {
        if (errorOut) {
            *errorOut = QString("Нет прав на изменение ключа %1 (код %2). Запустите программу от имени администратора.").arg(entry.hiveName).arg(openRes);
        }
        return false;
    }

    LONG res = ERROR_SUCCESS;
    if (!visible) {
        wchar_t emptyVal[] = L"";
        res = RegSetValueExW(hKey, L"LegacyDisable", 0, REG_SZ,
                             reinterpret_cast<const BYTE*>(emptyVal), sizeof(emptyVal));
        RegSetValueExW(hKey, L"ProgrammaticAccessOnly", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(emptyVal), sizeof(emptyVal));
    } else {
        res = RegDeleteValueW(hKey, L"ProgrammaticAccessOnly");
        if (res == ERROR_FILE_NOT_FOUND) res = ERROR_SUCCESS;
        LONG r2 = RegDeleteValueW(hKey, L"LegacyDisable");
        if (r2 != ERROR_SUCCESS && r2 != ERROR_FILE_NOT_FOUND) res = r2;
    }
    RegCloseKey(hKey);

    if (res != ERROR_SUCCESS) {
        if (errorOut) *errorOut = QString("Ошибка изменения видимости (код %1)").arg(res);
        return false;
    }

    notifyShellChanged();
    return true;
}

bool ContextMenuEditor::setEntryClassicVisible(const ScannedMenuEntry& entry, bool visible, QString* errorOut) {
    if (entry.isHandler && !entry.clsid.isEmpty()) {
        return setEntryModernVisible(entry, visible, errorOut);
    }
    if (entry.hiveName == "SYS") {
        if (errorOut) *errorOut = "Этот системный пункт фиксирован оболочкой Проводника.";
        return false;
    }
    if (entry.verbKeyName.compare("runas", Qt::CaseInsensitive) == 0) {
        if (errorOut) *errorOut = "Защита: пункт «Запуск от имени администратора» (runas) нельзя скрыть.";
        return false;
    }

    HKEY root = (entry.hiveName == "HKLM") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    HKEY hKey = nullptr;
    LONG openRes = RegOpenKeyExW(root, entry.regKeyPath.toStdWString().c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hKey);
    if (openRes != ERROR_SUCCESS) {
        if (errorOut) {
            *errorOut = QString("Нет прав на изменение ключа %1 (код %2). Запустите программу от имени администратора.").arg(entry.hiveName).arg(openRes);
        }
        return false;
    }

    LONG res = ERROR_SUCCESS;
    if (!visible) {
        wchar_t emptyVal[] = L"";
        res = RegSetValueExW(hKey, L"LegacyDisable", 0, REG_SZ,
                             reinterpret_cast<const BYTE*>(emptyVal), sizeof(emptyVal));
    } else {
        res = RegDeleteValueW(hKey, L"LegacyDisable");
        if (res == ERROR_FILE_NOT_FOUND) res = ERROR_SUCCESS;
    }
    RegCloseKey(hKey);

    if (res != ERROR_SUCCESS) {
        if (errorOut) *errorOut = QString("Ошибка изменения LegacyDisable (код %1)").arg(res);
        return false;
    }

    notifyShellChanged();
    return true;
}

bool ContextMenuEditor::setSubItemChecked(ScannedMenuEntry& entry, int subIndex, bool checked, QString* errorOut) {
    if (subIndex < 0 || subIndex >= entry.subItems.size()) return false;
    if (entry.subItems[subIndex].readOnly) {
        if (errorOut) *errorOut = "Этот подпункт встроен в Windows и отображается только для справки.";
        return false;
    }
    entry.subItems[subIndex].checked = checked;

    if (entry.hiveName == "SYS" || entry.category == MenuEntryCategory::ModernPackage || entry.regKeyPath.isEmpty()) {
        return true;
    }

    HKEY root = (entry.hiveName == "HKLM") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, entry.regKeyPath.toStdWString().c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
        if (errorOut) *errorOut = "Не удалось обновить состояние подпункта в реестре (нужны права администратора для HKLM).";
        return false;
    }

    QStringList disabledList;
    for (const auto& s : entry.subItems) {
        if (!s.checked && !s.regValueOrKey.isEmpty()) {
            disabledList.append(s.regValueOrKey);
        }
    }

    LONG res = ERROR_SUCCESS;
    if (disabledList.isEmpty()) {
        res = RegDeleteValueW(hKey, L"StereoDisabledSubs");
        if (res == ERROR_FILE_NOT_FOUND) res = ERROR_SUCCESS;
    } else {
        res = writeRegStr(hKey, L"StereoDisabledSubs", disabledList.join(";;")) ? ERROR_SUCCESS : ERROR_ACCESS_DENIED;
    }
    RegCloseKey(hKey);
    if (res != ERROR_SUCCESS) {
        if (errorOut) *errorOut = QString("Ошибка записи StereoDisabledSubs (код %1).").arg(res);
        return false;
    }
    notifyShellChanged();
    return true;
}

bool ContextMenuEditor::updateEntry(const ScannedMenuEntry& entry, const MenuEntryEditData& data, QString* errorOut) {
    if (!entry.canEdit || entry.isHandler || entry.hiveName == "SYS" || entry.regKeyPath.isEmpty()) {
        if (errorOut) *errorOut = "Редактировать можно только обычные shell-пункты меню (не системные и не COM-расширения).";
        return false;
    }

    QString cleanTitle = data.title.trimmed();
    if (cleanTitle.isEmpty()) {
        if (errorOut) *errorOut = "Название пункта не может быть пустым.";
        return false;
    }

    HKEY root = (entry.hiveName == "HKLM") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    HKEY hKey = nullptr;
    LONG openRes = RegOpenKeyExW(root, entry.regKeyPath.toStdWString().c_str(),
                                 0, KEY_READ | KEY_SET_VALUE | KEY_CREATE_SUB_KEY | KEY_WOW64_64KEY, &hKey);
    if (openRes != ERROR_SUCCESS && root == HKEY_LOCAL_MACHINE) {
        // Автоматически создаём редактируемое перекрытие в HKCU (Windows объединяет HKCU поверх HKLM)
        LONG cpErr = 0;
        if (copyRegTree(HKEY_LOCAL_MACHINE, entry.regKeyPath, HKEY_CURRENT_USER, entry.regKeyPath, &cpErr)) {
            root = HKEY_CURRENT_USER;
            openRes = RegOpenKeyExW(root, entry.regKeyPath.toStdWString().c_str(),
                                    0, KEY_READ | KEY_SET_VALUE | KEY_CREATE_SUB_KEY | KEY_WOW64_64KEY, &hKey);
        }
    }
    if (openRes != ERROR_SUCCESS) {
        if (errorOut) {
            *errorOut = QString("Нет прав на изменение ключа %1 (код %2). Перезапустите программу от имени администратора.")
                            .arg(entry.hiveName).arg(openRes);
        }
        return false;
    }

    bool ok = writeRegStr(hKey, L"MUIVerb", cleanTitle);
    writeRegStr(hKey, nullptr, cleanTitle);

    auto setOrDeleteStr = [&](const wchar_t* name, const QString& val) {
        if (val.isEmpty()) {
            LONG r = RegDeleteValueW(hKey, name);
            if (r != ERROR_SUCCESS && r != ERROR_FILE_NOT_FOUND) ok = false;
        } else {
            ok = writeRegStr(hKey, name, val) && ok;
        }
    };

    setOrDeleteStr(L"Icon", data.iconPath.trimmed());
    setOrDeleteStr(L"AppliesTo", data.appliesTo.trimmed());

    QString cleanPos = data.position.trimmed();
    if (cleanPos.isEmpty() || cleanPos.compare("Default", Qt::CaseInsensitive) == 0) {
        LONG r = RegDeleteValueW(hKey, L"Position");
        if (r != ERROR_SUCCESS && r != ERROR_FILE_NOT_FOUND) ok = false;
    } else {
        ok = writeRegStr(hKey, L"Position", cleanPos) && ok;
    }

    DWORD flags = 0;
    DWORD type = 0, sz = sizeof(DWORD);
    if (RegQueryValueExW(hKey, L"CommandFlags", nullptr, &type, reinterpret_cast<LPBYTE>(&flags), &sz) != ERROR_SUCCESS || type != REG_DWORD) {
        flags = 0;
    }
    flags &= ~(kCmdFlagSepBefore | kCmdFlagSepAfter);
    if (data.separatorBefore) flags |= kCmdFlagSepBefore;
    if (data.separatorAfter)  flags |= kCmdFlagSepAfter;
    if (flags == 0) {
        LONG r = RegDeleteValueW(hKey, L"CommandFlags");
        if (r != ERROR_SUCCESS && r != ERROR_FILE_NOT_FOUND) ok = false;
    } else {
        ok = writeRegDword(hKey, L"CommandFlags", flags) && ok;
    }

    // Дополнительно пишем/удаляем строковые SeparatorBefore / SeparatorAfter для классического меню Explorer
    if (data.separatorBefore) writeRegStr(hKey, L"SeparatorBefore", "");
    else RegDeleteValueW(hKey, L"SeparatorBefore");
    if (data.separatorAfter) writeRegStr(hKey, L"SeparatorAfter", "");
    else RegDeleteValueW(hKey, L"SeparatorAfter");

    auto setOrDeleteFlag = [&](const wchar_t* name, bool enabled) {
        if (enabled) ok = writeRegStr(hKey, name, "") && ok;
        else {
            LONG r = RegDeleteValueW(hKey, name);
            if (r != ERROR_SUCCESS && r != ERROR_FILE_NOT_FOUND) ok = false;
        }
    };
    setOrDeleteFlag(L"Extended", data.isExtended);
    setOrDeleteFlag(L"HasLUAShield", data.hasUacShield);
    setOrDeleteFlag(L"NoWorkingDirectory", data.noWorkingDirectory);

    RegCloseKey(hKey);

    QString cleanCmd = data.command.trimmed();
    if (!cleanCmd.isEmpty()) {
        HKEY hCmd = nullptr;
        QString cmdPath = entry.regKeyPath + "\\command";
        LONG cr = RegCreateKeyExW(root, cmdPath.toStdWString().c_str(), 0, nullptr,
                                  REG_OPTION_NON_VOLATILE, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &hCmd, nullptr);
        if (cr == ERROR_SUCCESS) {
            ok = writeRegStr(hCmd, nullptr, cleanCmd) && ok;
            RegCloseKey(hCmd);
        } else {
            ok = false;
            if (errorOut) *errorOut = QString("Не удалось обновить команду запуска (код %1).").arg(cr);
        }
    }

    if (!ok && errorOut && errorOut->isEmpty()) {
        *errorOut = "Часть параметров не удалось сохранить в реестр.";
    }
    notifyShellChanged();
    return ok;
}

bool ContextMenuEditor::moveEntryRelative(const QVector<ScannedMenuEntry>& currentList,
                                          int index,
                                          int delta,
                                          QString* messageOut,
                                          QString* errorOut) {
    if (index < 0 || index >= currentList.size() || delta == 0) return false;
    const ScannedMenuEntry& cur = currentList[index];
    if (!cur.canReorder || cur.isHandler || cur.hiveName == "SYS") {
        if (errorOut) *errorOut = "Порядок встроенных системных пунктов и COM-расширений задаётся самой Windows и не меняется через реестр.";
        return false;
    }

    int targetIdx = index + (delta < 0 ? -1 : 1);

    // 1. Перестановка среди всех HKCU-пунктов той же ветки и группы (через префиксы 01_, 02_, 03_...)
    if (cur.canRenameKey && cur.hiveName == "HKCU") {
        QString curParent = parentRegPath(cur.regKeyPath);
        QVector<int> groupIndices;
        for (int i = 0; i < currentList.size(); ++i) {
            const auto& e = currentList[i];
            if (e.canRenameKey && e.hiveName == "HKCU" &&
                e.sortGroup == cur.sortGroup && e.isExtended == cur.isExtended &&
                parentRegPath(e.regKeyPath).compare(curParent, Qt::CaseInsensitive) == 0) {
                groupIndices.append(i);
            }
        }
        int posInGroup = groupIndices.indexOf(index);
        int swapPos = posInGroup + (delta < 0 ? -1 : 1);
        if (posInGroup >= 0 && swapPos >= 0 && swapPos < groupIndices.size()) {
            std::swap(groupIndices[posInGroup], groupIndices[swapPos]);

            struct RenameOp { QString oldPath; QString tmpPath; QString newPath; QString newName; };
            QVector<RenameOp> ops;
            const qint64 stamp = QDateTime::currentMSecsSinceEpoch();
            for (int k = 0; k < groupIndices.size(); ++k) {
                const auto& e = currentList[groupIndices[k]];
                QString newName = QString("%1_%2").arg(k + 1, 2, 10, QChar('0')).arg(stripOrderPrefix(e.verbKeyName));
                QString newPath = curParent + "\\" + newName;
                if (e.regKeyPath.compare(newPath, Qt::CaseInsensitive) != 0) {
                    QString tmpPath = QString("%1\\StereoTmp_%2_%3").arg(curParent).arg(stamp).arg(k);
                    ops.append({e.regKeyPath, tmpPath, newPath, newName});
                }
            }

            for (const auto& op : ops) {
                LONG err = 0;
                if (!copyRegTree(HKEY_CURRENT_USER, op.oldPath, HKEY_CURRENT_USER, op.tmpPath, &err)) {
                    for (const auto& cleanup : ops) RegDeleteTreeW(HKEY_CURRENT_USER, cleanup.tmpPath.toStdWString().c_str());
                    if (errorOut) *errorOut = QString("Не удалось изменить порядок ключа HKCU (код %1).").arg(err);
                    return false;
                }
            }
            for (const auto& op : ops) {
                RegDeleteTreeW(HKEY_CURRENT_USER, op.oldPath.toStdWString().c_str());
                copyRegTree(HKEY_CURRENT_USER, op.tmpPath, HKEY_CURRENT_USER, op.newPath);
                RegDeleteTreeW(HKEY_CURRENT_USER, op.tmpPath.toStdWString().c_str());
            }

            notifyShellChanged();
            if (messageOut) {
                *messageOut = QString("✓ Порядок «%1» обновлён в Windows (префиксы 01_, 02_...).").arg(cur.title);
            }
            return true;
        }
    }

    // 2. Перемещение между группами Windows: Bottom <-> Default <-> Top (через Position)
    QString curPos = cur.position.trimmed();
    QString newPos;
    if (delta < 0) {
        if (curPos.compare("Bottom", Qt::CaseInsensitive) == 0) newPos = "";
        else if (curPos.isEmpty() || curPos.compare("Default", Qt::CaseInsensitive) == 0) newPos = "Top";
        else {
            if (messageOut) *messageOut = QString("«%1» уже в верхней группе (Position=Top).").arg(cur.title);
            return true;
        }
    } else {
        if (curPos.compare("Top", Qt::CaseInsensitive) == 0) newPos = "";
        else if (curPos.isEmpty() || curPos.compare("Default", Qt::CaseInsensitive) == 0) newPos = "Bottom";
        else {
            if (messageOut) *messageOut = QString("«%1» уже в нижней группе (Position=Bottom).").arg(cur.title);
            return true;
        }
    }

    MenuEntryEditData d;
    d.title = cur.title;
    d.command = cur.command;
    d.iconPath = cur.iconPath;
    d.position = newPos;
    d.appliesTo = cur.appliesTo;
    d.separatorBefore = cur.separatorBefore;
    d.separatorAfter = cur.separatorAfter;
    d.isExtended = cur.isExtended;
    d.hasUacShield = cur.hasUacShield;
    d.noWorkingDirectory = cur.noWorkingDirectory;

    if (!updateEntry(cur, d, errorOut)) return false;

    if (messageOut) {
        QString label = newPos.isEmpty() ? "По умолчанию" : (newPos == "Top" ? "Сверху (Top)" : "Снизу (Bottom)");
        *messageOut = QString("Позиция «%1» изменена → %2.").arg(cur.title, label);
        if (cur.hiveName == "HKLM") {
            *messageOut += " (Для точного порядка внутри группы HKLM нажмите «Дублировать в HKCU».)";
        }
    }
    return true;
}

bool ContextMenuEditor::duplicateEntryToHkcu(const ScannedMenuEntry& entry, QString* newTitleOut, QString* errorOut) {
    if (entry.isHandler || entry.hiveName == "SYS" || entry.regKeyPath.isEmpty()) {
        if (errorOut) *errorOut = "Дублировать в HKCU можно только обычные shell-пункты меню.";
        return false;
    }

    QString parent = parentRegPath(entry.regKeyPath);
    // Приводим HKLM-путь к нижнему регистру Software\Classes\...
    if (parent.startsWith("SOFTWARE\\", Qt::CaseInsensitive)) {
        parent = "Software\\" + parent.mid(9);
    }

    QString baseName = stripOrderPrefix(entry.verbKeyName);
    QString newKey = QString("01_%1_Copy_%2").arg(baseName).arg(QDateTime::currentSecsSinceEpoch() % 10000);
    QString dstPath = parent + "\\" + newKey;

    HKEY srcRoot = (entry.hiveName == "HKLM") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    LONG err = 0;
    if (!copyRegTree(srcRoot, entry.regKeyPath, HKEY_CURRENT_USER, dstPath, &err)) {
        if (errorOut) *errorOut = QString("Не удалось скопировать пункт в HKCU (код %1).").arg(err);
        return false;
    }

    HKEY hDst = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, dstPath.toStdWString().c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hDst) == ERROR_SUCCESS) {
        QString copyTitle = entry.title + " (копия)";
        writeRegStr(hDst, L"MUIVerb", copyTitle);
        writeRegStr(hDst, nullptr, copyTitle);
        RegCloseKey(hDst);
        if (newTitleOut) *newTitleOut = copyTitle;
    }

    notifyShellChanged();
    return true;
}

bool ContextMenuEditor::openEntryInRegedit(const ScannedMenuEntry& entry, QString* errorOut) {
    if (entry.regKeyPath.isEmpty() || entry.hiveName == "SYS") {
        if (errorOut) *errorOut = "У этого системного пункта нет отдельного ключа реестра.";
        return false;
    }

    QString rootStr = (entry.hiveName == "HKLM") ? "HKEY_LOCAL_MACHINE\\" : "HKEY_CURRENT_USER\\";
    QString fullKey = rootStr + entry.regKeyPath;

    HKEY hLast = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Applets\\Regedit",
                        0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &hLast, nullptr) == ERROR_SUCCESS) {
        writeRegStr(hLast, L"LastKey", fullKey);
        RegCloseKey(hLast);
    }

    if (!QProcess::startDetached("regedit.exe", {})) {
        if (errorOut) *errorOut = "Не удалось запустить regedit.exe (могут потребоваться права администратора).";
        return false;
    }
    return true;
}

bool ContextMenuEditor::deleteEntryPermanently(const ScannedMenuEntry& entry, QString* errorOut) {
    if (!entry.canDeletePermanently || entry.regKeyPath.isEmpty() || entry.hiveName == "SYS") {
        if (errorOut) *errorOut = "Системные пункты, runas и пакеты Windows 11 нельзя удалить навсегда — снимите галочку, чтобы скрыть их.";
        return false;
    }

    HKEY root = (entry.hiveName == "HKLM") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    LONG res = RegDeleteTreeW(root, entry.regKeyPath.toStdWString().c_str());
    if (res != ERROR_SUCCESS && res != ERROR_FILE_NOT_FOUND) {
        if (errorOut) {
            *errorOut = QString("Не удалось удалить ключ из %1 (код %2). Запустите программу от имени администратора.").arg(entry.hiveName).arg(res);
        }
        return false;
    }

    notifyShellChanged();
    return true;
}

bool ContextMenuEditor::addCustomEntry(ContextTarget target, const QString& extOrFile,
                                       const QString& title, const QString& command,
                                       const QString& iconPath, bool addSeparator,
                                       const QStringList& subItemsRaw,
                                       QString* errorOut) {
    QString cleanTitle = title.trimmed();
    QString cleanCmd = command.trimmed();
    if (cleanTitle.isEmpty()) {
        if (errorOut) *errorOut = "Укажите название пункта.";
        return false;
    }
    if (cleanCmd.isEmpty() && subItemsRaw.isEmpty()) {
        if (errorOut) *errorOut = "Укажите команду запуска или добавьте подпункты.";
        return false;
    }

    QString baseShell = targetRegistryShellPath(target, extOrFile);
    QString keyName = QString("01_Stereo_%1").arg(QDateTime::currentMSecsSinceEpoch());
    QString itemPath = baseShell + "\\" + keyName;

    HKEY hItem = nullptr;
    DWORD disp = 0;
    LONG res = RegCreateKeyExW(HKEY_CURRENT_USER, itemPath.toStdWString().c_str(),
                               0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hItem, &disp);
    if (res != ERROR_SUCCESS) {
        if (errorOut) *errorOut = QString("Ошибка создания ключа в HKCU (код %1)").arg(res);
        return false;
    }

    writeRegStr(hItem, nullptr, cleanTitle);
    writeRegStr(hItem, L"MUIVerb", cleanTitle);
    if (!iconPath.trimmed().isEmpty()) {
        writeRegStr(hItem, L"Icon", iconPath.trimmed());
    }
    if (addSeparator) {
        writeRegDword(hItem, L"CommandFlags", kCmdFlagSepBefore);
        writeRegStr(hItem, L"SeparatorBefore", "");
    }

    if (!subItemsRaw.isEmpty()) {
        writeRegStr(hItem, L"SubCommands", subItemsRaw.join(";;"));
    } else if (!cleanCmd.isEmpty()) {
        HKEY hCmd = nullptr;
        QString cmdPath = itemPath + "\\command";
        if (RegCreateKeyExW(HKEY_CURRENT_USER, cmdPath.toStdWString().c_str(),
                            0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hCmd, nullptr) == ERROR_SUCCESS) {
            writeRegStr(hCmd, nullptr, cleanCmd);
            RegCloseKey(hCmd);
        }
    }

    RegCloseKey(hItem);
    notifyShellChanged();
    return true;
}

bool ContextMenuEditor::isClassicMenuForced() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kClassicMenuClsidPath, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    RegCloseKey(hKey);
    return true;
}

bool ContextMenuEditor::setClassicMenuForced(bool forceClassic, QString* errorOut) {
    if (forceClassic) {
        HKEY hKey = nullptr;
        DWORD disp = 0;
        LONG res = RegCreateKeyExW(HKEY_CURRENT_USER, kClassicMenuClsidPath, 0, nullptr,
                                   REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hKey, &disp);
        if (res != ERROR_SUCCESS) {
            if (errorOut) *errorOut = QString("Ошибка записи ключа классического меню (код %1)").arg(res);
            return false;
        }
        wchar_t emptyVal[] = L"";
        LONG wr = RegSetValueExW(hKey, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(emptyVal), sizeof(emptyVal));
        RegCloseKey(hKey);
        if (wr != ERROR_SUCCESS) {
            if (errorOut) *errorOut = QString("Ошибка записи значения классического меню (код %1)").arg(wr);
            return false;
        }
        notifyShellChanged();
        return true;
    } else {
        LONG res = RegDeleteTreeW(HKEY_CURRENT_USER, kClassicMenuRootPath);
        if (res != ERROR_SUCCESS && res != ERROR_FILE_NOT_FOUND) {
            if (errorOut) *errorOut = QString("Ошибка возврата нового меню Windows 11 (код %1)").arg(res);
            return false;
        }
        notifyShellChanged();
        return true;
    }
}

void ContextMenuEditor::restartExplorer() {
    QProcess::execute("taskkill", {"/f", "/im", "explorer.exe"});
    QProcess::startDetached("explorer.exe", {});
}
