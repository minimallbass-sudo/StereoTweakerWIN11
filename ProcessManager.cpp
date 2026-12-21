#include "ProcessManager.h"
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <dxgi1_4.h>
#include <QHash>
#include <QFileInfo>
#include <QFileIconProvider>
#include <QProcess>
#include <QDir>
#include <QStyle>
#include <QApplication>

namespace {
    struct ProcTimeSample {
        quint64 procTotal = 0;
    };

    quint64 fileTimeToU64(const FILETIME& ft) {
        return (static_cast<quint64>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    }

    QString priorityClassToRu(DWORD cls) {
        switch (cls) {
        case IDLE_PRIORITY_CLASS: return "Низкий";
        case BELOW_NORMAL_PRIORITY_CLASS: return "Ниже среднего";
        case NORMAL_PRIORITY_CLASS: return "Обычный";
        case ABOVE_NORMAL_PRIORITY_CLASS: return "Выше среднего";
        case HIGH_PRIORITY_CLASS: return "Высокий";
        case REALTIME_PRIORITY_CLASS: return "Реалтайм";
        default: return "—";
        }
    }

    QHash<quint32, ProcTimeSample> g_prevProcTimes;
    quint64 g_prevSysIdle = 0;
    quint64 g_prevSysKernel = 0;
    quint64 g_prevSysUser = 0;
    bool g_hasPrevSys = false;
    QString g_cachedCpuName;
    QString g_cachedGpuName;
    int g_cpuCores = 0;
}

QString ProcessManager::cpuBrandName() {
    if (!g_cachedCpuName.isEmpty()) return g_cachedCpuName;
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        wchar_t buf[256]{};
        DWORD sz = sizeof(buf);
        if (RegQueryValueExW(hKey, L"ProcessorNameString", nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &sz) == ERROR_SUCCESS) {
            g_cachedCpuName = QString::fromWCharArray(buf).simplified();
        }
        RegCloseKey(hKey);
    }
    if (g_cachedCpuName.isEmpty()) g_cachedCpuName = "CPU";
    return g_cachedCpuName;
}

QString ProcessManager::gpuBrandName() {
    if (!g_cachedGpuName.isEmpty()) return g_cachedGpuName;
    IDXGIFactory4* factory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(&factory))) && factory) {
        SIZE_T bestDedicated = 0;
        for (UINT idx = 0; ; ++idx) {
            IDXGIAdapter1* ad = nullptr;
            if (factory->EnumAdapters1(idx, &ad) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(ad->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                if (desc.DedicatedVideoMemory >= bestDedicated) {
                    bestDedicated = desc.DedicatedVideoMemory;
                    g_cachedGpuName = QString::fromWCharArray(desc.Description).simplified();
                }
            }
            ad->Release();
        }
        factory->Release();
    }
    if (g_cachedGpuName.isEmpty()) g_cachedGpuName = "GPU";
    return g_cachedGpuName;
}

