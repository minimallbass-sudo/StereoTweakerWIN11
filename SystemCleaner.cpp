#include "SystemCleaner.h"
#include <windows.h>
#include <psapi.h>
#include <shellapi.h>
#include <QDir>
#include <QFileInfo>
#include <QDirIterator>

namespace {
    // NtSetSystemInformation для глубокой очистки ОЗУ (Standby List / Modified List / Working Sets)
    constexpr int kSystemMemoryListInformation = 80;
    constexpr ULONG kMemoryEmptyWorkingSets = 2;
    constexpr ULONG kMemoryFlushModifiedList = 3;
    constexpr ULONG kMemoryPurgeStandbyList = 4;
    constexpr ULONG kMemoryPurgeLowPriorityStandbyList = 5;

    using NtSetSystemInformation_t = LONG(NTAPI*)(INT, PVOID, ULONG);
    using DnsFlushResolverCache_t = BOOL(WINAPI*)();

    bool enablePrivilege(const wchar_t* privName) {
        HANDLE hToken = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken)) {
            return false;
        }
        TOKEN_PRIVILEGES tp{};
        LUID luid{};
        if (!LookupPrivilegeValueW(nullptr, privName, &luid)) {
            CloseHandle(hToken);
            return false;
        }
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        BOOL ok = AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(tp), nullptr, nullptr);
        DWORD err = GetLastError();
        CloseHandle(hToken);
        return ok && err == ERROR_SUCCESS;
    }

    qint64 calculateDirSize(const QString& dirPath, const QStringList& nameFilters = QStringList()) {
        if (dirPath.isEmpty()) return 0;
        QDir dir(dirPath);
        if (!dir.exists()) return 0;

        qint64 total = 0;
        QDirIterator it(dirPath,
                        nameFilters.isEmpty() ? QStringList{"*"} : nameFilters,
                        QDir::Files | QDir::Hidden | QDir::System | QDir::NoSymLinks,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            total += it.fileInfo().size();
        }
        return total;
    }

    qint64 cleanDirContents(const QString& dirPath, const QStringList& nameFilters = QStringList()) {
        if (dirPath.isEmpty()) return 0;
        QDir dir(dirPath);
        if (!dir.exists()) return 0;

        qint64 freed = 0;
        QDirIterator it(dirPath,
                        nameFilters.isEmpty() ? QStringList{"*"} : nameFilters,
                        QDir::Files | QDir::Hidden | QDir::System | QDir::NoSymLinks,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            QFileInfo fi = it.fileInfo();
            qint64 sz = fi.size();
            if (QFile::remove(fi.absoluteFilePath())) {
                freed += sz;
            }
        }

        if (nameFilters.isEmpty()) {
            QFileInfoList subDirs = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QFileInfo& sub : subDirs) {
                QDir(sub.absoluteFilePath()).removeRecursively();
            }
        }
        return freed;
    }

    qint64 calculateCategoryBytes(const CleanupCategory& c) {
        if (c.id == "recycle_bin") {
            SHQUERYRBINFO rbInfo{};
            rbInfo.cbSize = sizeof(rbInfo);
            if (SUCCEEDED(SHQueryRecycleBinW(nullptr, &rbInfo))) {
                return static_cast<qint64>(rbInfo.i64Size);
            }
            return 0;
        }
        if (c.id == "dns_cache") return 0;

        qint64 total = calculateDirSize(c.folderPath, c.nameFilters);
        for (const QString& extra : c.extraFolders) {
            total += calculateDirSize(extra, c.nameFilters);
        }
        return total;
    }

    QVector<CleanupCategory> buildCategoriesList() {
        QVector<CleanupCategory> cats;
        const QString localApp = qEnvironmentVariable("LOCALAPPDATA");
        const QString winDir = qEnvironmentVariable("SystemRoot", "C:\\Windows");

        cats.append({
            "user_temp", "Временные файлы пользователя (%TEMP%)",
            "Остаточные файлы установщиков, архиваторов и рабочих программ",
            QDir::tempPath(), {}, {}, 0, true
        });
        cats.append({
            "win_temp", "Системные временные файлы (Windows\\Temp)",
            "Временные файлы системных служб (нужны права администратора)",
            winDir + "/Temp", {}, {}, 0, true
        });
        cats.append({
            "thumb_cache", "Кэш эскизов и значков Проводника",
            "Старые миниатюры фото/видео и кэш значков (thumbcache_*.db, iconcache_*.db)",
            localApp + "/Microsoft/Windows/Explorer", {}, {"thumbcache_*.db", "iconcache_*.db"}, 0, true
        });
        cats.append({
            "dx_shaders", "Кэш шейдеров DirectX",
            "Кэш скомпилированных шейдеров игр и приложений (безопасно, пересоздаётся автоматически)",
            localApp + "/D3DSCache", {}, {}, 0, true
        });
        cats.append({
            "nvidia_shaders", "Кэш шейдеров NVIDIA (DXCache / GLCache)",
            "Старые кэшированные шейдеры драйвера NVIDIA — освобождает сотни МБ / ГБ",
            localApp + "/NVIDIA/DXCache", {localApp + "/NVIDIA/GLCache"}, {}, 0, false
        });
        cats.append({
            "amd_shaders", "Кэш шейдеров AMD (DxCache / GLCache)",
            "Старые кэшированные шейдеры драйвера AMD",
            localApp + "/AMD/DxCache", {localApp + "/AMD/GLCache"}, {}, 0, false
        });
        cats.append({
            "crash_dumps", "Дампы сбоев (CrashDumps и Minidump)",
            "Старые отладочные файлы падений программ и системы",
            localApp + "/CrashDumps", {winDir + "/Minidump"}, {}, 0, true
        });
        cats.append({
            "wer_reports", "Отчёты об ошибках Windows (WER)",
            "Архивы и очереди старых отчётов об ошибках в ProgramData",
            "C:/ProgramData/Microsoft/Windows/WER/ReportArchive",
            {"C:/ProgramData/Microsoft/Windows/WER/ReportQueue"}, {}, 0, true
        });
        cats.append({
            "browser_cache", "Кэш браузеров (Edge, Chrome, Яндекс)",
            "Только временный кэш страниц (пароли, история и вкладки НЕ затрагиваются)",
            localApp + "/Google/Chrome/User Data/Default/Cache/Cache_Data",
            {
                localApp + "/Microsoft/Edge/User Data/Default/Cache/Cache_Data",
                localApp + "/Yandex/YandexBrowser/User Data/Default/Cache/Cache_Data"
            }, {}, 0, false
        });
        cats.append({
            "wu_cache", "Кэш загруженных обновлений Windows",
            "Старые установочные пакеты Центра обновления Windows (SoftwareDistribution\\Download)",
            winDir + "/SoftwareDistribution/Download", {}, {}, 0, false
        });
        cats.append({
            "delivery_opt", "Кэш оптимизации доставки Windows",
            "Временные фрагменты обновлений для раздачи в локальной сети",
            winDir + "/ServiceProfiles/NetworkService/AppData/Local/Microsoft/Windows/DeliveryOptimization/Cache",
            {}, {}, 0, false
        });
        cats.append({
            "cbs_logs", "Старые системные логи CBS / DISM",
            "Крупные журналы проверок и обновлений в Windows\\Logs\\CBS",
            winDir + "/Logs/CBS", {}, {"*.log", "*.cab"}, 0, false
        });
        cats.append({
            "prefetch", "Кэш предзагрузки (Windows\\Prefetch)",
            "Старые файлы ускорения запуска программ (пересоздаются системой)",
            winDir + "/Prefetch", {}, {"*.pf"}, 0, false
        });
        cats.append({
            "recycle_bin", "Корзина Windows",
            "Полная очистка удалённых файлов из Корзины на всех дисках",
            "RECYCLE_BIN", {}, {}, 0, false
        });
        cats.append({
            "dns_cache", "Кэш DNS Windows",
            "Сбрасывает устаревшие записи DNS (ускоряет обновление сайтов и исправляет сбои сети)",
            "DNS_CACHE", {}, {}, 0, true
        });
        return cats;
    }
}

