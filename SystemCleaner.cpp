#include "SystemCleaner.h"
#include <windows.h>
#include <winsvc.h>
#include <objbase.h>
#include <psapi.h>
#include <shellapi.h>
#include <QDir>
#include <QFileInfo>
#include <QDirIterator>
#include <QPixmap>
#include <QPainter>
#include <QPainterPath>
#include <QLinearGradient>
#include <QtMath>
#include <algorithm>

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

    struct ScopedComInit {
        bool initialized = false;
        ScopedComInit() {
            HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            initialized = (hr == S_OK || hr == S_FALSE);
        }
        ~ScopedComInit() {
            if (initialized) CoUninitialize();
        }
    };

    struct ScopedServiceStop {
        QString svcName;
        bool wasRunning = false;

        explicit ScopedServiceStop(const QString& name) : svcName(name) {
            SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
            if (!scm) return;
            SC_HANDLE svc = OpenServiceW(scm, name.toStdWString().c_str(), SERVICE_QUERY_STATUS | SERVICE_STOP);
            if (svc) {
                SERVICE_STATUS_PROCESS ssp{};
                DWORD needed = 0;
                if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed) &&
                    ssp.dwCurrentState == SERVICE_RUNNING) {
                    wasRunning = true;
                    SERVICE_STATUS st{};
                    if (ControlService(svc, SERVICE_CONTROL_STOP, &st)) {
                        for (int t = 0; t < 25; ++t) {
                            Sleep(150);
                            if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&ssp), sizeof(ssp), &needed) &&
                                ssp.dwCurrentState == SERVICE_STOPPED) break;
                        }
                    }
                }
                CloseServiceHandle(svc);
            }
            CloseServiceHandle(scm);
        }

        ~ScopedServiceStop() {
            if (!wasRunning) return;
            SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
            if (!scm) return;
            SC_HANDLE svc = OpenServiceW(scm, svcName.toStdWString().c_str(), SERVICE_START);
            if (svc) {
                StartServiceW(svc, 0, nullptr);
                CloseServiceHandle(svc);
            }
            CloseServiceHandle(scm);
        }
    };

    std::wstring toLongWinPath(const QString& path) {
        QString nat = QDir::toNativeSeparators(path);
        if (nat.startsWith("\\\\?\\") || nat.startsWith("\\\\")) return nat.toStdWString();
        return (QString("\\\\?\\") + nat).toStdWString();
    }

    qint64 cleanDirContents(const QString& dirPath,
                            const QStringList& nameFilters = QStringList(),
                            int* lockedFilesOut = nullptr,
                            qint64* lockedBytesOut = nullptr,
                            bool scheduleRebootOnLock = true) {
        if (dirPath.isEmpty()) return 0;
        QDir dir(dirPath);
        if (!dir.exists()) return 0;

        qint64 freed = 0;
        QStringList allDirs;

        // 1. Удаляем все файлы (с поддержкой длинных путей >260 и снятием атрибутов ReadOnly/Hidden/System)
        QDirIterator it(dirPath,
                        nameFilters.isEmpty() ? QStringList{"*"} : nameFilters,
                        QDir::Files | QDir::Hidden | QDir::System | QDir::NoSymLinks,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            QFileInfo fi = it.fileInfo();
            const QString absPath = fi.absoluteFilePath();
            const qint64 sz = fi.size();
            const std::wstring wpath = toLongWinPath(absPath);
            DWORD attrs = GetFileAttributesW(wpath.c_str());
            if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) {
                SetFileAttributesW(wpath.c_str(), FILE_ATTRIBUTE_NORMAL);
            }
            if (DeleteFileW(wpath.c_str()) || QFile::remove(absPath)) {
                freed += sz;
            } else {
                // Файл занят запущенным процессом — планируем удаление при следующей перезагрузке Windows
                if (scheduleRebootOnLock) {
                    const std::wstring stdPath = QDir::toNativeSeparators(absPath).toStdWString();
                    MoveFileExW(stdPath.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
                }
                if (lockedFilesOut) (*lockedFilesOut)++;
                if (lockedBytesOut) (*lockedBytesOut) += sz;
            }
        }

        // 2. Удаляем опустевшие подпапки снизу вверх (от самых глубоких к верхним)
        if (nameFilters.isEmpty()) {
            QDirIterator dit(dirPath, QDir::Dirs | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                             QDirIterator::Subdirectories);
            while (dit.hasNext()) {
                allDirs.append(dit.next());
            }
            std::sort(allDirs.begin(), allDirs.end(), [](const QString& a, const QString& b) {
                return a.size() > b.size();
            });
            for (const QString& sub : allDirs) {
                const std::wstring wsub = toLongWinPath(sub);
                SetFileAttributesW(wsub.c_str(), FILE_ATTRIBUTE_NORMAL);
                RemoveDirectoryW(wsub.c_str());
            }
        }
        return freed;
    }

    qint64 calculateCategoryBytes(const CleanupCategory& c) {
        if (c.id == "recycle_bin") {
            return SystemCleaner::getRecycleBinInfo().bytes;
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
        const QString userProf = qEnvironmentVariable("USERPROFILE");
        const QString localLow = userProf + "/AppData/LocalLow";
        const QString winDir = qEnvironmentVariable("SystemRoot", "C:\\Windows");

        cats.append({
            "recycle_bin", "🗑 Корзина Windows",
            "Полная очистка удалённых файлов из Корзины на всех дисках",
            "RECYCLE_BIN", {}, {}, 0, true
        });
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
            localApp + "/NVIDIA/DXCache",
            {
                localApp + "/NVIDIA/GLCache",
                localLow + "/NVIDIA/PerDriverVersion/DXCache",
                localLow + "/NVIDIA/PerDriverVersion/GLCache"
            }, {}, 0, false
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
                localApp + "/Google/Chrome/User Data/Default/Code Cache",
                localApp + "/Google/Chrome/User Data/Default/GPUCache",
                localApp + "/Microsoft/Edge/User Data/Default/Cache/Cache_Data",
                localApp + "/Microsoft/Edge/User Data/Default/Code Cache",
                localApp + "/Microsoft/Edge/User Data/Default/GPUCache",
                localApp + "/Yandex/YandexBrowser/User Data/Default/Cache/Cache_Data",
                localApp + "/Yandex/YandexBrowser/User Data/Default/Code Cache"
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
    if (bytes < 1024LL * 1024LL) {
        double kb = static_cast<double>(bytes) / 1024.0;
        return QString("%1 КБ").arg(kb, 0, 'f', kb < 10.0 ? 1 : 0);
    }
    double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mb < 1024.0) {
        return QString("%1 МБ").arg(mb, 0, 'f', 1);
    }
    return QString("%1 ГБ").arg(mb / 1024.0, 0, 'f', 2);
}

