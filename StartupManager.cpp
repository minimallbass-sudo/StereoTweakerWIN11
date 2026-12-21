#include "StartupManager.h"
#include <windows.h>
#include <QFileInfo>
#include <QFileIconProvider>
#include <QStyle>
#include <QApplication>
#include <QSettings>
#include <QDateTime>
#include <tlhelp32.h>

namespace {
    const wchar_t* kRunPath      = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    const wchar_t* kRunWowPath   = L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run";
    const wchar_t* kDisabledPath = L"Software\\StereoTipLab\\DisabledRun";
    const wchar_t* kDisabledWow  = L"SOFTWARE\\StereoTipLab\\DisabledRunWow64";

    QString extractExeFromCommand(const QString& cmd) {
        QString c = cmd.trimmed();
        if (c.startsWith('"')) {
            int end = c.indexOf('"', 1);
            if (end > 1) return c.mid(1, end - 1);
        }
        int exePos = c.indexOf(".exe", 0, Qt::CaseInsensitive);
        if (exePos > 0) return c.left(exePos + 4).trimmed();
        return c.section(' ', 0, 0);
    }

    void scanKey(HKEY root, const wchar_t* subKey, const QString& locLabel,
                 bool isHkcu, bool isWow64, bool enabled, QVector<StartupEntry>& out) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return;

        DWORD idx = 0;
        wchar_t valName[256];
        BYTE valData[2048];
        while (true) {
            DWORD nameLen = 256;
            DWORD dataLen = sizeof(valData);
            DWORD type = 0;
            LONG res = RegEnumValueW(hKey, idx++, valName, &nameLen, nullptr, &type, valData, &dataLen);
            if (res != ERROR_SUCCESS) break;

            if (type == REG_SZ || type == REG_EXPAND_SZ) {
                int wcharCount = static_cast<int>(dataLen / sizeof(wchar_t));
                QString rawCmd = QString::fromWCharArray(reinterpret_cast<const wchar_t*>(valData), wcharCount);
                rawCmd.remove(QChar('\0'));
                StartupEntry e;
                e.name = QString::fromWCharArray(valName);
                e.command = rawCmd;
                e.exePath = extractExeFromCommand(e.command);
                QFileInfo fi(e.exePath);
                e.description = fi.exists()
                    ? QString("Исполняемый файл: %1 (%2)").arg(fi.fileName(), fi.absolutePath())
                    : "Автоматический запуск при входе в систему";
                e.location = locLabel;
                e.isHkcu = isHkcu;
                e.isWow64 = isWow64;
                e.isEnabled = enabled;
                out.append(e);
            }
        }
        RegCloseKey(hKey);
    }
}

QVector<StartupEntry> StartupManager::loadEntries() {
    QVector<StartupEntry> list;
    scanKey(HKEY_CURRENT_USER, kRunPath, "Пользователь (HKCU)", true, false, true, list);
    scanKey(HKEY_CURRENT_USER, kDisabledPath, "Пользователь (HKCU)", true, false, false, list);
    scanKey(HKEY_LOCAL_MACHINE, kRunPath, "Система (HKLM)", false, false, true, list);
    scanKey(HKEY_LOCAL_MACHINE, kDisabledPath, "Система (HKLM)", false, false, false, list);
    scanKey(HKEY_LOCAL_MACHINE, kRunWowPath, "Система x86 (HKLM)", false, true, true, list);
    scanKey(HKEY_LOCAL_MACHINE, kDisabledWow, "Система x86 (HKLM)", false, true, false, list);
    return list;
}

QIcon StartupManager::iconForEntry(const StartupEntry& entry) {
    static QFileIconProvider provider;
    if (!entry.exePath.isEmpty() && QFileInfo::exists(entry.exePath)) {
        return provider.icon(QFileInfo(entry.exePath));
    }
    return qApp ? qApp->style()->standardIcon(QStyle::SP_FileIcon) : QIcon();
}

