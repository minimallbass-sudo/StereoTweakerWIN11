#include "UpdatesManager.h"
#include <windows.h>
#include <QProcess>
#include <QSettings>
#include <QDateTime>
#include <QDesktopServices>
#include <QUrl>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QFileInfo>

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

    QString runExeUtf8(const QString& exe, const QStringList& args, int timeoutMs, int* exitCodeOut = nullptr, bool* timedOutOut = nullptr) {
        if (exitCodeOut) *exitCodeOut = -1;
        if (timedOutOut) *timedOutOut = false;

        QProcess p;
        p.setProcessChannelMode(QProcess::MergedChannels);
        p.start(exe, args);
        if (!p.waitForStarted(6000)) {
            return QString();
        }
        if (!p.waitForFinished(timeoutMs)) {
            if (timedOutOut) *timedOutOut = true;
            p.kill();
            p.waitForFinished(1500);
            return QString::fromUtf8(p.readAll());
        }
        if (exitCodeOut) *exitCodeOut = p.exitCode();
        return QString::fromUtf8(p.readAll());
    }

    QString stripSpinners(QString raw) {
        raw.replace('\r', '\n');
        // Убираем ANSI escape sequences
        static const QRegularExpression ansiRe(R"(\x1B\[[0-9;?]*[A-Za-z])");
        raw.remove(ansiRe);
        return raw;
    }

    QString findWingetExe() {
        QString p = QStandardPaths::findExecutable("winget");
        if (!p.isEmpty()) return p;
        QString local = qEnvironmentVariable("LOCALAPPDATA") + "\\Microsoft\\WindowsApps\\winget.exe";
        if (QFileInfo::exists(local)) return local;
        return QString();
    }

    bool isLikelyWingetId(const QString& s) {
        if (s.isEmpty() || s.contains(' ')) return false;
        return s.contains('.') || s.contains('_') || s.startsWith("ARP\\") || s.startsWith("MSIX\\");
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
    QVector<AvailableUpdateItem> items;
    QStringList notes;

    // 1. Обновления Windows и драйверов (только если служба включена — иначе мгновенно пропускаем без зависания!)
    QString wuReason;
    if (isWuServiceAccessible(&wuReason)) {
        if (onProgress) onProgress(15, "Проверка обновлений Windows и драйверов (COM API)...");
        const QString psWu =
            "[Console]::OutputEncoding = [System.Text.Encoding]::UTF8; "
            "$OutputEncoding = [System.Text.Encoding]::UTF8; "
            "try { "
            "  $s = New-Object -ComObject Microsoft.Update.Session; "
            "  $srch = $s.CreateUpdateSearcher(); "
            "  $srch.Online = $true; "
            "  $res = $srch.Search('IsInstalled=0 and IsHidden=0'); "
            "  foreach ($u in $res.Updates) { "
            "    $t = if ($u.Type -eq 2) {'Драйвер'} else {'Компонент Windows'}; "
            "    $mb = [math]::Round($u.MaxDownloadSize / 1MB, 1); "
            "    Write-Output ('UPD|' + $t + '|' + $u.Title + '|' + $mb + ' МБ'); "
            "  } "
            "} catch { Write-Output ('ERR|' + $_.Exception.Message) }";
        int rc = 0;
        bool timedOut = false;
        QString wuOut = stripSpinners(runExeUtf8("powershell.exe",
            {"-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command", psWu},
            35000, &rc, &timedOut));
        if (timedOut) {
            notes << "Windows Update не ответил за 35 сек (проверьте интернет или службу wuauserv).";
        } else {
            for (const QString& raw : wuOut.split('\n', Qt::SkipEmptyParts)) {
                QString line = raw.trimmed();
                if (line.startsWith("UPD|")) {
                    QStringList parts = line.split('|');
                    if (parts.size() >= 4) {
                        items.append({parts[1], parts[2], parts[3], QString(), true});
                    }
                } else if (line.startsWith("ERR|")) {
                    notes << ("Windows Update: " + line.mid(4).left(140));
                }
            }
        }
    } else {
        notes << wuReason;
    }

    // 2. Обновления программ и компонентов через winget (напрямую, без зависания)
    if (onProgress) onProgress(60, "Проверка обновлений программ (winget)...");
    QString winget = findWingetExe();
    if (winget.isEmpty()) {
        notes << "Пакетный менеджер winget не найден (установите App Installer из Microsoft Store).";
    } else {
        int rc = 0;
        bool timedOut = false;
        QString wgOut = stripSpinners(runExeUtf8(winget, {
            "upgrade", "--accept-source-agreements", "--disable-interactivity"
        }, 40000, &rc, &timedOut));
        if (timedOut) {
            notes << "winget не ответил за 40 сек (возможно, медленный интернет или блокировка репозитория).";
        } else {
            bool inTable = false;
            for (const QString& raw : wgOut.split('\n')) {
                QString line = raw.trimmed();
                if (line.startsWith("---")) {
                    inTable = true;
                    continue;
                }
                if (!inTable || line.isEmpty()) continue;
                // Остановка на итоговой строке в конце таблицы
                if (line.contains("upgrades available", Qt::CaseInsensitive) ||
                    line.contains("доступн", Qt::CaseInsensitive) ||
                    line.contains("package(s) have version numbers", Qt::CaseInsensitive) ||
                    line.contains("пакет(ов) имеют номера", Qt::CaseInsensitive)) {
                    break;
                }
                QStringList cols = line.split(QRegularExpression("\\s{2,}"), Qt::SkipEmptyParts);
                if (cols.size() >= 4) {
                    // Находим индекс ID (winget ID обычно без пробелов и содержит точку)
                    int idIdx = 1;
                    if (!isLikelyWingetId(cols[1]) && cols.size() >= 5 && isLikelyWingetId(cols[2])) {
                        idIdx = 2;
                    }
                    QString title = (idIdx == 2) ? (cols[0] + " " + cols[1]) : cols[0];
                    QString id = cols[idIdx];
                    QString ver = (idIdx + 2 < cols.size()) ? (cols[idIdx + 1] + " → " + cols[idIdx + 2]) : cols.last();
                    if (isLikelyWingetId(id)) {
                        items.append({"Приложение", title, ver, id, true});
                    }
                }
            }
        }
    }

    if (noteOut) *noteOut = notes.join("  •  ");
    if (onProgress) onProgress(100, QString("Проверка завершена. Найдено обновлений: %1").arg(items.size()));
    return items;
}