RecycleBinInfo SystemCleaner::getRecycleBinInfo() {
    ScopedComInit com;
    RecycleBinInfo total;
    wchar_t buf[512] = {};
    DWORD len = GetLogicalDriveStringsW(511, buf);
    bool anyQueried = false;
    if (len > 0 && len < 512) {
        for (const wchar_t* p = buf; *p; p += wcslen(p) + 1) {
            UINT dtype = GetDriveTypeW(p);
            if (dtype != DRIVE_FIXED && dtype != DRIVE_REMOVABLE) continue;
            SHQUERYRBINFO rb{};
            rb.cbSize = sizeof(rb);
            if (SUCCEEDED(SHQueryRecycleBinW(p, &rb))) {
                total.bytes += static_cast<qint64>(rb.i64Size);
                total.itemCount += static_cast<qint64>(rb.i64NumItems);
                anyQueried = true;
            }
        }
    }
    if (!anyQueried) {
        SHQUERYRBINFO rb{};
        rb.cbSize = sizeof(rb);
        if (SUCCEEDED(SHQueryRecycleBinW(nullptr, &rb))) {
            total.bytes = static_cast<qint64>(rb.i64Size);
            total.itemCount = static_cast<qint64>(rb.i64NumItems);
        }
    }
    return total;
}

