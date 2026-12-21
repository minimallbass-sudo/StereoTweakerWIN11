#include "AppUninstaller.h"
#include <windows.h>
#include <QDir>
#include <QFileInfo>
#include <QFileIconProvider>
#include <QStyle>
#include <QApplication>
#include <QDateTime>
#include <QDate>
#include <QHash>
#include <QSet>
#include <QProcess>
#include <QRegularExpression>
#include <algorithm>

namespace {
    QString readStr(HKEY hKey, const wchar_t* name) {
        wchar_t buf[1024];
        DWORD sz = sizeof(buf);
        DWORD type = 0;
        if (RegQueryValueExW(hKey, name, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &sz) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ)) {
            return QString::fromWCharArray(buf).trimmed();
        }
        return QString();
    }

    QString cleanIconPath(QString raw) {
        raw = raw.trimmed();
        if (raw.isEmpty()) return QString();
        int comma = raw.lastIndexOf(',');
        if (comma > 0) raw = raw.left(comma);
        raw.remove('"');
        return raw.trimmed();
    }

    QString rot13Decode(const QString& input) {
        QString out;
        out.reserve(input.size());
        for (QChar ch : input) {
            ushort c = ch.unicode();
            if (c >= 'a' && c <= 'z') out.append(QChar('a' + (c - 'a' + 13) % 26));
            else if (c >= 'A' && c <= 'Z') out.append(QChar('A' + (c - 'A' + 13) % 26));
            else out.append(ch);
        }
        return out;
    }

    qint64 fileTimeToEpochSecs(quint64 ft) {
        if (ft == 0) return 0;
        constexpr quint64 kEpochDiff = 116444736000000000ULL;
        if (ft < kEpochDiff) return 0;
        return static_cast<qint64>((ft - kEpochDiff) / 10000000ULL);
    }

    struct UsageStat {
        int count = 0;
        qint64 lastEpoch = 0;
    };

    QHash<QString, UsageStat> loadUserAssistStats() {
        QHash<QString, UsageStat> stats;
        // {CEBFF5CD-ACE2-4F4F-9178-9926F41749EA} — запускаемые EXE в Windows
        constexpr wchar_t kUaPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\UserAssist\\{CEBFF5CD-ACE2-4F4F-9178-9926F41749EA}\\Count";
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kUaPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) return stats;

        DWORD idx = 0;
        wchar_t nameBuf[1024];
        BYTE data[128];
        while (true) {
            DWORD nameLen = 1024;
            DWORD dataLen = sizeof(data);
            DWORD type = 0;
            LONG res = RegEnumValueW(hKey, idx++, nameBuf, &nameLen, nullptr, &type, data, &dataLen);
            if (res != ERROR_SUCCESS) break;
            if (type != REG_BINARY || dataLen < 68) continue;

            QString decoded = rot13Decode(QString::fromWCharArray(nameBuf, static_cast<int>(nameLen)));
            if (!decoded.contains(".exe", Qt::CaseInsensitive)) continue;

            int runCount = static_cast<int>(*reinterpret_cast<const quint32*>(data + 4));
            quint64 rawFt = *reinterpret_cast<const quint64*>(data + 60);
            qint64 epoch = fileTimeToEpochSecs(rawFt);

            QString norm = QDir::cleanPath(decoded).toLower();
            UsageStat& st = stats[norm];
            st.count += qMax(0, runCount);
            if (epoch > st.lastEpoch) st.lastEpoch = epoch;
        }
        RegCloseKey(hKey);
        return stats;
    }

    QString formatLastUsed(qint64 epochSecs) {
        if (epochSecs <= 0) return "Не запускалось";
        QDateTime dt = QDateTime::fromSecsSinceEpoch(epochSecs);
        qint64 days = dt.daysTo(QDateTime::currentDateTime());
        if (days <= 0) return "Сегодня";
        if (days == 1) return "Вчера";
        if (days < 30) return QString("%1 дн. назад").arg(days);
        if (days < 365) return QString("%1 мес. назад").arg(days / 30);
        return dt.toString("dd.MM.yyyy");
    }

    void scanUninstallHive(HKEY root, const QString& subKey, bool isHkcu, QVector<InstalledProgram>& out) {
        HKEY hRoot = nullptr;
        if (RegOpenKeyExW(root, subKey.toStdWString().c_str(), 0, KEY_READ, &hRoot) != ERROR_SUCCESS) return;

        wchar_t nameBuf[256];
        DWORD idx = 0;
        while (true) {
            DWORD len = 256;
            if (RegEnumKeyExW(hRoot, idx++, nameBuf, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;

            QString keyName = QString::fromWCharArray(nameBuf);
            QString fullPath = subKey + "\\" + keyName;
            HKEY hItem = nullptr;
            if (RegOpenKeyExW(root, fullPath.toStdWString().c_str(), 0, KEY_READ, &hItem) == ERROR_SUCCESS) {
                QString disp = readStr(hItem, L"DisplayName");
                QString uninst = readStr(hItem, L"UninstallString");
                if (!disp.isEmpty() && !uninst.isEmpty()) {
                    InstalledProgram p;
                    p.displayName = disp;
                    p.publisher = readStr(hItem, L"Publisher");
                    p.version = readStr(hItem, L"DisplayVersion");
                    p.description = readStr(hItem, L"Comments");
                    if (p.description.isEmpty()) {
                        p.description = !p.publisher.isEmpty()
                            ? QString("Приложение от %1").arg(p.publisher)
                            : "Установленное приложение Windows";
                    }
                    p.iconPath = cleanIconPath(readStr(hItem, L"DisplayIcon"));
                    p.uninstallString = uninst;
                    p.installLocation = readStr(hItem, L"InstallLocation");
                    p.regKeyPath = fullPath;
                    p.isHkcu = isHkcu;
                    out.append(p);
                }
                RegCloseKey(hItem);
            }
        }
        RegCloseKey(hRoot);
    }

    bool isUnsafeToken(const QString& token) {
        if (token.size() < 4) return true;
        static const QStringList blocked = {
            "microsoft", "windows", "google", "intel", "nvidia", "amd",
            "adobe", "apple", "oracle", "python", "system", "common",
            "driver", "drivers", "visual", "update", "updater", "setup",
            "installer", "client", "runtime", "shared", "program", "files",
            "software", "support", "tools", "helper", "service", "services",
            "launcher", "desktop", "studio", "office", "redistributable"
        };
        return blocked.contains(token.toLower());
    }

    void scanDirForToken(const QString& baseDir, const QString& token, QVector<LeftoverItem>& out) {
        if (isUnsafeToken(token)) return;
        QDir dir(baseDir);
        if (!dir.exists()) return;
        for (const QFileInfo& fi : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (fi.fileName().contains(token, Qt::CaseInsensitive)) {
                out.append({QDir::toNativeSeparators(fi.absoluteFilePath()), false, false});
            }
        }
    }

    void scanSoftwareRegForToken(HKEY root, bool isHkcu, const QString& token, QVector<LeftoverItem>& out) {
        if (isUnsafeToken(token)) return;
        HKEY hSoft = nullptr;
        if (RegOpenKeyExW(root, L"Software", 0, KEY_READ, &hSoft) != ERROR_SUCCESS) return;

        wchar_t buf[256];
        DWORD idx = 0;
        while (true) {
            DWORD len = 256;
            if (RegEnumKeyExW(hSoft, idx++, buf, &len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            QString kName = QString::fromWCharArray(buf);
            if (kName.contains(token, Qt::CaseInsensitive)) {
                out.append({"Software\\" + kName, true, isHkcu});
            }
        }
        RegCloseKey(hSoft);
    }
}

QVector<InstalledProgram> AppUninstaller::loadInstalledPrograms() {
    QVector<InstalledProgram> list;
    scanUninstallHive(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", false, list);
    scanUninstallHive(HKEY_LOCAL_MACHINE, "SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall", false, list);
    scanUninstallHive(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", true, list);

    const QHash<QString, UsageStat> ua = loadUserAssistStats();
    for (auto& p : list) {
        QString iconNorm = QDir::cleanPath(p.iconPath).toLower();
        QString locNorm = QDir::cleanPath(p.installLocation).toLower();
        QString nameKey = p.displayName.section(' ', 0, 0).trimmed().toLower();

        int bestCount = 0;
        qint64 bestEpoch = 0;
        for (auto it = ua.constBegin(); it != ua.constEnd(); ++it) {
            const QString& exe = it.key();
            bool matched = false;
            if (!iconNorm.isEmpty() && iconNorm.endsWith(".exe") && exe.endsWith(QFileInfo(iconNorm).fileName())) {
                matched = true;
            } else if (locNorm.size() >= 6 && exe.contains(locNorm)) {
                matched = true;
            } else if (nameKey.size() >= 5 && QFileInfo(exe).completeBaseName().contains(nameKey)) {
                matched = true;
            }
            if (matched) {
                bestCount += it.value().count;
                if (it.value().lastEpoch > bestEpoch) bestEpoch = it.value().lastEpoch;
            }
        }

        // Фоллбэк: если в UserAssist нет записей, смотрим время последнего доступа/изменения exe-файла
        if (bestEpoch == 0 && !p.iconPath.isEmpty() && p.iconPath.endsWith(".exe", Qt::CaseInsensitive) && QFileInfo::exists(p.iconPath)) {
            QFileInfo fi(p.iconPath);
            QDateTime dt = fi.lastRead();
            if (!dt.isValid()) dt = fi.lastModified();
            if (dt.isValid()) bestEpoch = dt.toSecsSinceEpoch();
        }

        p.launchCount = bestCount;
        p.lastUsedEpoch = bestEpoch;
        p.lastUsedLabel = formatLastUsed(bestEpoch);
    }

    std::sort(list.begin(), list.end(), [](const InstalledProgram& a, const InstalledProgram& b) {
        return a.displayName.compare(b.displayName, Qt::CaseInsensitive) < 0;
    });
    return list;
}

QIcon AppUninstaller::iconForProgram(const InstalledProgram& app) {
    static QFileIconProvider provider;
    if (!app.iconPath.isEmpty() && QFileInfo::exists(app.iconPath)) {
        return provider.icon(QFileInfo(app.iconPath));
    }
    return qApp ? qApp->style()->standardIcon(QStyle::SP_DesktopIcon) : QIcon();
}

bool AppUninstaller::runStandardUninstaller(const InstalledProgram& app, QString* errorOut) {
    if (app.uninstallString.isEmpty()) {
        if (errorOut) *errorOut = "Команда удаления не найдена.";
        return false;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::wstring cmd = app.uninstallString.toStdWString();
    QVector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.append(L'\0');

    if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        if (errorOut) *errorOut = QString("Не удалось запустить деинсталлятор (код %1).").arg(GetLastError());
        return false;
    }

    // Ожидаем завершения деинсталлятора без зависания интерфейса (прокачиваем сообщения Win32/Qt)
    while (true) {
        DWORD waitRes = MsgWaitForMultipleObjects(1, &pi.hProcess, FALSE, 80, QS_ALLINPUT);
        if (waitRes == WAIT_OBJECT_0 || waitRes == WAIT_FAILED) break;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

QVector<LeftoverItem> AppUninstaller::scanLeftovers(const InstalledProgram& app) {
    QVector<LeftoverItem> leftovers;

    if (!app.installLocation.isEmpty() && QDir(app.installLocation).exists()) {
        QString cleanLoc = QDir::cleanPath(app.installLocation).toLower();
        bool isSystemRoot = (cleanLoc == "c:/" || cleanLoc == "c:/windows" ||
                             cleanLoc == "c:/program files" || cleanLoc == "c:/program files (x86)" ||
                             cleanLoc == "c:/users" || cleanLoc == "c:/programdata");
        if (!isSystemRoot) {
            leftovers.append({QDir::toNativeSeparators(app.installLocation), false, false});
        }
    }

    QString token = app.displayName.section(' ', 0, 0).trimmed();
    if (token.size() < 4) token = app.displayName.trimmed();

    scanDirForToken(qEnvironmentVariable("APPDATA"), token, leftovers);
    scanDirForToken(qEnvironmentVariable("LOCALAPPDATA"), token, leftovers);
    scanDirForToken("C:/ProgramData", token, leftovers);

    scanSoftwareRegForToken(HKEY_CURRENT_USER, true, token, leftovers);
    scanSoftwareRegForToken(HKEY_LOCAL_MACHINE, false, token, leftovers);
    return leftovers;
}

int AppUninstaller::cleanLeftovers(const QVector<LeftoverItem>& items, const InstalledProgram& app) {
    int removed = 0;
    for (const auto& item : items) {
        if (item.isRegistry) {
            HKEY root = item.isHkcu ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
            if (RegDeleteTreeW(root, item.path.toStdWString().c_str()) == ERROR_SUCCESS) removed++;
        } else {
            if (QDir(item.path).removeRecursively()) removed++;
        }
    }

    HKEY root = app.isHkcu ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
    RegDeleteTreeW(root, app.regKeyPath.toStdWString().c_str());
    return removed;
}

QVector<OrphanProgramCandidate> AppUninstaller::scanOrphanedPrograms(const QString& customRootDir) {
    QVector<OrphanProgramCandidate> found;

    // Собираем уже зарегистрированные пути установки (в нижнем регистре)
    QSet<QString> knownPaths;
    const auto installed = loadInstalledPrograms();
    for (const auto& p : installed) {
        if (!p.installLocation.isEmpty()) {
            knownPaths.insert(QDir::cleanPath(p.installLocation).toLower());
        }
    }

    QStringList roots;
    if (!customRootDir.trimmed().isEmpty()) {
        roots << QDir::cleanPath(customRootDir.trimmed());
    } else {
        const QStringList subNames = {"Program Files", "Program Files (x86)", "Programs", "Apps", "Portable", "Games"};
        for (const QFileInfo& drv : QDir::drives()) {
            const QString base = drv.absoluteFilePath();
            for (const QString& sub : subNames) {
                QString p = QDir::cleanPath(base + sub);
                if (QDir(p).exists()) roots << p;
            }
        }
    }

    const QStringList skipNames = {
        "common files", "windows", "windows defender", "windowsapps", "microsoft",
        "internet explorer", "windows nt", "windows mail", "windows multimedia platform",
        "windows photo viewer", "windows portable devices", "windows security",
        "windows sidebar", "windows media player", "modifiablewindowsapps", "uninstall information"
    };

    QSet<QString> seenFolders;
    for (const QString& root : roots) {
        QDir rdir(root);
        const QFileInfoList subDirs = rdir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QFileInfo& sd : subDirs) {
            const QString folderPath = QDir::cleanPath(sd.absoluteFilePath());
            const QString lowPath = folderPath.toLower();
            const QString lowName = sd.fileName().toLower();
            if (seenFolders.contains(lowPath) || knownPaths.contains(lowPath)) continue;
            if (skipNames.contains(lowName)) continue;

            // Ищем главный .exe в корне папки или на 1 уровень глубже (bin/)
            QString bestExe;
            qint64 bestExeSize = 0;
            QDir appDir(folderPath);
            auto checkDirForExe = [&](const QDir& d) {
                for (const QFileInfo& fi : d.entryInfoList({"*.exe"}, QDir::Files)) {
                    const QString en = fi.fileName().toLower();
                    if (en.contains("unins") || en.contains("setup") || en.contains("crash") || en.contains("update") || en.contains("helper")) continue;
                    if (fi.size() > bestExeSize) {
                        bestExeSize = fi.size();
                        bestExe = fi.absoluteFilePath();
                    }
                }
            };
            checkDirForExe(appDir);
            if (bestExe.isEmpty()) {
                for (const QFileInfo& sub : appDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                    checkDirForExe(QDir(sub.absoluteFilePath()));
                }
            }
            if (bestExe.isEmpty()) continue;

            seenFolders.insert(lowPath);
            OrphanProgramCandidate c;
            c.name = sd.fileName();
            c.folderPath = QDir::toNativeSeparators(folderPath);
            c.mainExePath = QDir::toNativeSeparators(bestExe);
            c.sizeBytes = bestExeSize;
            found.append(c);
        }
    }
    return found;
}

bool AppUninstaller::registerProgramInSystem(const OrphanProgramCandidate& cand, QString* errorOut) {
    if (cand.name.trimmed().isEmpty() || cand.folderPath.trimmed().isEmpty()) {
        if (errorOut) *errorOut = "Некорректные данные программы.";
        return false;
    }

    QString safeKey = cand.name;
    safeKey.replace(QRegularExpression(R"re([^A-Za-z0-9_\-\.\s])re"), "_");
    const QString regPath = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\StereoLinked_" + safeKey.trimmed();

    auto writeToRoot = [&](HKEY root) -> bool {
        HKEY hKey = nullptr;
        if (RegCreateKeyExW(root, regPath.toStdWString().c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
            return false;
        }
        auto setStr = [&](const wchar_t* valName, const QString& val) {
            std::wstring w = val.toStdWString();
            RegSetValueExW(hKey, valName, 0, REG_SZ,
                           reinterpret_cast<const BYTE*>(w.c_str()),
                           static_cast<DWORD>((w.size() + 1) * sizeof(wchar_t)));
        };
        setStr(L"DisplayName", cand.name);
        setStr(L"InstallLocation", cand.folderPath);
        setStr(L"DisplayIcon", cand.mainExePath);
        setStr(L"Publisher", "Связано через StereoTweaker");
        // Ищем родной uninstaller рядом, иначе команда удаления папки
        QString uninstCmd;
        QDir d(cand.folderPath);
        for (const QFileInfo& fi : d.entryInfoList({"*unins*.exe"}, QDir::Files)) {
            uninstCmd = "\"" + QDir::toNativeSeparators(fi.absoluteFilePath()) + "\"";
            break;
        }
        if (uninstCmd.isEmpty()) {
            uninstCmd = QString("cmd.exe /c rmdir /s /q \"%1\"").arg(cand.folderPath);
        }
        setStr(L"UninstallString", uninstCmd);
        RegCloseKey(hKey);
        return true;
    };

    if (!writeToRoot(HKEY_LOCAL_MACHINE)) {
        if (!writeToRoot(HKEY_CURRENT_USER)) {
            if (errorOut) *errorOut = "Не удалось записать программу в реестр Windows.";
            return false;
        }
    }
    return true;
}

bool AppUninstaller::moveProgramToDrive(const InstalledProgram& app, const QString& targetParentDir, QString* reportOut) {
    QString srcDir = QDir::toNativeSeparators(QDir::cleanPath(app.installLocation.trimmed()));
    if (srcDir.isEmpty() || !QDir(srcDir).exists()) {
        if (reportOut) *reportOut = "У выбранной программы не указана или не найдена папка установки.";
        return false;
    }

    const QString lowSrc = srcDir.toLower();
    if (lowSrc.size() <= 3 || lowSrc == "c:\\windows" || lowSrc == "c:\\program files" || lowSrc == "c:\\program files (x86)") {
        if (reportOut) *reportOut = "Нельзя переносить системную корневую папку.";
        return false;
    }

    QString folderName = QFileInfo(srcDir).fileName();
    QString dstDir = QDir::toNativeSeparators(QDir::cleanPath(targetParentDir + "/" + folderName));
    if (srcDir.compare(dstDir, Qt::CaseInsensitive) == 0) {
        if (reportOut) *reportOut = "Целевой путь совпадает с текущим.";
        return false;
    }

    QDir().mkpath(dstDir);
    // 1. Надёжное копирование всех файлов через robocopy
    QProcess robo;
    robo.start("robocopy.exe", {srcDir, dstDir, "/E", "/COPY:DAT", "/R:1", "/W:1", "/NFL", "/NDL", "/NJH", "/NJS"});
    if (!robo.waitForFinished(600000)) {
        robo.kill();
        if (reportOut) *reportOut = "Превышено время копирования файлов.";
        return false;
    }
    // Коды возврата robocopy 0..7 означают успех
    if (robo.exitCode() >= 8) {
        if (reportOut) *reportOut = QString("Ошибка копирования файлов (robocopy код %1). Возможно, программа сейчас запущена — закройте её перед переносом.").arg(robo.exitCode());
        return false;
    }

    // 2. Переименовываем старую папку во временную резервную и создаём NTFS Junction (mklink /J)
    const QString backupOld = srcDir + "_stereo_old";
    if (!QDir().rename(srcDir, backupOld)) {
        if (reportOut) *reportOut = "Файлы скопированы в " + dstDir + ", но старая папка занята запущенным процессом. Закройте программу и повторите перенос.";
        return false;
    }

    QProcess mk;
    mk.start("cmd.exe", {"/c", "mklink", "/J", srcDir, dstDir});
    mk.waitForFinished(15000);
    if (mk.exitCode() != 0) {
        // Откатываем переименование
        QDir().rename(backupOld, srcDir);
        if (reportOut) *reportOut = "Не удалось создать NTFS-ссылку (Junction) на старом месте. Изменения отменены.";
        return false;
    }

    // 3. Удаляем старую резервную копию и обновляем InstallLocation в реестре
    QDir(backupOld).removeRecursively();
    if (!app.regKeyPath.isEmpty()) {
        HKEY root = app.isHkcu ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, app.regKeyPath.toStdWString().c_str(), 0, KEY_SET_VALUE, &hKey) == ERROR_SUCCESS) {
            std::wstring wDst = dstDir.toStdWString();
            RegSetValueExW(hKey, L"InstallLocation", 0, REG_SZ,
                           reinterpret_cast<const BYTE*>(wDst.c_str()),
                           static_cast<DWORD>((wDst.size() + 1) * sizeof(wchar_t)));
            RegCloseKey(hKey);
        }
    }

    if (reportOut) {
        *reportOut = QString("«%1» перенесена в %2.\nНа старом месте создана прозрачная NTFS-ссылка — все ярлыки и настройки сохранены!").arg(app.displayName, dstDir);
    }
    return true;
}