QVector<RunningProcessInfo> ProcessManager::sampleProcesses(SystemLoadSnapshot* systemLoadOut) {
    if (g_cpuCores <= 0) {
        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        g_cpuCores = qMax(1, static_cast<int>(si.dwNumberOfProcessors));
    }

    FILETIME ftIdle{}, ftKernel{}, ftUser{};
    quint64 curSysIdle = 0, curSysKernel = 0, curSysUser = 0;
    double sysDeltaTotal = 0.0;
    double sysCpuPct = 0.0;

    if (GetSystemTimes(&ftIdle, &ftKernel, &ftUser)) {
        curSysIdle = fileTimeToU64(ftIdle);
        curSysKernel = fileTimeToU64(ftKernel);
        curSysUser = fileTimeToU64(ftUser);
        if (g_hasPrevSys) {
            quint64 dIdle = curSysIdle - g_prevSysIdle;
            quint64 dKernel = curSysKernel - g_prevSysKernel;
            quint64 dUser = curSysUser - g_prevSysUser;
            quint64 dTotal = dKernel + dUser;
            if (dTotal > 0) {
                sysDeltaTotal = static_cast<double>(dTotal);
                double busy = static_cast<double>(dTotal > dIdle ? dTotal - dIdle : 0);
                sysCpuPct = qBound(0.0, (busy * 100.0) / sysDeltaTotal, 100.0);
            }
        }
        g_prevSysIdle = curSysIdle;
        g_prevSysKernel = curSysKernel;
        g_prevSysUser = curSysUser;
        g_hasPrevSys = true;
    }

    QVector<RunningProcessInfo> result;
    QHash<quint32, ProcTimeSample> nextTimes;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                if (pe.th32ProcessID == 0) continue; // System Idle Process
                RunningProcessInfo info;
                info.pid = pe.th32ProcessID;
                info.name = QString::fromWCharArray(pe.szExeFile);
                info.threads = pe.cntThreads;

                HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_VM_READ, FALSE, pe.th32ProcessID);
                if (!hProc) {
                    hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                }

                if (hProc) {
                    wchar_t pathBuf[1024]{};
                    DWORD pathLen = 1024;
                    if (QueryFullProcessImageNameW(hProc, 0, pathBuf, &pathLen)) {
                        info.exePath = QString::fromWCharArray(pathBuf, static_cast<int>(pathLen));
                    }

                    PROCESS_MEMORY_COUNTERS_EX pmc{};
                    pmc.cb = sizeof(pmc);
                    if (GetProcessMemoryInfo(hProc, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
                        info.workingSetBytes = static_cast<qint64>(pmc.WorkingSetSize);
                        info.privateBytes = static_cast<qint64>(pmc.PrivateUsage);
                    }

                    FILETIME ct{}, et{}, kt{}, ut{};
                    if (GetProcessTimes(hProc, &ct, &et, &kt, &ut)) {
                        quint64 total = fileTimeToU64(kt) + fileTimeToU64(ut);
                        nextTimes[info.pid] = {total};
                        if (sysDeltaTotal > 0.0 && g_prevProcTimes.contains(info.pid)) {
                            quint64 prev = g_prevProcTimes.value(info.pid).procTotal;
                            if (total >= prev) {
                                double pct = ((static_cast<double>(total - prev)) * 100.0) / sysDeltaTotal;
                                info.cpuPercent = qBound(0.0, pct, 100.0);
                            }
                        }
                    }

                    DWORD prio = GetPriorityClass(hProc);
                    info.priorityLabel = priorityClassToRu(prio);
                    CloseHandle(hProc);
                }

                result.append(info);
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    g_prevProcTimes = std::move(nextTimes);

    if (systemLoadOut) {
        systemLoadOut->cpuPercent = sysCpuPct;
        systemLoadOut->cpuName = cpuBrandName();
        systemLoadOut->gpuName = gpuBrandName();
        systemLoadOut->processCount = result.size();
        MEMORYSTATUSEX mem{};
        mem.dwLength = sizeof(mem);
        if (GlobalMemoryStatusEx(&mem)) {
            const double gbDiv = 1024.0 * 1024.0 * 1024.0;
            systemLoadOut->ramPercent = static_cast<int>(mem.dwMemoryLoad);
            systemLoadOut->ramTotalGb = static_cast<double>(mem.ullTotalPhys) / gbDiv;
            systemLoadOut->ramUsedGb = systemLoadOut->ramTotalGb - (static_cast<double>(mem.ullAvailPhys) / gbDiv);
        }

        // Читаем загрузку видеопамяти (VRAM) через DXGI 1.4 (NVIDIA / AMD / Intel)
        IDXGIFactory4* factory = nullptr;
        if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(&factory))) && factory) {
            IDXGIAdapter1* bestAdapter = nullptr;
            SIZE_T bestDedicated = 0;
            for (UINT idx = 0; ; ++idx) {
                IDXGIAdapter1* ad = nullptr;
                if (factory->EnumAdapters1(idx, &ad) == DXGI_ERROR_NOT_FOUND) break;
                DXGI_ADAPTER_DESC1 desc{};
                if (SUCCEEDED(ad->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                    if (desc.DedicatedVideoMemory > bestDedicated) {
                        if (bestAdapter) bestAdapter->Release();
                        bestAdapter = ad;
                        bestDedicated = desc.DedicatedVideoMemory;
                        continue;
                    }
                }
                ad->Release();
            }
            if (bestAdapter) {
                IDXGIAdapter3* ad3 = nullptr;
                if (SUCCEEDED(bestAdapter->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&ad3))) && ad3) {
                    DXGI_QUERY_VIDEO_MEMORY_INFO vmi{};
                    if (SUCCEEDED(ad3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vmi))) {
                        const double gbDiv = 1024.0 * 1024.0 * 1024.0;
                        double total = static_cast<double>(bestDedicated > 0 ? bestDedicated : vmi.Budget);
                        double used = static_cast<double>(vmi.CurrentUsage);
                        if (total > 0.0) {
                            systemLoadOut->vramUsedGb = used / gbDiv;
                            systemLoadOut->vramTotalGb = total / gbDiv;
                            systemLoadOut->vramPercent = qBound(0, static_cast<int>((used * 100.0) / total), 100);
                        }
                    }
                    ad3->Release();
                }
                bestAdapter->Release();
            }
            factory->Release();
        }
    }

    return result;
}