MemoryStatusSnapshot SystemCleaner::getMemorySnapshot() {
    MemoryStatusSnapshot snap;
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) {
        snap.usagePercent = static_cast<int>(mem.dwMemoryLoad);
        const double gbDiv = 1024.0 * 1024.0 * 1024.0;
        snap.totalGb = static_cast<double>(mem.ullTotalPhys) / gbDiv;
        snap.freeGb = static_cast<double>(mem.ullAvailPhys) / gbDiv;
        snap.usedGb = snap.totalGb - snap.freeGb;
    }
    return snap;
}

QString SystemCleaner::formatBytes(qint64 bytes) {
    if (bytes <= 0) return "0 МБ";
    double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mb < 1024.0) {
        return QString("%1 МБ").arg(mb, 0, 'f', 1);
    }
    return QString("%1 ГБ").arg(mb / 1024.0, 0, 'f', 2);
}

bool SystemCleaner::flushDnsCache() {
    HMODULE hDns = LoadLibraryW(L"dnsapi.dll");
    if (!hDns) return false;
    auto fn = reinterpret_cast<DnsFlushResolverCache_t>(GetProcAddress(hDns, "DnsFlushResolverCache"));
    bool ok = fn ? (fn() == TRUE) : false;
    FreeLibrary(hDns);
    return ok;
}