bool SystemCleaner::emptyRecycleBin(qint64* freedBytesOut) {
    ScopedComInit com;
    RecycleBinInfo before = getRecycleBinInfo();
    const DWORD flags = SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND;

    bool anyOk = false;
    // Сначала пробуем глобальную очистку всех корзин
    HRESULT hrAll = SHEmptyRecycleBinW(nullptr, nullptr, flags);
    if (hrAll == S_OK || hrAll == E_UNEXPECTED) {
        anyOk = true;
    }

    // Дополнительно проходим по каждому локальному диску, если что-то осталось
    RecycleBinInfo mid = getRecycleBinInfo();
    if (mid.bytes > 0 || mid.itemCount > 0) {
        wchar_t buf[512] = {};
        DWORD len = GetLogicalDriveStringsW(511, buf);
        if (len > 0 && len < 512) {
            for (const wchar_t* p = buf; *p; p += wcslen(p) + 1) {
                UINT dtype = GetDriveTypeW(p);
                if (dtype != DRIVE_FIXED && dtype != DRIVE_REMOVABLE) continue;
                SHQUERYRBINFO rb{};
                rb.cbSize = sizeof(rb);
                if (SUCCEEDED(SHQueryRecycleBinW(p, &rb)) && (rb.i64Size > 0 || rb.i64NumItems > 0)) {
                    HRESULT hr = SHEmptyRecycleBinW(nullptr, p, flags);
                    if (hr == S_OK) anyOk = true;
                }
            }
        }
    }

    RecycleBinInfo after = getRecycleBinInfo();
    qint64 freed = qMax<qint64>(0, before.bytes - after.bytes);
    if (freedBytesOut) *freedBytesOut = freed;
    return anyOk || (after.bytes == 0 && after.itemCount == 0);
}

void SystemCleaner::openRecycleBinFolder() {
    ShellExecuteW(nullptr, L"open", L"explorer.exe", L"shell:RecycleBinFolder", nullptr, SW_SHOWNORMAL);
}