ProcessSafetyReport ProcessManager::analyzeProcess(const RunningProcessInfo& proc) {
    const QString nameLow = proc.name.toLower();
    const QString pathLow = QDir::toNativeSeparators(proc.exePath).toLower();

    // Подозрительные пути запуска: Temp / Downloads / Public (высокий риск для скрытых майнеров/троянов)
    if (!pathLow.isEmpty() &&
        (pathLow.contains("\\appdata\\local\\temp\\") || pathLow.contains("\\windows\\temp\\") ||
         pathLow.contains("\\users\\public\\") || pathLow.contains("\\$recycle.bin\\"))) {
        return {ProcessSafetyLevel::Suspicious, "Проверить!", "Запущен из временной или общедоступной папки — рекомендуется проверить файл."};
    }

    // Системные и критические процессы Windows
    static const QStringList kCoreNames = {
        "system", "registry", "smss.exe", "csrss.exe", "wininit.exe", "services.exe",
        "lsass.exe", "svchost.exe", "winlogon.exe", "dwm.exe", "explorer.exe",
        "fontdrvhost.exe", "sihost.exe", "taskhostw.exe", "ctfmon.exe",
        "searchhost.exe", "startmenuexperiencehost.exe", "shellexperiencehost.exe",
        "runtimebroker.exe", "msmpeng.exe", "securityhealthservice.exe", "audiodg.exe",
        "spoolsv.exe", "wmiprvse.exe", "tiworker.exe", "trustedinstaller.exe"
    };
    if (kCoreNames.contains(nameLow) || pathLow.startsWith("c:\\windows\\system32\\") ||
        pathLow.startsWith("c:\\windows\\syswow64\\") || pathLow.startsWith("c:\\windows\\winsxs\\")) {
        // Если системное имя запущено НЕ из папки Windows — это тревожный сигнал!
        if (kCoreNames.contains(nameLow) && !pathLow.isEmpty() && !pathLow.startsWith("c:\\windows\\")) {
            return {ProcessSafetyLevel::Suspicious, "Подмена!", "Имя системного процесса запущено вне папки C:\\Windows."};
        }
        return {ProcessSafetyLevel::SystemSafe, "Системный", "Штатный системный процесс Windows — безопасен."};
    }

    // Повышенная нагрузка CPU (>25%) или ОЗУ (>1.5 ГБ)
    const double mb = static_cast<double>(proc.workingSetBytes) / (1024.0 * 1024.0);
    if (proc.cpuPercent >= 25.0 || mb >= 1536.0) {
        return {ProcessSafetyLevel::HighLoadOrIdle, "Нагрузка",
                QString("Высокое потребление ресурсов (CPU %1%, ОЗУ %2 МБ).").arg(proc.cpuPercent, 0, 'f', 1).arg(mb, 0, 'f', 0)};
    }

    return {ProcessSafetyLevel::NormalApp, "Безопасен", "Обычное пользовательское приложение."};
}

