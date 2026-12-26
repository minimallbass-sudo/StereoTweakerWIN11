#include "UpdatesManager.h"
#include "AppLogger.h"
#include <windows.h>
#include <QProcess>
#include <QSettings>
#include <QDateTime>
#include <QDesktopServices>
#include <QUrl>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QFileInfo>
#include <QDir>
#include <QSet>
#include <QElapsedTimer>
#include <thread>
#include <mutex>

namespace {
    constexpr wchar_t kWuPolicyKey[] = L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsUpdate\\AU";
    constexpr wchar_t kUxSettingsKey[] = L"SOFTWARE\\Microsoft\\WindowsUpdate\\UX\\Settings";

    DWORD readRegDword(HKEY root, const wchar_t* subKey, const wchar_t* valName, DWORD fallback = 0) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) return fallback;
        DWORD val = fallback, sz = sizeof(val), type = 0;
        if (RegQueryValueExW(hKey, valName, nullptr, &type, reinterpret_cast<LPBYTE>(&val), &sz) != ERROR_SUCCESS || type != REG_DWORD) {
            val = fallback;
        }
        RegCloseKey(hKey);
        return val;
    }

    bool regKeyExists(HKEY root, const wchar_t* subKey) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            return true;
        }
        return false;
    }

    bool writeRegDword(HKEY root, const wchar_t* subKey, const wchar_t* valName, DWORD val) {
        HKEY hKey = nullptr;
        if (RegCreateKeyExW(root, subKey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
            return false;
        }
        LONG res = RegSetValueExW(hKey, valName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(val));
        RegCloseKey(hKey);
        return res == ERROR_SUCCESS;
    }

    bool writeRegStr(HKEY root, const wchar_t* subKey, const wchar_t* valName, const QString& val) {
        HKEY hKey = nullptr;
        if (RegCreateKeyExW(root, subKey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
            return false;
        }
        std::wstring w = val.toStdWString();
        LONG res = RegSetValueExW(hKey, valName, 0, REG_SZ, reinterpret_cast<const BYTE*>(w.c_str()),
                                  static_cast<DWORD>((w.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(hKey);
        return res == ERROR_SUCCESS;
    }

    void deleteRegVal(HKEY root, const wchar_t* subKey, const wchar_t* valName) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, subKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hKey) == ERROR_SUCCESS) {
            RegDeleteValueW(hKey, valName);
            RegCloseKey(hKey);
        }
    }

    bool setServiceStartMode(const QString& name, bool disable) {
        SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        if (!hScm) return false;
        SC_HANDLE hSvc = OpenServiceW(hScm, name.toStdWString().c_str(), SERVICE_CHANGE_CONFIG | SERVICE_STOP | SERVICE_QUERY_STATUS);
        if (!hSvc) {
            CloseServiceHandle(hScm);
            return false;
        }

        QSettings st("StereoTipLab", "StereoTweaker");
        DWORD startType = SERVICE_DEMAND_START;
        if (disable) {
            DWORD needed = 0;
            QueryServiceConfigW(hSvc, nullptr, 0, &needed);
            if (needed > 0) {
                QByteArray buf(static_cast<int>(needed), 0);
                auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
                if (QueryServiceConfigW(hSvc, cfg, needed, &needed) && cfg->dwStartType != SERVICE_DISABLED) {
                    st.setValue("WuOrigStart/" + name, static_cast<uint>(cfg->dwStartType));
                }
            }
            startType = SERVICE_DISABLED;
        } else {
            DWORD saved = static_cast<DWORD>(st.value("WuOrigStart/" + name, static_cast<uint>(SERVICE_DEMAND_START)).toUInt());
            if (saved == SERVICE_DISABLED || saved > SERVICE_DEMAND_START) saved = SERVICE_DEMAND_START;
            startType = saved;
        }

        BOOL ok = ChangeServiceConfigW(hSvc, SERVICE_NO_CHANGE, startType, SERVICE_NO_CHANGE,
                                       nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
        if (disable) {
            SERVICE_STATUS ss{};
            ControlService(hSvc, SERVICE_CONTROL_STOP, &ss);
        }
        CloseServiceHandle(hSvc);
        CloseServiceHandle(hScm);
        return ok == TRUE;
    }

    QString stripSpinners(QString raw) {
        raw.replace('\r', '\n');
        static const QRegularExpression ansiRe(R"(\x1B\[[0-9;?]*[A-Za-z])");
        raw.remove(ansiRe);
        return raw;
    }

    QString runExeUtf8(const QString& exe, const QStringList& args, int timeoutMs,
                       int* exitCodeOut = nullptr, bool* timedOutOut = nullptr,
                       std::function<void(const QString&)> onChunk = nullptr) {
        if (exitCodeOut) *exitCodeOut = -1;
        if (timedOutOut) *timedOutOut = false;

        QProcess p;
        p.setProcessChannelMode(QProcess::MergedChannels);
        p.start(exe, args);
        if (!p.waitForStarted(6000)) {
            return QString();
        }
        QByteArray total;
        QElapsedTimer timer;
        timer.start();
        while (p.state() != QProcess::NotRunning) {
            if (p.waitForReadyRead(250)) {
                QByteArray chunk = p.readAll();
                if (!chunk.isEmpty()) {
                    total.append(chunk);
                    if (onChunk) onChunk(stripSpinners(QString::fromUtf8(chunk)));
                }
            }
            if (timer.elapsed() > timeoutMs) {
                if (timedOutOut) *timedOutOut = true;
                p.kill();
                p.waitForFinished(1500);
                break;
            }
        }
        QByteArray rest = p.readAll();
        if (!rest.isEmpty()) {
            total.append(rest);
            if (onChunk) onChunk(stripSpinners(QString::fromUtf8(rest)));
        }
        if (exitCodeOut) *exitCodeOut = p.exitCode();
        return QString::fromUtf8(total);
    }

    QString findWingetExe() {
        QString p = QStandardPaths::findExecutable("winget");
        if (!p.isEmpty() && QFileInfo::exists(p)) return p;
        const QString local = qEnvironmentVariable("LOCALAPPDATA") + "\\Microsoft\\WindowsApps\\winget.exe";
        if (QFileInfo::exists(local)) return local;
        // Также проверяем системную папку WindowsApps (актуально при запуске от Администратора)
        const QString pf = qEnvironmentVariable("ProgramFiles") + "\\WindowsApps";
        QDir d(pf);
        const QStringList dirs = d.entryList({"Microsoft.DesktopAppInstaller_*_x64__8wekyb3d8bbwe"}, QDir::Dirs, QDir::Name | QDir::Reversed);
        for (const QString& sub : dirs) {
            const QString cand = pf + "\\" + sub + "\\winget.exe";
            if (QFileInfo::exists(cand)) return cand;
        }
        return QString();
    }

    bool isLikelyWingetId(const QString& s) {
        if (s.isEmpty() || s.contains(' ')) return false;
        if (s.startsWith("ARP\\") || s.startsWith("MSIX\\")) return true;
        if (s.contains('.') && s.size() >= 4 && !s.startsWith('.')) return true;
        if (s.size() == 12 && QRegularExpression("^[A-Z0-9]{12}$").match(s).hasMatch()) return true; // MS Store ID (9N...)
        return false;
    }

    bool parseWingetUpgradeLine(const QString& line, AvailableUpdateItem& out) {
        // Формат таблицы winget: Name | Id | Version | Available | Source
        // Разбиваем по 2+ пробелам; если имя длинное и слилось с Id — ищем справа колонки Source/Available/Version/Id
        QStringList cols = line.split(QRegularExpression("\\s{2,}"), Qt::SkipEmptyParts);
        if (cols.size() >= 4) {
            QString source = cols.last().toLower();
            int rightIdx = cols.size() - 1;
            if (source == "winget" || source == "msstore") {
                rightIdx = cols.size() - 2;
            } else {
                source = "winget";
            }
            if (rightIdx >= 2) {
                const QString avail = cols[rightIdx];
                const QString curVer = cols[rightIdx - 1];
                QString id = cols[rightIdx - 2];
                QString name;
                if (rightIdx >= 3) {
                    name = cols.mid(0, rightIdx - 2).join(" ");
                } else {
                    // Возможно Name и Id разделились одним пробелом
                    const int sp = id.lastIndexOf(' ');
                    if (sp > 0) {
                        name = id.left(sp).trimmed();
                        id = id.mid(sp + 1).trimmed();
                    }
                }
                if (isLikelyWingetId(id)) {
                    out.kind = "Приложение";
                    out.title = name.isEmpty() ? id : name;
                    out.versionInfo = QString("%1 → %2").arg(curVer, avail);
                    out.actionId = id;
                    out.source = source;
                    out.selectable = true;
                    return true;
                }
            }
        }
        // Резервный парсер по токенам с конца строки
        QStringList toks = line.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
        if (toks.size() >= 5 && (toks.last().compare("winget", Qt::CaseInsensitive) == 0 ||
                                 toks.last().compare("msstore", Qt::CaseInsensitive) == 0)) {
            const QString src = toks.takeLast().toLower();
            const QString avail = toks.takeLast();
            QString curVer = toks.takeLast();
            if (curVer == "<" && !toks.isEmpty()) { curVer = "< " + avail; } // "< 1.0"
            if (!toks.isEmpty() && toks.last() == "<") {
                toks.takeLast();
                curVer = "< " + curVer;
            }
            if (!toks.isEmpty()) {
                const QString id = toks.takeLast();
                const QString name = toks.join(" ");
                if (isLikelyWingetId(id)) {
                    out.kind = "Приложение";
                    out.title = name.isEmpty() ? id : name;
                    out.versionInfo = QString("%1 → %2").arg(curVer, avail);
                    out.actionId = id;
                    out.source = src;
                    out.selectable = true;
                    return true;
                }
            }
        }
        return false;
    }
}

bool UpdatesManager::areUpdatesDisabled() {
    return readRegDword(HKEY_LOCAL_MACHINE, kWuPolicyKey, L"NoAutoUpdate", 0) == 1;
}

bool UpdatesManager::isWuServiceAccessible(QString* reasonOut) {
    if (areUpdatesDisabled()) {
        if (reasonOut) *reasonOut = "Автообновления Windows отключены (NoAutoUpdate=1). Включите их сверху для проверки Windows и драйверов.";
        return false;
    }
    SC_HANDLE hScm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!hScm) return true;
    SC_HANDLE hSvc = OpenServiceW(hScm, L"wuauserv", SERVICE_QUERY_CONFIG);
    if (!hSvc) {
        CloseServiceHandle(hScm);
        if (reasonOut) *reasonOut = "Служба Центра обновления Windows (wuauserv) недоступна.";
        return false;
    }
    DWORD needed = 0;
    QueryServiceConfigW(hSvc, nullptr, 0, &needed);
    bool disabled = false;
    if (needed > 0) {
        QByteArray buf(static_cast<int>(needed), 0);
        auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
        if (QueryServiceConfigW(hSvc, cfg, needed, &needed) && cfg->dwStartType == SERVICE_DISABLED) {
            disabled = true;
        }
    }
    CloseServiceHandle(hSvc);
    CloseServiceHandle(hScm);
    if (disabled && reasonOut) {
        *reasonOut = "Служба wuauserv отключена. Нажмите «Включить обновления» сверху.";
    }
    return !disabled;
}

bool UpdatesManager::setUpdatesDisabled(bool disable, QString* messageOut) {
    bool regOk = writeRegDword(HKEY_LOCAL_MACHINE, kWuPolicyKey, L"NoAutoUpdate", disable ? 1 : 0);
    writeRegDword(HKEY_LOCAL_MACHINE, kWuPolicyKey, L"AUOptions", disable ? 2 : 4);

    if (!regOk) {
        if (messageOut) *messageOut = "Нет прав администратора для изменения политик Центра обновления Windows.";
        return false;
    }

    setServiceStartMode("wuauserv", disable);
    setServiceStartMode("UsoSvc", disable);
    setServiceStartMode("BITS", disable);

    if (messageOut) {
        *messageOut = disable
            ? "Автообновления Windows отключены (политика NoAutoUpdate=1, службы wuauserv/UsoSvc/BITS остановлены)."
            : "Обновления Windows снова включены (политика и службы восстановлены).";
    }
    return true;
}

bool UpdatesManager::pauseUpdatesDays(int days, QString* messageOut) {
    if (days < 1) days = 7;
    if (days > 365) days = 365;
    writeRegDword(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\WindowsUpdate\\UX\\Settings", L"FlightSettingsMaxPauseDays", static_cast<DWORD>(days));

    QDateTime now = QDateTime::currentDateTimeUtc();
    QDateTime expiry = now.addDays(days);
    QString startIso = now.toString(Qt::ISODate);
    QString expIso = expiry.toString(Qt::ISODate);

    bool ok = writeRegStr(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseUpdatesStartTime", startIso) &&
              writeRegStr(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseUpdatesExpiryTime", expIso) &&
              writeRegStr(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseFeatureUpdatesStartTime", startIso) &&
              writeRegStr(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseFeatureUpdatesEndTime", expIso) &&
              writeRegStr(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseQualityUpdatesStartTime", startIso) &&
              writeRegStr(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseQualityUpdatesEndTime", expIso);

    if (messageOut) {
        *messageOut = ok
            ? QString("Обновления Windows поставлены на паузу на %1 дн. (до %2).").arg(days).arg(expiry.toLocalTime().toString("dd.MM.yyyy"))
            : "Не удалось поставить обновления на паузу (требуются права администратора).";
    }
    return ok;
}

bool UpdatesManager::resumeUpdates(QString* messageOut) {
    deleteRegVal(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseUpdatesStartTime");
    deleteRegVal(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseUpdatesExpiryTime");
    deleteRegVal(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseFeatureUpdatesStartTime");
    deleteRegVal(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseFeatureUpdatesEndTime");
    deleteRegVal(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseQualityUpdatesStartTime");
    deleteRegVal(HKEY_LOCAL_MACHINE, kUxSettingsKey, L"PauseQualityUpdatesEndTime");
    setUpdatesDisabled(false, nullptr);
    if (messageOut) *messageOut = "Пауза и блокировка обновлений сняты.";
    return true;
}

bool UpdatesManager::isRebootPending() {
    if (regKeyExists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired")) return true;
    if (regKeyExists(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending")) return true;
    return false;
}

bool UpdatesManager::restartWindowsNow(QString* errorOut) {
    bool ok = QProcess::startDetached("shutdown.exe", {"/r", "/t", "3", "/c", "StereoTweaker: перезагрузка после установки обновлений"});
    if (!ok && errorOut) {
        *errorOut = "Не удалось запустить перезагрузку (запустите программу от имени Администратора).";
    }
    return ok;
}

QVector<AvailableUpdateItem> UpdatesManager::checkAllUpdates(ProgressFn onProgress, QString* noteOut) {
    QVector<AvailableUpdateItem> wuItems, pnpItems, wgItems;
    QStringList notes;
    std::mutex mtx;

    if (onProgress) onProgress(12, "Параллельный поиск: Windows Update, драйверы и программы (winget)...");

    // Поток 1: Windows Update (драйверы + компоненты) — автозапуск wuauserv, 55 сек + офлайн-фолбэк
    std::thread tWu([&]() {
        QString wuReason;
        if (!isWuServiceAccessible(&wuReason)) {
            std::lock_guard<std::mutex> lk(mtx);
            notes << wuReason;
            return;
        }
        const QString psWu =
            "[Console]::OutputEncoding = [System.Text.Encoding]::UTF8; "
            "$OutputEncoding = [System.Text.Encoding]::UTF8; "
            "try { "
            "  $svc = Get-Service wuauserv -ErrorAction SilentlyContinue; "
            "  if ($svc -and $svc.Status -ne 'Running') { Start-Service wuauserv -ErrorAction SilentlyContinue } "
            "  $s = New-Object -ComObject Microsoft.Update.Session; "
            "  $srch = $s.CreateUpdateSearcher(); "
            "  $srch.Online = $true; "
            "  $srch.IncludePotentiallySupersededUpdates = $false; "
            "  $queries = @(\"IsInstalled=0 and Type='Driver'\", \"IsInstalled=0 and Type='Software' and IsHidden=0\"); "
            "  $seen = @{}; "
            "  foreach ($q in $queries) { "
            "    $res = $null; "
            "    try { $res = $srch.Search($q) } catch { "
            "      try { $srch.Online = $false; $res = $srch.Search($q) } catch {} "
            "    } "
            "    if (-not $res) { continue } "
            "    foreach ($u in $res.Updates) { "
            "      $uid = $u.Identity.UpdateID; "
            "      if ($seen.ContainsKey($uid)) { continue } "
            "      $seen[$uid] = $true; "
            "      $t = if ($u.Type -eq 2) {'Драйвер'} else {'Компонент Windows'}; "
            "      $src = if ($u.Type -eq 2) {'wu_driver'} else {'wu_software'}; "
            "      $mb = [math]::Round($u.MaxDownloadSize / 1MB, 1); "
            "      $title = ($u.Title -replace '\\|','/'); "
            "      Write-Output ('UPD|' + $t + '|' + $title + '|' + $mb + ' МБ|' + $uid + '|' + $src); "
            "    } "
            "  } "
            "} catch { Write-Output ('ERR|' + $_.Exception.Message) }";
        int rc = 0;
        bool timedOut = false;
        QString wuOut = stripSpinners(runExeUtf8("powershell.exe",
            {"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", psWu},
            55000, &rc, &timedOut));
        if (timedOut) {
            std::lock_guard<std::mutex> lk(mtx);
            notes << "Windows Update отвечает слишком долго (55 сек) — проверьте интернет или службу wuauserv.";
            return;
        }
        QSet<QString> localSeen;
        for (const QString& raw : wuOut.split('\n', Qt::SkipEmptyParts)) {
            QString line = raw.trimmed();
            if (line.startsWith("UPD|")) {
                QStringList parts = line.split('|');
                if (parts.size() >= 6 && !localSeen.contains(parts[4].trimmed())) {
                    localSeen.insert(parts[4].trimmed());
                    wuItems.append({parts[1], parts[2], parts[3], parts[4].trimmed(), parts[5], true});
                }
            } else if (line.startsWith("ERR|")) {
                std::lock_guard<std::mutex> lk(mtx);
                notes << ("Windows Update: " + line.mid(4).left(120));
            }
        }
    });

    // Поток 2: Только реально подключённые (-PresentOnly) устройства с ошибками драйверов (БЕЗ фантомов CM_PROB_PHANTOM / код 45!)
    std::thread tPnp([&]() {
        const QString psPnp =
            "[Console]::OutputEncoding = [System.Text.Encoding]::UTF8; "
            "try { "
            "  Get-PnpDevice -PresentOnly | Where-Object { "
            "    ($_.Status -eq 'Error' -or $_.Status -eq 'Degraded') -and $_.ConfigManagerErrorCode -ne 0 -and $_.ConfigManagerErrorCode -ne 45 "
            "  } | ForEach-Object { "
            "    $n = ($_.FriendlyName -replace '\\|','/'); if (-not $n) { $n = $_.InstanceId }; "
            "    $hw = ($_.HardwareID | Select-Object -First 1); if (-not $hw) { $hw = $_.InstanceId }; "
            "    Write-Output ('DEV|' + $n + '|Код ' + $_.ConfigManagerErrorCode + '|' + $hw); "
            "  } "
            "} catch {}";
        QString pnpOut = stripSpinners(runExeUtf8("powershell.exe",
            {"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", psPnp}, 9000));
        for (const QString& raw : pnpOut.split('\n', Qt::SkipEmptyParts)) {
            QString line = raw.trimmed();
            if (line.startsWith("DEV|")) {
                QStringList parts = line.split('|');
                if (parts.size() >= 4) {
                    pnpItems.append({"Драйвер (ошибка)", parts[1], parts[2], parts[3], "device", false});
                }
            }
        }
    });

    // Поток 3: Обновления всех программ через winget (быстро, без долгого source update на каждом клике)
    std::thread tWg([&]() {
        QString winget = findWingetExe();
        if (winget.isEmpty()) {
            std::lock_guard<std::mutex> lk(mtx);
            notes << "winget не найден (установите App Installer из Microsoft Store).";
            return;
        }
        int rc = 0;
        bool timedOut = false;
        // Без --include-unknown (пакеты с Unknown-версией в winget не имеют корректного апгрейда и вызывают ошибки)
        QString wgOut = stripSpinners(runExeUtf8(winget, {
            "upgrade", "--accept-source-agreements", "--disable-interactivity"
        }, 45000, &rc, &timedOut));
        if (timedOut || (rc != 0 && !wgOut.contains("---"))) {
            // Резервный запрос только по источнику winget (если msstore временно недоступен)
            wgOut = stripSpinners(runExeUtf8(winget, {
                "upgrade", "--source", "winget", "--accept-source-agreements", "--disable-interactivity"
            }, 35000, &rc, &timedOut));
        }
        if (timedOut) {
            std::lock_guard<std::mutex> lk(mtx);
            notes << "winget не ответил за 45 сек.";
            return;
        }
        bool inTable = false;
        QSet<QString> localSeen;
        for (const QString& raw : wgOut.split('\n')) {
            QString line = raw.trimmed();
            if (line.startsWith("---")) { inTable = true; continue; }
            if (!inTable || line.isEmpty()) continue;
            if (line.contains("upgrades available", Qt::CaseInsensitive) ||
                line.contains("доступн", Qt::CaseInsensitive) ||
                line.contains("package(s) have version numbers", Qt::CaseInsensitive) ||
                line.contains("пакет(ов) имеют номера", Qt::CaseInsensitive) ||
                line.contains("следующие пакеты", Qt::CaseInsensitive) ||
                line.contains("The following packages", Qt::CaseInsensitive)) {
                continue;
            }
            AvailableUpdateItem parsed;
            if (parseWingetUpgradeLine(line, parsed) &&
                !parsed.versionInfo.startsWith("Unknown", Qt::CaseInsensitive) &&
                !localSeen.contains(parsed.actionId.toLower())) {
                localSeen.insert(parsed.actionId.toLower());
                wgItems.append(parsed);
            }
        }
    });

    tPnp.join();
    if (onProgress) onProgress(48, "Оборудование проверено, завершаем поиск программ и Windows Update...");
    tWg.join();
    if (onProgress) onProgress(78, "Программы проверены, завершаем Microsoft Update...");
    tWu.join();

    QVector<AvailableUpdateItem> items;
    items.reserve(wuItems.size() + wgItems.size() + pnpItems.size());
    items.append(wuItems);
    items.append(wgItems);
    items.append(pnpItems);

    if (noteOut) *noteOut = notes.join("  •  ");
    if (onProgress) onProgress(100, QString("Проверка завершена. Найдено обновлений: %1").arg(items.size()));
    return items;
}

UpdateInstallReport UpdatesManager::installItemsWithProgress(const QVector<AvailableUpdateItem>& items,
                                                             const QVector<int>& rowIndices,
                                                             ItemProgressFn onItemProgress,
                                                             ProgressFn onOverall) {
    UpdateInstallReport rep;
    const int total = qMin(items.size(), rowIndices.size());
    if (total == 0) {
        rep.success = true;
        rep.summary = "Нет выбранных элементов для установки.";
        if (onOverall) onOverall(100, rep.summary);
        return rep;
    }

    const QString winget = findWingetExe();
    QStringList details;

    for (int idx = 0; idx < total; ++idx) {
        const auto& it = items[idx];
        const int row = rowIndices[idx];
        const int basePct = (idx * 100) / total;
        if (onOverall) onOverall(basePct, QString("[%1/%2] %3…").arg(idx + 1).arg(total).arg(it.title));

        if (!it.selectable || it.actionId.trimmed().isEmpty()) {
            ++rep.failedOrSkipped;
            if (onItemProgress) onItemProgress(row, 100, "Только вручную", true, false);
            continue;
        }

        if (it.source == "wu_driver" || it.source == "wu_software") {
            if (onItemProgress) onItemProgress(row, 15, "Загрузка из Windows Update…", false, false);
            QString uidEsc = it.actionId;
            uidEsc.replace("'", "''");
            const QString psOne = QString(
                "[Console]::OutputEncoding = [System.Text.Encoding]::UTF8; "
                "try { "
                "  $s = New-Object -ComObject Microsoft.Update.Session; "
                "  $srch = $s.CreateUpdateSearcher(); "
                "  $q = if ('%1' -eq 'wu_driver') {\"IsInstalled=0 and Type='Driver'\"} else {\"IsInstalled=0 and Type='Software'\"}; "
                "  $coll = New-Object -ComObject Microsoft.Update.UpdateColl; "
                "  foreach ($onlineMode in @($false, $true)) { "
                "    $srch.Online = $onlineMode; "
                "    try { $res = $srch.Search($q) } catch { continue } "
                "    foreach ($u in $res.Updates) { "
                "      if ($u.Identity.UpdateID -eq '%2') { "
                "        if (-not $u.EulaAccepted) { $u.AcceptEula() | Out-Null } "
                "        $coll.Add($u) | Out-Null; break "
                "      } "
                "    } "
                "    if ($coll.Count -gt 0) { break } "
                "  } "
                "  if ($coll.Count -eq 0) { Write-Output 'RES|NOTFOUND'; exit 0 } "
                "  Write-Output 'STAGE|DOWNLOAD'; "
                "  $dl = $s.CreateUpdateDownloader(); $dl.Updates = $coll; $dl.Download() | Out-Null; "
                "  if (-not $coll.Item(0).IsDownloaded) { Write-Output 'RES|DLFAIL'; exit 1 } "
                "  Write-Output 'STAGE|INSTALL'; "
                "  $inst = $s.CreateUpdateInstaller(); $inst.Updates = $coll; $ir = $inst.Install(); "
                "  $code = $ir.GetUpdateResult(0).ResultCode; "
                "  $reb = if ($ir.RebootRequired) { 1 } else { 0 }; "
                "  Write-Output ('RES|' + $code + '|' + $reb); "
                "} catch { Write-Output ('ERR|' + $_.Exception.Message); exit 1 }")
                .arg(it.source, uidEsc);

            int rc = 0;
            bool timedOut = false;
            QString out = runExeUtf8("powershell.exe",
                {"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command", psOne},
                240000, &rc, &timedOut,
                [row, &onItemProgress](const QString& chunk) {
                    if (!onItemProgress) return;
                    if (chunk.contains("STAGE|DOWNLOAD")) onItemProgress(row, 40, "Скачивание…", false, false);
                    else if (chunk.contains("STAGE|INSTALL")) onItemProgress(row, 75, "Установка…", false, false);
                });

            bool ok = false;
            QString errTxt;
            for (const QString& l : out.split('\n', Qt::SkipEmptyParts)) {
                const QString tr = l.trimmed();
                if (tr.startsWith("RES|")) {
                    const QStringList p = tr.split('|');
                    if (p.size() >= 2 && (p[1] == "2" || p[1] == "3")) {
                        ok = true;
                        if (p.size() >= 3 && p[2] == "1") rep.rebootRequired = true;
                    } else if (p.size() >= 2 && p[1] == "NOTFOUND") {
                        errTxt = "Уже установлено";
                        ok = true;
                    } else {
                        errTxt = "Код WU: " + (p.size() >= 2 ? p[1] : "ошибка");
                    }
                } else if (tr.startsWith("ERR|")) {
                    errTxt = tr.mid(4).left(80);
                }
            }
            if (ok) {
                if (it.source == "wu_driver") ++rep.driversUpdated;
                else ++rep.windowsUpdated;
                if (onItemProgress) onItemProgress(row, 100, "Установлено ✓", true, true);
            } else {
                ++rep.failedOrSkipped;
                if (onItemProgress) onItemProgress(row, 100, timedOut ? "Таймаут" : (errTxt.isEmpty() ? "Ошибка WU" : errTxt), true, false);
            }
        } else {
            // Приложение winget: живая установка с парсингом прогресса %
            if (winget.isEmpty()) {
                ++rep.failedOrSkipped;
                if (onItemProgress) onItemProgress(row, 100, "winget не найден", true, false);
                continue;
            }
            if (onItemProgress) onItemProgress(row, 10, "Запуск winget…", false, false);
            int lastPct = 10;
            int rc = 0;
            bool timedOut = false;

            auto runWgUpgrade = [&](bool silent, bool force) -> QString {
                QStringList args = {"upgrade", "--id", it.actionId, "--exact",
                                    "--accept-source-agreements", "--accept-package-agreements",
                                    "--disable-interactivity"};
                if (it.source == "winget" || it.source == "msstore") {
                    args << "--source" << it.source;
                }
                if (silent) args << "--silent";
                if (force)  args << "--force";
                return runExeUtf8(winget, args, 240000, &rc, &timedOut,
                    [row, &lastPct, &onItemProgress](const QString& chunk) {
                        if (!onItemProgress) return;
                        static const QRegularExpression pctRe(R"((\d{1,3})\s*%)");
                        auto m = pctRe.match(chunk);
                        if (m.hasMatch()) {
                            int p = qBound(15, m.captured(1).toInt(), 92);
                            if (p > lastPct) {
                                lastPct = p;
                                onItemProgress(row, p, QString("Загрузка %1%…").arg(p), false, false);
                            }
                        } else if (chunk.contains("Downloading", Qt::CaseInsensitive) || chunk.contains("Скачивание", Qt::CaseInsensitive) || chunk.contains("Загрузка", Qt::CaseInsensitive)) {
                            if (lastPct < 30) { lastPct = 30; onItemProgress(row, 30, "Скачивание…", false, false); }
                        } else if (chunk.contains("Starting package install", Qt::CaseInsensitive) || chunk.contains("Установка", Qt::CaseInsensitive) || chunk.contains("Installing", Qt::CaseInsensitive)) {
                            if (lastPct < 75) { lastPct = 75; onItemProgress(row, 75, "Установка…", false, false); }
                        }
                    });
            };

            auto isWgSuccess = [](int code, const QString& txt, bool tOut) -> bool {
                if (tOut) return false;
                if (code == 0 || code == 3010 || code == 1641 || code == -1978335189) return true;
                return txt.contains("Successfully installed", Qt::CaseInsensitive) ||
                       txt.contains("Успешно установлено", Qt::CaseInsensitive) ||
                       txt.contains("No available upgrade found", Qt::CaseInsensitive) ||
                       txt.contains("Доступных обновлений не найдено", Qt::CaseInsensitive) ||
                       txt.contains("already installed", Qt::CaseInsensitive) ||
                       txt.contains("уже установлен", Qt::CaseInsensitive);
            };

            QString out = runWgUpgrade(true, false);
            bool ok = isWgSuccess(rc, out, timedOut);
            if (!ok && !timedOut) {
                // Повтор с --force (если установщик требует принудительного обновления)
                if (onItemProgress) onItemProgress(row, 45, "Повтор установки…", false, false);
                out = runWgUpgrade(true, true);
                ok = isWgSuccess(rc, out, timedOut);
            }

            if (rc == 3010 || rc == 1641 || out.contains("restart", Qt::CaseInsensitive) || out.contains("перезагруз", Qt::CaseInsensitive)) {
                rep.rebootRequired = true;
            }
            if (ok) {
                ++rep.appsUpdated;
                QString okMsg = (rc == 3010 || rc == 1641) ? "Обновлено (нужен перезапуск) ✓"
                              : (rc == -1978335189 ? "Уже актуально ✓" : "Обновлено ✓");
                if (onItemProgress) onItemProgress(row, 100, okMsg, true, true);
            } else {
                ++rep.failedOrSkipped;
                QString reason = timedOut ? "Таймаут"
                    : (out.contains("running", Qt::CaseInsensitive) || out.contains("запущен", Qt::CaseInsensitive) ? "Закройте программу и повторите"
                    : (out.contains("hash", Qt::CaseInsensitive) || out.contains("хэш", Qt::CaseInsensitive) ? "Несовпадение хэша пакета"
                    : QString("Требует ручной установки (%1)").arg(rc)));
                AppLogger::log(QString("UpdatesManager winget fail [%1]: rc=%2 %3").arg(it.actionId).arg(rc).arg(out.right(220)));
                if (onItemProgress) onItemProgress(row, 100, reason, true, false);
            }
        }
    }

    if (isRebootPending()) rep.rebootRequired = true;
    QStringList sumParts;
    if (rep.driversUpdated > 0) sumParts << QString("Драйверов установлено: %1").arg(rep.driversUpdated);
    if (rep.windowsUpdated > 0) sumParts << QString("Компонентов Windows: %1").arg(rep.windowsUpdated);
    if (rep.appsUpdated > 0) sumParts << QString("Программ обновлено: %1").arg(rep.appsUpdated);
    if (rep.failedOrSkipped > 0) sumParts << QString("Пропущено / ошибок: %1").arg(rep.failedOrSkipped);
    sumParts.append(details);
    rep.summary = sumParts.isEmpty() ? "Готово." : sumParts.join("  •  ");
    rep.success = (rep.failedOrSkipped == 0 || rep.driversUpdated > 0 || rep.windowsUpdated > 0 || rep.appsUpdated > 0);
    if (onOverall) onOverall(100, rep.summary);
    return rep;
}

UpdateInstallReport UpdatesManager::upgradeAllAutomatically(ProgressFn onProgress) {
    QString note;
    auto items = checkAllUpdates(onProgress, &note);
    QVector<int> rows;
    rows.reserve(items.size());
    for (int i = 0; i < items.size(); ++i) rows.append(i);
    return installItemsWithProgress(items, rows, nullptr, onProgress);
}

bool UpdatesManager::upgradeAllWinget(QString* outputOut) {
    UpdateInstallReport rep = upgradeAllAutomatically(nullptr);
    if (outputOut) *outputOut = rep.summary;
    return rep.success;
}

void UpdatesManager::openWindowsUpdateSettings() {
    QDesktopServices::openUrl(QUrl("ms-settings:windowsupdate"));
}