UpdateInstallReport UpdatesManager::upgradeAllAutomatically(ProgressFn onProgress) {
    UpdateInstallReport rep;
    QStringList details;

    // 1. Установка обновлений Windows и драйверов (если служба доступна)
    QString wuReason;
    if (isWuServiceAccessible(&wuReason)) {
        if (onProgress) onProgress(15, "Поиск и загрузка обновлений Windows и драйверов...");
        const QString psInstallWu =
            "[Console]::OutputEncoding = [System.Text.Encoding]::UTF8; "
            "$OutputEncoding = [System.Text.Encoding]::UTF8; "
            "try { "
            "  $session = New-Object -ComObject Microsoft.Update.Session; "
            "  $searcher = $session.CreateUpdateSearcher(); "
            "  $searcher.Online = $true; "
            "  $result = $searcher.Search('IsInstalled=0 and IsHidden=0'); "
            "  if ($result.Updates.Count -eq 0) { Write-Output 'COUNT|0|0'; exit 0 } "
            "  $toInstall = New-Object -ComObject Microsoft.Update.UpdateColl; "
            "  foreach ($u in $result.Updates) { "
            "    if (-not $u.EulaAccepted) { $u.AcceptEula() | Out-Null } "
            "    $toInstall.Add($u) | Out-Null "
            "  } "
            "  $dl = $session.CreateUpdateDownloader(); $dl.Updates = $toInstall; $dl.Download() | Out-Null; "
            "  $downloaded = New-Object -ComObject Microsoft.Update.UpdateColl; "
            "  foreach ($u in $toInstall) { if ($u.IsDownloaded) { $downloaded.Add($u) | Out-Null } } "
            "  if ($downloaded.Count -eq 0) { Write-Output 'COUNT|0|0'; exit 0 } "
            "  $inst = $session.CreateUpdateInstaller(); $inst.Updates = $downloaded; $ir = $inst.Install(); "
            "  $reb = if ($ir.RebootRequired) { 1 } else { 0 }; "
            "  $okCnt = 0; $failCnt = 0; "
            "  for ($i = 0; $i -lt $downloaded.Count; $i++) { "
            "    if ($ir.GetUpdateResult($i).ResultCode -eq 2) { $okCnt++ } else { $failCnt++ } "
            "  } "
            "  Write-Output ('COUNT|' + $okCnt + '|' + $failCnt + '|' + $reb); "
            "} catch { Write-Output ('ERR|' + $_.Exception.Message) }";
        int rc = 0;
        bool timedOut = false;
        QString out = stripSpinners(runExeUtf8("powershell.exe",
            {"-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-Command", psInstallWu},
            240000, &rc, &timedOut));
        if (timedOut) {
            details << "Установка обновлений Windows превысила таймаут 4 мин.";
        } else {
            for (const QString& raw : out.split('\n', Qt::SkipEmptyParts)) {
                QString l = raw.trimmed();
                if (l.startsWith("COUNT|")) {
                    QStringList p = l.split('|');
                    if (p.size() >= 3) {
                        rep.windowsUpdated = p[1].toInt();
                        rep.failedOrSkipped += p[2].toInt();
                        if (p.size() >= 4 && p[3] == "1") rep.rebootRequired = true;
                    }
                } else if (l.startsWith("ERR|")) {
                    details << ("Windows Update: " + l.mid(4).left(140));
                }
            }
        }
    } else {
        details << wuReason;
    }

    // 2. Автоматическое обновление всех приложений через winget
    if (onProgress) onProgress(60, "Автоматическое обновление программ и компонентов (winget)...");
    QString winget = findWingetExe();
    if (winget.isEmpty()) {
        details << "winget не найден.";
    } else {
        int rc = 0;
        bool timedOut = false;
        QString wgOut = stripSpinners(runExeUtf8(winget, {
            "upgrade", "--all",
            "--accept-source-agreements",
            "--accept-package-agreements",
            "--silent",
            "--disable-interactivity"
        }, 240000, &rc, &timedOut));
        if (timedOut) {
            details << "winget upgrade превысил время ожидания.";
        } else {
            int okCnt = wgOut.count("Successfully installed", Qt::CaseInsensitive) +
                        wgOut.count("Успешно установлено", Qt::CaseInsensitive);
            int failCnt = wgOut.count("Installer failed", Qt::CaseInsensitive) +
                          wgOut.count("Не удалось", Qt::CaseInsensitive) +
                          wgOut.count("exit code", Qt::CaseInsensitive);
            rep.appsUpdated = okCnt;
            rep.failedOrSkipped += failCnt;
            if (wgOut.contains("restart", Qt::CaseInsensitive) || wgOut.contains("перезагруз", Qt::CaseInsensitive)) {
                rep.rebootRequired = true;
            }
            if (rc == 0 && okCnt == 0) {
                details << "Приложения уже обновлены до последних версий.";
            } else if (okCnt > 0) {
                details << QString("Обновлено программ: %1").arg(okCnt);
            } else if (rc != 0 && failCnt == 0) {
                // winget часто возвращает -1978335189 (нет обновлений) или -1978335188
                if (wgOut.contains("No installed package found", Qt::CaseInsensitive) ||
                    wgOut.contains("No available upgrade found", Qt::CaseInsensitive) ||
                    wgOut.contains("Доступных обновлений не найдено", Qt::CaseInsensitive)) {
                    details << "Все программы актуальны.";
                } else {
                    details << QString("winget завершился с кодом %1").arg(rc);
                }
            }
        }
    }

    if (isRebootPending()) rep.rebootRequired = true;

    QStringList sumParts;
    if (rep.windowsUpdated > 0) sumParts << QString("Обновлений Windows/драйверов установлено: %1").arg(rep.windowsUpdated);
    if (rep.appsUpdated > 0) sumParts << QString("Программ обновлено: %1").arg(rep.appsUpdated);
    if (rep.failedOrSkipped > 0) sumParts << QString("Пропущено/ошибок: %1").arg(rep.failedOrSkipped);
    sumParts.append(details);
    rep.summary = sumParts.isEmpty() ? "Система и программы актуальны." : sumParts.join("  •  ");
    rep.success = (rep.failedOrSkipped == 0 || rep.windowsUpdated > 0 || rep.appsUpdated > 0);
    if (onProgress) onProgress(100, rep.summary);
    return rep;
}

bool UpdatesManager::upgradeAllWinget(QString* outputOut) {
    UpdateInstallReport rep = upgradeAllAutomatically(nullptr);
    if (outputOut) *outputOut = rep.summary;
    return rep.success;
}

void UpdatesManager::openWindowsUpdateSettings() {
    QDesktopServices::openUrl(QUrl("ms-settings:windowsupdate"));
}