QIcon ProcessManager::iconForProcess(const RunningProcessInfo& proc) {
    static QFileIconProvider provider;
    static QHash<QString, QIcon> iconCache;
    if (!proc.exePath.isEmpty()) {
        auto it = iconCache.constFind(proc.exePath);
        if (it != iconCache.constEnd()) return it.value();
        if (QFileInfo::exists(proc.exePath)) {
            QIcon ic = provider.icon(QFileInfo(proc.exePath));
            iconCache.insert(proc.exePath, ic);
            return ic;
        }
    }
    return qApp ? qApp->style()->standardIcon(QStyle::SP_ComputerIcon) : QIcon();
}

bool ProcessManager::terminateProcess(quint32 pid, QString* errorOut) {
    if (pid == GetCurrentProcessId()) {
        if (errorOut) *errorOut = "Нельзя завершить сам процесс StereoTweaker.";
        return false;
    }
    HANDLE hProc = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!hProc) {
        if (errorOut) *errorOut = QString("Нет доступа к процессу (код %1). Запустите от имени администратора.").arg(GetLastError());
        return false;
    }
    BOOL ok = TerminateProcess(hProc, 1);
    DWORD err = GetLastError();
    CloseHandle(hProc);
    if (!ok && errorOut) {
        *errorOut = QString("Не удалось завершить процесс (код %1).").arg(err);
    }
    return ok == TRUE;
}

bool ProcessManager::trimProcessMemory(quint32 pid, QString* errorOut) {
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_QUOTA, FALSE, pid);
    if (!hProc) {
        if (errorOut) *errorOut = QString("Нет доступа к памяти процесса (код %1).").arg(GetLastError());
        return false;
    }
    BOOL ok = EmptyWorkingSet(hProc);
    DWORD err = GetLastError();
    CloseHandle(hProc);
    if (!ok && errorOut) {
        *errorOut = QString("Не удалось сбросить ОЗУ процесса (код %1).").arg(err);
    }
    return ok == TRUE;
}

bool ProcessManager::setProcessPriority(quint32 pid, int level, QString* errorOut) {
    DWORD cls = NORMAL_PRIORITY_CLASS;
    switch (level) {
    case 0: cls = IDLE_PRIORITY_CLASS; break;
    case 1: cls = BELOW_NORMAL_PRIORITY_CLASS; break;
    case 2: cls = NORMAL_PRIORITY_CLASS; break;
    case 3: cls = ABOVE_NORMAL_PRIORITY_CLASS; break;
    case 4: cls = HIGH_PRIORITY_CLASS; break;
    default: break;
    }
    HANDLE hProc = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if (!hProc) {
        if (errorOut) *errorOut = QString("Нет доступа для смены приоритета (код %1).").arg(GetLastError());
        return false;
    }
    BOOL ok = SetPriorityClass(hProc, cls);
    DWORD err = GetLastError();
    CloseHandle(hProc);
    if (!ok && errorOut) {
        *errorOut = QString("Ошибка смены приоритета (код %1).").arg(err);
    }
    return ok == TRUE;
}

void ProcessManager::openFileLocation(const QString& exePath) {
    if (exePath.isEmpty() || !QFileInfo::exists(exePath)) return;
    QString native = QDir::toNativeSeparators(exePath);
    QProcess::startDetached("explorer.exe", {"/select,", native});
}