int SystemCleaner::purgeStandbyAndWorkingSets(bool deepPurge, int* trimmedProcessesOut, ProgressFn onProgress) {
    int trimmedCount = 0;
    DWORD selfPid = GetCurrentProcessId();

    if (onProgress) onProgress(10, "Запрос системных привилегий очистки ОЗУ...");
    enablePrivilege(L"SeIncreaseQuotaPrivilege");
    bool hasProfilePriv = enablePrivilege(L"SeProfileSingleProcessPrivilege");

    if (onProgress) onProgress(25, "Сжатие рабочих наборов процессов...");
    DWORD pids[4096];
    DWORD needed = 0;
    if (EnumProcesses(pids, sizeof(pids), &needed)) {
        DWORD count = needed / sizeof(DWORD);
        for (DWORD i = 0; i < count; ++i) {
            DWORD pid = pids[i];
            if (pid == 0 || pid == selfPid) continue;
            HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_QUOTA, FALSE, pid);
            if (hProc) {
                if (EmptyWorkingSet(hProc)) {
                    trimmedCount++;
                }
                CloseHandle(hProc);
            }
            if (onProgress && (i % 20 == 0) && count > 0) {
                int pct = 25 + static_cast<int>((i * 40) / count);
                onProgress(pct, QString("Сжатие рабочих наборов (%1/%2)...").arg(i).arg(count));
            }
        }
    }

    int ntCommandsOk = 0;
    if (hasProfilePriv && deepPurge) {
        HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
        auto pNtSetSystemInfo = hNtdll
            ? reinterpret_cast<NtSetSystemInformation_t>(GetProcAddress(hNtdll, "NtSetSystemInformation"))
            : nullptr;
        if (pNtSetSystemInfo) {
            auto runCmd = [&](ULONG cmd, int pct, const QString& label) {
                if (onProgress) onProgress(pct, label);
                ULONG command = cmd;
                if (pNtSetSystemInfo(kSystemMemoryListInformation, &command, sizeof(command)) == 0) {
                    ntCommandsOk++;
                }
            };
            runCmd(kMemoryEmptyWorkingSets, 70, "Очистка Working Sets (ядро NT)...");
            runCmd(kMemoryFlushModifiedList, 78, "Сброс Modified Page List...");
            runCmd(kMemoryPurgeLowPriorityStandbyList, 86, "Очистка низкоприоритетного Standby List...");
            runCmd(kMemoryPurgeStandbyList, 93, "Полная очистка кэша Standby List...");
        }
    }

    if (trimmedProcessesOut) *trimmedProcessesOut = trimmedCount;
    return ntCommandsOk;
}