bool StartupManager::setEntryEnabled(StartupEntry& entry, bool enable, QString* errorOut) {
    HKEY root = entry.isHkcu ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
    const wchar_t* activePath   = entry.isWow64 ? kRunWowPath : kRunPath;
    const wchar_t* disabledPath = entry.isWow64 ? kDisabledWow : kDisabledPath;

    const wchar_t* srcPath = enable ? disabledPath : activePath;
    const wchar_t* dstPath = enable ? activePath : disabledPath;

    DWORD valueType = REG_SZ;
    HKEY hSrcRead = nullptr;
    if (RegOpenKeyExW(root, srcPath, 0, KEY_READ, &hSrcRead) == ERROR_SUCCESS) {
        DWORD sz = 0;
        RegQueryValueExW(hSrcRead, entry.name.toStdWString().c_str(), nullptr, &valueType, nullptr, &sz);
        if (valueType != REG_SZ && valueType != REG_EXPAND_SZ) valueType = REG_SZ;
        RegCloseKey(hSrcRead);
    }

    HKEY hDst = nullptr;
    if (RegCreateKeyExW(root, dstPath, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hDst, nullptr) != ERROR_SUCCESS) {
        if (errorOut) *errorOut = "Нет прав на запись в реестр автозапуска.";
        return false;
    }

    std::wstring wName = entry.name.toStdWString();
    std::wstring wCmd = entry.command.toStdWString();
    LONG wRes = RegSetValueExW(hDst, wName.c_str(), 0, valueType,
                               reinterpret_cast<const BYTE*>(wCmd.c_str()),
                               static_cast<DWORD>((wCmd.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(hDst);

    if (wRes != ERROR_SUCCESS) {
        if (errorOut) *errorOut = "Ошибка переноса параметра автозапуска.";
        return false;
    }

    HKEY hSrc = nullptr;
    if (RegOpenKeyExW(root, srcPath, 0, KEY_SET_VALUE, &hSrc) == ERROR_SUCCESS) {
        RegDeleteValueW(hSrc, wName.c_str());
        RegCloseKey(hSrc);
    }

    entry.isEnabled = enable;
    return true;
}

bool StartupManager::deleteEntry(const StartupEntry& entry, QString* errorOut) {
    HKEY root = entry.isHkcu ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
    const wchar_t* path = entry.isEnabled
        ? (entry.isWow64 ? kRunWowPath : kRunPath)
        : (entry.isWow64 ? kDisabledWow : kDisabledPath);

    HKEY hKey = nullptr;
    if (RegOpenKeyExW(root, path, 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        if (errorOut) *errorOut = "Не удалось открыть ключ автозапуска для удаления.";
        return false;
    }

    LONG res = RegDeleteValueW(hKey, entry.name.toStdWString().c_str());
    RegCloseKey(hKey);
    if (res != ERROR_SUCCESS && res != ERROR_FILE_NOT_FOUND) {
        if (errorOut) *errorOut = QString("Ошибка удаления (код %1)").arg(res);
        return false;
    }
    return true;
}

QVector<StartupProfile> StartupManager::loadProfiles() {
    QVector<StartupProfile> out = {
        {"mode_ai",      "🤖 Режим ИИ / Нейросети",   {"LM Studio", "Ollama", "Windhawk", "Telegram", "StereoTweaker"}, false},
        {"mode_video",   "🎬 Монтаж видео",           {"Windhawk", "NVIDIA", "Realtek", "RtkAudUService", "StereoTweaker"}, false},
        {"mode_design",  "🎨 Дизайн и 3D",            {"Windhawk", "Wacom", "Realtek", "NVIDIA", "StereoTweaker"}, false},
        {"mode_gaming",  "🎮 Игры (минимум фона)",    {"Steam", "Discord", "Windhawk", "NVIDIA", "Realtek"}, false},
        {"mode_base",    "⚡ Базовый (максимум ОЗУ)", {"Windows Security", "SecurityHealth", "Realtek", "Windhawk"}, false}
    };

    QSettings st("StereoTipLab", "StereoTweaker");
    int count = st.beginReadArray("StartupProfiles");
    for (int i = 0; i < count; ++i) {
        st.setArrayIndex(i);
        StartupProfile p;
        p.id = st.value("id").toString();
        p.titleRu = st.value("title").toString();
        p.enabledNames = st.value("names").toStringList();
        p.isCustom = true;
        if (!p.id.isEmpty() && !p.titleRu.isEmpty()) out.append(p);
    }
    st.endArray();
    return out;
}

bool StartupManager::saveCurrentAsProfile(const QString& titleRu, const QVector<StartupEntry>& entries) {
    QString clean = titleRu.trimmed();
    if (clean.isEmpty()) return false;
    QStringList names;
    for (const auto& e : entries) {
        if (e.isEnabled) names.append(e.name);
    }

    QSettings st("StereoTipLab", "StereoTweaker");
    int count = st.beginReadArray("StartupProfiles");
    struct Row { QString id, title; QStringList names; };
    QVector<Row> rows;
    for (int i = 0; i < count; ++i) {
        st.setArrayIndex(i);
        rows.append({st.value("id").toString(), st.value("title").toString(), st.value("names").toStringList()});
    }
    st.endArray();

    rows.append({"sp_" + QString::number(QDateTime::currentMSecsSinceEpoch()), "★ " + clean, names});
    st.beginWriteArray("StartupProfiles");
    for (int i = 0; i < rows.size(); ++i) {
        st.setArrayIndex(i);
        st.setValue("id", rows[i].id);
        st.setValue("title", rows[i].title);
        st.setValue("names", rows[i].names);
    }
    st.endArray();
    return true;
}

bool StartupManager::deleteProfile(const QString& profileId) {
    QSettings st("StereoTipLab", "StereoTweaker");
    int count = st.beginReadArray("StartupProfiles");
    struct Row { QString id, title; QStringList names; };
    QVector<Row> kept;
    bool removed = false;
    for (int i = 0; i < count; ++i) {
        st.setArrayIndex(i);
        QString id = st.value("id").toString();
        if (id == profileId) { removed = true; continue; }
        kept.append({id, st.value("title").toString(), st.value("names").toStringList()});
    }
    st.endArray();
    if (!removed) return false;

    st.beginWriteArray("StartupProfiles");
    for (int i = 0; i < kept.size(); ++i) {
        st.setArrayIndex(i);
        st.setValue("id", kept[i].id);
        st.setValue("title", kept[i].title);
        st.setValue("names", kept[i].names);
    }
    st.endArray();
    return true;
}

int StartupManager::applyProfile(const StartupProfile& prof, bool closeUnselectedRunning, QString* summaryOut) {
    QVector<StartupEntry> entries = loadEntries();
    QStringList pausedBackup;
    int enabledCnt = 0, disabledCnt = 0, closedCnt = 0;

    for (auto& e : entries) {
        bool keep = false;
        for (const QString& want : prof.enabledNames) {
            if (e.name.contains(want, Qt::CaseInsensitive) || want.compare(e.name, Qt::CaseInsensitive) == 0) {
                keep = true;
                break;
            }
        }
        if (keep) {
            if (!e.isEnabled) setEntryEnabled(e, true, nullptr);
            ++enabledCnt;
        } else {
            if (e.isEnabled) {
                pausedBackup.append(e.name);
                setEntryEnabled(e, false, nullptr);
            }
            ++disabledCnt;
            if (closeUnselectedRunning && !e.exePath.isEmpty()) {
                QString exeName = QFileInfo(e.exePath).fileName();
                QString lowExe = exeName.toLower();
                if (!exeName.isEmpty() && lowExe != "explorer.exe" && lowExe != "dwm.exe" &&
                    lowExe != "svchost.exe" && lowExe != "win11tweaker.exe" && lowExe != "securityhealthsystray.exe") {
                    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
                    if (snap != INVALID_HANDLE_VALUE) {
                        PROCESSENTRY32W pe{};
                        pe.dwSize = sizeof(pe);
                        if (Process32FirstW(snap, &pe)) {
                            do {
                                if (_wcsicmp(pe.szExeFile, exeName.toStdWString().c_str()) == 0 &&
                                    pe.th32ProcessID != GetCurrentProcessId()) {
                                    HANDLE hp = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                                    if (hp) {
                                        if (TerminateProcess(hp, 0)) ++closedCnt;
                                        CloseHandle(hp);
                                    }
                                }
                            } while (Process32NextW(snap, &pe));
                        }
                        CloseHandle(snap);
                    }
                }
            }
        }
    }

    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("StartupPausedNames", pausedBackup);

    if (summaryOut) {
        *summaryOut = QString("Профиль «%1»: оставлено %2, отключено %3%4.")
            .arg(prof.titleRu).arg(enabledCnt).arg(disabledCnt)
            .arg(closeUnselectedRunning ? QString(", выгружено из ОЗУ: %1").arg(closedCnt) : QString());
    }
    return enabledCnt;
}

int StartupManager::restorePausedEntries(QString* summaryOut) {
    QSettings st("StereoTipLab", "StereoTweaker");
    QStringList paused = st.value("StartupPausedNames").toStringList();
    if (paused.isEmpty()) {
        if (summaryOut) *summaryOut = "Нет временно отключённых программ для восстановления.";
        return 0;
    }
    QVector<StartupEntry> entries = loadEntries();
    int restored = 0;
    for (auto& e : entries) {
        if (paused.contains(e.name) && !e.isEnabled) {
            if (setEntryEnabled(e, true, nullptr)) ++restored;
        }
    }
    st.remove("StartupPausedNames");
    if (summaryOut) *summaryOut = QString("Восстановлено программ в автозапуске: %1.").arg(restored);
    return restored;
}