QIcon SystemCleaner::createRecycleBinTrayIcon(qint64 bytes, qint64 itemCount) {
    // Суперсэмплированная 128x128 иконка корзины с визуальным уровнем заполнения и цветом
    const int sz = 128;
    QPixmap pm(sz, sz);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool isEmpty = (bytes <= 0 && itemCount <= 0);
    // Уровень заполнения 0..1 (шкала: до 50 МБ -> ~28%, 500 МБ -> ~58%, 2 ГБ -> ~82%, 5+ ГБ -> 100%)
    double fillRatio = 0.0;
    if (!isEmpty) {
        if (bytes <= 0) {
            fillRatio = 0.22; // есть пустые файлы/папки
        } else {
            const double mb = double(bytes) / (1024.0 * 1024.0);
            fillRatio = qBound(0.18, std::log10(mb + 1.5) / 3.7, 1.0);
        }
    }

    QColor fillCol("#60CDFF"); // пустая / мало — голубой
    QColor rimCol("#9FD8FF");
    if (isEmpty) {
        fillCol = QColor("#6CCB5F");
        rimCol = QColor("#A6E89B");
    } else if (fillRatio >= 0.78) {
        fillCol = QColor("#FF5F6D"); // переполнена — кораллово-красный
        rimCol = QColor("#FF99A4");
    } else if (fillRatio >= 0.48) {
        fillCol = QColor("#FFB938"); // средне — янтарный
        rimCol = QColor("#FFE082");
    } else {
        fillCol = QColor("#4CC2FF"); // немного — яркий голубой
        rimCol = QColor("#9FE2FF");
    }

    // Контур корпуса корзины (трапеция со скруглённым дном)
    QPainterPath body;
    body.moveTo(28, 36);
    body.lineTo(100, 36);
    body.lineTo(92, 108);
    body.quadTo(91, 118, 80, 118);
    body.lineTo(48, 118);
    body.quadTo(37, 118, 36, 108);
    body.closeSubpath();

    // Тёмная стеклянная основа корпуса
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(18, 26, 42, 235));
    p.drawPath(body);

    // Заливка уровня заполнения внутри корпуса
    if (!isEmpty) {
        p.save();
        p.setClipPath(body);
        const double bodyTop = 38.0;
        const double bodyBot = 118.0;
        const double fillH = (bodyBot - bodyTop) * fillRatio;
        const double yTop = bodyBot - fillH;

        QLinearGradient grad(0, yTop, 0, bodyBot);
        grad.setColorAt(0.0, fillCol.lighter(115));
        grad.setColorAt(1.0, fillCol.darker(120));
        p.setBrush(grad);
        p.drawRect(QRectF(20, yTop, 88, fillH + 4));

        // Светлая кромка «уровня»
        p.setPen(QPen(QColor(255, 255, 255, 190), 3.0));
        p.drawLine(QPointF(24, yTop + 1.5), QPointF(104, yTop + 1.5));
        p.restore();
    }

    // Вертикальные рёбра корзины
    p.setPen(QPen(QColor(255, 255, 255, isEmpty ? 95 : 130), 4.5, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(48, 52, 51, 102);
    p.drawLine(64, 52, 64, 102);
    p.drawLine(80, 52, 77, 102);

    // Внешняя обводка корпуса
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(rimCol, 6.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(body);

    // Крышка и ручка корзины
    p.setBrush(rimCol);
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(QRectF(20, 22, 88, 12), 6, 6);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(rimCol, 6.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawRoundedRect(QRectF(48, 10, 32, 16), 5, 5);

    // Если пуста — маленькая зелёная галочка внизу справа; если заполнена — яркая точка-индикатор
    if (isEmpty) {
        p.setBrush(QColor("#2E8B57"));
        p.setPen(QPen(QColor("#FFFFFF"), 3.0));
        p.drawEllipse(QRectF(80, 80, 42, 42));
        p.setPen(QPen(QColor("#FFFFFF"), 5.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(91, 101, 99, 109);
        p.drawLine(99, 109, 113, 93);
    }

    p.end();

    QIcon icon;
    icon.addPixmap(pm.scaled(16, 16, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    icon.addPixmap(pm.scaled(24, 24, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    icon.addPixmap(pm.scaled(32, 32, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    icon.addPixmap(pm.scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    return icon;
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
    ScopedComInit com;
    QVector<CleanupCategory> cats = buildCategoriesList();
    int total = cats.size();
    for (int i = 0; i < total; ++i) {
        if (onProgress) {
            int pct = (total > 0) ? ((i * 100) / total) : 100;
            onProgress(pct, QString("Сканирование: %1 (%2/%3)").arg(cats[i].title).arg(i + 1).arg(total));
        }
        if (cats[i].id == "recycle_bin") {
            RecycleBinInfo rb = getRecycleBinInfo();
            cats[i].bytesSize = rb.bytes;
            cats[i].description = rb.itemCount > 0
                ? QString("Удалённые файлы на всех дисках (%1 шт., %2)").arg(rb.itemCount).arg(formatBytes(rb.bytes))
                : "Корзина сейчас пуста";
        } else {
            cats[i].bytesSize = calculateCategoryBytes(cats[i]);
        }
    }
    if (onProgress) onProgress(100, "Сканирование завершено.");
    return cats;
}

qint64 SystemCleaner::runCleanup(const QVector<CleanupCategory>& categories,
                                 const QVector<bool>& checkedFlags,
                                 ProgressFn onProgress,
                                 int* lockedFilesOut,
                                 qint64* lockedBytesOut) {
    ScopedComInit com;
    enablePrivilege(L"SeBackupPrivilege");
    enablePrivilege(L"SeRestorePrivilege");

    qint64 totalFreed = 0;
    int totalLockedFiles = 0;
    qint64 totalLockedBytes = 0;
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
            qint64 rbFreed = 0;
            if (emptyRecycleBin(&rbFreed)) {
                totalFreed += rbFreed;
            }
        } else if (c.id == "dns_cache") {
            flushDnsCache();
        } else if (c.id == "wu_cache") {
            // Временно останавливаем Windows Update и BITS, чтобы освободить блокировку SoftwareDistribution\Download
            ScopedServiceStop stopWu("wuauserv");
            ScopedServiceStop stopBits("bits");
            totalFreed += cleanDirContents(c.folderPath, c.nameFilters, &totalLockedFiles, &totalLockedBytes, true);
        } else if (c.id == "delivery_opt") {
            ScopedServiceStop stopDo("DoSvc");
            totalFreed += cleanDirContents(c.folderPath, c.nameFilters, &totalLockedFiles, &totalLockedBytes, true);
        } else if (c.id == "cbs_logs") {
            ScopedServiceStop stopTi("TrustedInstaller");
            totalFreed += cleanDirContents(c.folderPath, c.nameFilters, &totalLockedFiles, &totalLockedBytes, true);
        } else {
            totalFreed += cleanDirContents(c.folderPath, c.nameFilters, &totalLockedFiles, &totalLockedBytes, true);
            for (const QString& extra : c.extraFolders) {
                totalFreed += cleanDirContents(extra, c.nameFilters, &totalLockedFiles, &totalLockedBytes, true);
            }
        }
    }

    if (lockedFilesOut) *lockedFilesOut = totalLockedFiles;
    if (lockedBytesOut) *lockedBytesOut = totalLockedBytes;

    if (onProgress) {
        QString msg = QString("Очистка завершена: освобождено %1").arg(formatBytes(totalFreed));
        if (totalLockedFiles > 0) {
            msg += QString(" (занято программами: %1 ф. / %2 — запланированы к удалению при перезагрузке)")
                       .arg(totalLockedFiles).arg(formatBytes(totalLockedBytes));
        }
        onProgress(100, msg);
    }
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