QVector<CleanupCategory> SystemCleaner::scanCleanupCategories(ProgressFn onProgress) {
    QVector<CleanupCategory> cats = buildCategoriesList();
    int total = cats.size();
    for (int i = 0; i < total; ++i) {
        if (onProgress) {
            int pct = (total > 0) ? ((i * 100) / total) : 100;
            onProgress(pct, QString("Сканирование: %1 (%2/%3)").arg(cats[i].title).arg(i + 1).arg(total));
        }
        cats[i].bytesSize = calculateCategoryBytes(cats[i]);
    }
    if (onProgress) onProgress(100, "Сканирование завершено.");
    return cats;
}

qint64 SystemCleaner::runCleanup(const QVector<CleanupCategory>& categories,
                                 const QVector<bool>& checkedFlags,
                                 ProgressFn onProgress) {
    qint64 totalFreed = 0;
    int selectedTotal = 0;
    for (int i = 0; i < categories.size() && i < checkedFlags.size(); ++i) {
        if (checkedFlags[i]) selectedTotal++;
    }
    int done = 0;

    for (int i = 0; i < categories.size() && i < checkedFlags.size(); ++i) {
        if (!checkedFlags[i]) continue;
        const auto& c = categories[i];
        done++;
        if (onProgress) {
            int pct = (selectedTotal > 0) ? ((done - 1) * 100) / selectedTotal : 100;
            onProgress(pct, QString("Очистка: %1 (%2/%3)...").arg(c.title).arg(done).arg(selectedTotal));
        }

        if (c.id == "recycle_bin") {
            HRESULT hr = SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
            if (hr == S_OK) {
                totalFreed += c.bytesSize;
            }
        } else if (c.id == "dns_cache") {
            flushDnsCache();
        } else {
            totalFreed += cleanDirContents(c.folderPath, c.nameFilters);
            for (const QString& extra : c.extraFolders) {
                totalFreed += cleanDirContents(extra, c.nameFilters);
            }
        }
    }

    if (onProgress) onProgress(100, QString("Очистка завершена: освобождено %1").arg(formatBytes(totalFreed)));
    return totalFreed;
}

QString SystemCleaner::runPcBoost(qint64* tempFreedOut, int* trimmedProcessesOut, ProgressFn onProgress) {
    MemoryStatusSnapshot before = getMemorySnapshot();

    int trimmedCount = 0;
    int ntOk = purgeStandbyAndWorkingSets(true, &trimmedCount, onProgress);

    if (onProgress) onProgress(95, "Очистка %TEMP% и кэша DNS...");
    qint64 freedTemp = cleanDirContents(QDir::tempPath());
    flushDnsCache();

    MemoryStatusSnapshot after = getMemorySnapshot();
    double freedGb = qMax(0.0, after.freeGb - before.freeGb);

    if (tempFreedOut) *tempFreedOut = freedTemp;
    if (trimmedProcessesOut) *trimmedProcessesOut = trimmedCount;
    if (onProgress) onProgress(100, "Оптимизация ОЗУ завершена.");

    return QString("ОЗУ: %1% → %2% (освобождено %3 ГБ, оптимизировано процессов: %4%5, %TEMP%: %6)")
        .arg(before.usagePercent)
        .arg(after.usagePercent)
        .arg(freedGb, 0, 'f', 2)
        .arg(trimmedCount)
        .arg(ntOk > 0 ? QString(", Standby/Modified очищено (%1/4)").arg(ntOk) : QString())
        .arg(formatBytes(freedTemp));
}
