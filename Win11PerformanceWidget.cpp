#include "Win11PerformanceWidget.h"
#include <windows.h>
#include <winioctl.h>
#include <psapi.h>
#include <iphlpapi.h>
#include <dxgi1_4.h>
#include <powerbase.h>
#include <shellapi.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QScrollArea>
#include <QLabel>
#include <QPushButton>
#include <QFrame>
#include <QPainter>
#include <QPainterPath>
#include <QDialog>
#include <QLineEdit>
#include <QCheckBox>
#include <QFileDialog>
#include <QDateTime>
#include <QDir>
#include <QSet>
#include <cmath>

// Динамическая загрузка NVML (температура и % загрузки NVIDIA GPU без жёсткой линковки)
namespace {
    struct NvmlUtil { unsigned int gpu; unsigned int memory; };
    using fnNvmlInit = int(*)();
    using fnNvmlGetHandle = int(*)(unsigned int, void**);
    using fnNvmlGetTemp = int(*)(void*, int, unsigned int*);
    using fnNvmlGetUtil = int(*)(void*, NvmlUtil*);

    bool queryNvidiaGpu(int& outUtilPct, int& outTempC) {
        static bool tried = false;
        static void* dev = nullptr;
        static fnNvmlGetTemp pTemp = nullptr;
        static fnNvmlGetUtil pUtil = nullptr;
        if (!tried) {
            tried = true;
            HMODULE hm = LoadLibraryW(L"nvml.dll");
            if (!hm) hm = LoadLibraryW(L"C:\\Windows\\System32\\nvml.dll");
            if (hm) {
                auto pInit = reinterpret_cast<fnNvmlInit>(GetProcAddress(hm, "nvmlInit_v2"));
                if (!pInit) pInit = reinterpret_cast<fnNvmlInit>(GetProcAddress(hm, "nvmlInit"));
                auto pGet = reinterpret_cast<fnNvmlGetHandle>(GetProcAddress(hm, "nvmlDeviceGetHandleByIndex_v2"));
                if (!pGet) pGet = reinterpret_cast<fnNvmlGetHandle>(GetProcAddress(hm, "nvmlDeviceGetHandleByIndex"));
                pTemp = reinterpret_cast<fnNvmlGetTemp>(GetProcAddress(hm, "nvmlDeviceGetTemperature"));
                pUtil = reinterpret_cast<fnNvmlGetUtil>(GetProcAddress(hm, "nvmlDeviceGetUtilizationRates"));
                if (pInit && pGet && pInit() == 0) {
                    pGet(0, &dev);
                }
            }
        }
        if (!dev) return false;
        bool ok = false;
        if (pUtil) {
            NvmlUtil u{0, 0};
            if (pUtil(dev, &u) == 0) { outUtilPct = static_cast<int>(u.gpu); ok = true; }
        }
        if (pTemp) {
            unsigned int t = 0;
            if (pTemp(dev, 0, &t) == 0) { outTempC = static_cast<int>(t); ok = true; }
        }
        return ok;
    }

    struct ProcPowerInfo {
        ULONG Number;
        ULONG MaxMhz;
        ULONG CurrentMhz;
        ULONG MhzLimit;
        ULONG MaxIdleState;
        ULONG CurrentIdleState;
    };

    double queryCurrentCpuGhz(int logicalCount, double fallbackBaseGhz) {
        if (logicalCount <= 0) return fallbackBaseGhz;
        static HMODULE hPowr = LoadLibraryW(L"PowrProf.dll");
        using fnCallNt = LONG(WINAPI*)(POWER_INFORMATION_LEVEL, PVOID, ULONG, PVOID, ULONG);
        static fnCallNt pCall = hPowr ? reinterpret_cast<fnCallNt>(GetProcAddress(hPowr, "CallNtPowerInformation")) : nullptr;
        if (!pCall) return fallbackBaseGhz;
        QVector<ProcPowerInfo> arr(logicalCount);
        if (pCall(ProcessorInformation, nullptr, 0, arr.data(), static_cast<ULONG>(arr.size() * sizeof(ProcPowerInfo))) == 0) {
            double sumMhz = 0.0;
            for (const auto& p : arr) sumMhz += p.CurrentMhz;
            double avg = sumMhz / arr.size();
            if (avg > 100.0) return avg / 1000.0;
        }
        return fallbackBaseGhz;
    }

    QString formatCacheSize(quint64 bytes) {
        if (bytes >= 1024ULL * 1024ULL) return QString("%1 МБ").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1).replace('.', ',');
        if (bytes >= 1024ULL) return QString("%1 КБ").arg(bytes / 1024ULL);
        return "—";
    }

    QString formatBitrate(double bytesPerSec) {
        double kbps = (bytesPerSec * 8.0) / 1000.0;
        if (kbps >= 1000.0) return QString("%1 Мбит/с").arg(kbps / 1000.0, 0, 'f', 1).replace('.', ',');
        return QString("%1 кбит/с").arg(kbps, 0, 'f', 0);
    }

    QString formatDiskSpeed(double bytesPerSec) {
        double mb = bytesPerSec / (1024.0 * 1024.0);
        if (mb >= 1.0) return QString("%1 МБ/с").arg(mb, 0, 'f', 1).replace('.', ',');
        return QString("%1 КБ/с").arg(bytesPerSec / 1024.0, 0, 'f', 0);
    }

    quint64 ftToU64(const FILETIME& ft) {
        return (static_cast<quint64>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    }
}

// ============================================================
// Win11SparklineWidget
// ============================================================
Win11SparklineWidget::Win11SparklineWidget(QWidget* parent) : QWidget(parent) {
    setFixedSize(64, 42);
}

void Win11SparklineWidget::setData(const QVector<double>& vals, const QColor& accent) {
    m_vals = vals;
    m_accent = accent;
    update();
}

void Win11SparklineWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QRectF r = rect().adjusted(1, 1, -1, -1);

    p.fillRect(r, QColor("#151619"));
    p.setPen(QPen(QColor(255, 255, 255, 42), 1.0));
    p.drawRect(r);

    if (m_vals.size() < 2) return;
    const int maxPts = 60;
    const int n = m_vals.size();

    QPainterPath linePath;
    QPainterPath fillPath;
    auto xAt = [&](int i) {
        int slot = maxPts - n + i;
        return r.left() + (r.width() * slot) / double(maxPts - 1);
    };
    auto yAt = [&](double v) {
        double c = qBound(0.0, v, 100.0);
        return r.bottom() - (r.height() - 2.0) * (c / 100.0);
    };

    for (int i = 0; i < n; ++i) {
        QPointF pt(xAt(i), yAt(m_vals[i]));
        if (i == 0) {
            linePath.moveTo(pt);
            fillPath.moveTo(pt.x(), r.bottom());
            fillPath.lineTo(pt);
        } else {
            linePath.lineTo(pt);
            fillPath.lineTo(pt);
        }
    }
    fillPath.lineTo(xAt(n - 1), r.bottom());
    fillPath.closeSubpath();

    QColor fillCol = m_accent;
    fillCol.setAlpha(68);
    p.fillPath(fillPath, fillCol);
    p.setPen(QPen(m_accent, 1.3));
    p.drawPath(linePath);
}

// ============================================================
// Win11PerfGraphWidget
// ============================================================
Win11PerfGraphWidget::Win11PerfGraphWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(210);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void Win11PerfGraphWidget::setData(const QVector<double>& vals, const QVector<double>& vals2, const QColor& accent) {
    m_vals = vals;
    m_vals2 = vals2;
    m_accent = accent;
    update();
}

void Win11PerfGraphWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QRectF r = rect().adjusted(1, 1, -1, -1);

    p.fillRect(r, QColor("#141518"));

    // Сетка 10×6 в стиле Windows 11 Task Manager
    QColor gridCol = m_accent;
    gridCol.setAlpha(46);
    p.setPen(QPen(gridCol, 1.0));
    const int cols = 10;
    const int rows = 6;
    for (int c = 1; c < cols; ++c) {
        double x = r.left() + (r.width() * c) / cols;
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    }
    for (int row = 1; row < rows; ++row) {
        double y = r.top() + (r.height() * row) / rows;
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    }

    auto drawSeries = [&](const QVector<double>& series, bool dashed, int fillAlpha) {
        if (series.size() < 2) return;
        const int maxPts = 60;
        const int n = series.size();
        QPainterPath linePath, fillPath;
        auto xAt = [&](int i) {
            int slot = maxPts - n + i;
            return r.left() + (r.width() * slot) / double(maxPts - 1);
        };
        auto yAt = [&](double v) {
            double c = qBound(0.0, v, 100.0);
            return r.bottom() - (r.height() - 2.0) * (c / 100.0);
        };
        for (int i = 0; i < n; ++i) {
            QPointF pt(xAt(i), yAt(series[i]));
            if (i == 0) {
                linePath.moveTo(pt);
                fillPath.moveTo(pt.x(), r.bottom());
                fillPath.lineTo(pt);
            } else {
                linePath.lineTo(pt);
                fillPath.lineTo(pt);
            }
        }
        fillPath.lineTo(xAt(n - 1), r.bottom());
        fillPath.closeSubpath();

        if (fillAlpha > 0) {
            QColor fc = m_accent;
            fc.setAlpha(fillAlpha);
            p.fillPath(fillPath, fc);
        }
        QPen pen(m_accent, dashed ? 1.4 : 1.8);
        if (dashed) pen.setStyle(Qt::DashLine);
        p.setPen(pen);
        p.drawPath(linePath);
    };

    drawSeries(m_vals, false, 64);
    if (!m_vals2.isEmpty()) drawSeries(m_vals2, true, 0);

    // Рамка графика
    QColor borderCol = m_accent;
    borderCol.setAlpha(155);
    p.setPen(QPen(borderCol, 1.2));
    p.drawRect(r);
}

// ============================================================
// Win11PerformanceWidget
// ============================================================
Win11PerformanceWidget::Win11PerformanceWidget(QWidget* parent) : QWidget(parent) {
    setStyleSheet("background: transparent;");

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 2, 0, 0);
    root->setSpacing(8);

    // Верхняя строка как на скриншоте Win 11: "Производительность" слева, "Запустить новую задачу" справа
    auto* topBar = new QHBoxLayout();
    topBar->setContentsMargins(2, 0, 2, 2);
    auto* pageTitle = new QLabel("Производительность", this);
    pageTitle->setStyleSheet("color: #FFFFFF; font-size: 16px; font-weight: 600;");
    auto* runTaskBtn = new QPushButton("⊞ Запустить новую задачу", this);
    runTaskBtn->setCursor(Qt::PointingHandCursor);
    runTaskBtn->setStyleSheet(
        "QPushButton { background: rgba(255,255,255,0.06); color: #FFFFFF; border: 1px solid rgba(255,255,255,0.14); "
        "border-radius: 6px; padding: 5px 11px; font-size: 12px; font-weight: 500; }"
        "QPushButton:hover { background: rgba(96,205,255,0.20); border-color: #60CDFF; }"
    );
    connect(runTaskBtn, &QPushButton::clicked, this, &Win11PerformanceWidget::openRunNewTaskDialog);
    topBar->addWidget(pageTitle);
    topBar->addStretch();
    topBar->addWidget(runTaskBtn);
    root->addLayout(topBar);

    auto* sep = new QFrame(this);
    sep->setFrameShape(QFrame::HLine);
    sep->setStyleSheet("background: rgba(255,255,255,0.08); max-height: 1px; border: none;");
    root->addWidget(sep);

    // Основная 2-колоночная область
    auto* body = new QHBoxLayout();
    body->setSpacing(14);

    // Левая колонка: список карточек со спарклайнами
    auto* leftScroll = new QScrollArea(this);
    leftScroll->setWidgetResizable(true);
    leftScroll->setFixedWidth(238);
    leftScroll->setFrameShape(QFrame::NoFrame);
    leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    leftScroll->setStyleSheet("QScrollArea{background:transparent;border:none;}");
    m_sidebarHost = new QWidget(leftScroll);
    m_sidebarHost->setStyleSheet("background:transparent;");
    m_sidebarLayout = new QVBoxLayout(m_sidebarHost);
    m_sidebarLayout->setContentsMargins(0, 0, 4, 0);
    m_sidebarLayout->setSpacing(4);
    leftScroll->setWidget(m_sidebarHost);
    body->addWidget(leftScroll);

    // Правая детальная панель
    auto* rightPane = new QWidget(this);
    rightPane->setStyleSheet("background:transparent;");
    auto* rl = new QVBoxLayout(rightPane);
    rl->setContentsMargins(4, 0, 4, 0);
    rl->setSpacing(6);

    auto* detHead = new QHBoxLayout();
    m_detTitleLbl = new QLabel("ЦП", rightPane);
    m_detTitleLbl->setStyleSheet("color: #FFFFFF; font-size: 24px; font-weight: 600;");
    m_detModelLbl = new QLabel("", rightPane);
    m_detModelLbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_detModelLbl->setStyleSheet("color: #E2E8F0; font-size: 13.5px; font-weight: 500;");
    detHead->addWidget(m_detTitleLbl);
    detHead->addStretch();
    detHead->addWidget(m_detModelLbl);
    rl->addLayout(detHead);

    auto* axisTop = new QHBoxLayout();
    m_detAxisLeftLbl = new QLabel("Используется %", rightPane);
    m_detAxisLeftLbl->setStyleSheet("color: rgba(255,255,255,0.62); font-size: 11px;");
    m_detAxisRightLbl = new QLabel("100%", rightPane);
    m_detAxisRightLbl->setStyleSheet("color: rgba(255,255,255,0.62); font-size: 11px;");
    axisTop->addWidget(m_detAxisLeftLbl);
    axisTop->addStretch();
    axisTop->addWidget(m_detAxisRightLbl);
    rl->addLayout(axisTop);

    m_mainGraph = new Win11PerfGraphWidget(rightPane);
    rl->addWidget(m_mainGraph, 1);

    auto* axisBot = new QHBoxLayout();
    auto* lbl60 = new QLabel("60 секунд", rightPane);
    lbl60->setStyleSheet("color: rgba(255,255,255,0.58); font-size: 11px;");
    auto* lbl0 = new QLabel("0", rightPane);
    lbl0->setStyleSheet("color: rgba(255,255,255,0.58); font-size: 11px;");
    axisBot->addWidget(lbl60);
    axisBot->addStretch();
    axisBot->addWidget(lbl0);
    rl->addLayout(axisBot);

    // Нижняя секция: слева крупные метрики, справа таблица характеристик
    auto* bottomRow = new QHBoxLayout();
    bottomRow->setSpacing(24);
    bottomRow->setContentsMargins(0, 6, 0, 2);

    m_bigStatsHost = new QWidget(rightPane);
    m_bigStatsGrid = new QGridLayout(m_bigStatsHost);
    m_bigStatsGrid->setContentsMargins(0, 0, 0, 0);
    m_bigStatsGrid->setHorizontalSpacing(18);
    m_bigStatsGrid->setVerticalSpacing(8);

    m_specsHost = new QWidget(rightPane);
    m_specsGrid = new QGridLayout(m_specsHost);
    m_specsGrid->setContentsMargins(0, 0, 0, 0);
    m_specsGrid->setHorizontalSpacing(16);
    m_specsGrid->setVerticalSpacing(3);

    bottomRow->addWidget(m_bigStatsHost, 0, Qt::AlignTop);
    bottomRow->addWidget(m_specsHost, 1, Qt::AlignTop);
    rl->addLayout(bottomRow);

    body->addWidget(rightPane, 1);
    root->addLayout(body, 1);

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, [this]() {
        if (!m_paused) sampleTick();
    });
}

Win11PerformanceWidget::~Win11PerformanceWidget() {
    if (m_timer) m_timer->stop();
}

void Win11PerformanceWidget::setPaused(bool paused) {
    m_paused = paused;
}

void Win11PerformanceWidget::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (!m_hwInited) initStaticHardwareInfo();
    sampleTick();
    if (m_timer && !m_timer->isActive()) m_timer->start();
}

void Win11PerformanceWidget::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    if (m_timer) m_timer->stop();
}

void Win11PerformanceWidget::refreshNow() {
    if (!m_hwInited) initStaticHardwareInfo();
    sampleTick();
}

void Win11PerformanceWidget::initStaticHardwareInfo() {
    m_hwInited = true;

    // 1. ЦП: имя и базовая частота из реестра
    HKEY hCpu = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &hCpu) == ERROR_SUCCESS) {
        wchar_t buf[256]{};
        DWORD sz = sizeof(buf);
        if (RegQueryValueExW(hCpu, L"ProcessorNameString", nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &sz) == ERROR_SUCCESS) {
            m_cpuName = QString::fromWCharArray(buf).simplified();
        }
        DWORD mhz = 0; sz = sizeof(mhz);
        if (RegQueryValueExW(hCpu, L"~MHz", nullptr, nullptr, reinterpret_cast<LPBYTE>(&mhz), &sz) == ERROR_SUCCESS) {
            m_cpuBaseGhz = mhz / 1000.0;
        }
        RegCloseKey(hCpu);
    }
    if (m_cpuName.isEmpty()) m_cpuName = "Центральный процессор";

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    m_cpuLogical = qMax(1, static_cast<int>(si.dwNumberOfProcessors));
    m_cpuCores = m_cpuLogical;
    m_cpuVirt = IsProcessorFeaturePresent(PF_VIRT_FIRMWARE_ENABLED) != FALSE;
    m_cpuHyperV = m_cpuVirt;

    // Ядра, сокеты и кэши L1/L2/L3 через GetLogicalProcessorInformationEx
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationAll, nullptr, &len);
    if (len > 0) {
        QByteArray buf(static_cast<int>(len), 0);
        if (GetLogicalProcessorInformationEx(RelationAll, reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) {
            int cores = 0, sockets = 0;
            quint64 l1 = 0, l2 = 0, l3 = 0;
            DWORD offset = 0;
            while (offset < len) {
                auto* info = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + offset);
                if (info->Relationship == RelationProcessorCore) ++cores;
                else if (info->Relationship == RelationProcessorPackage) ++sockets;
                else if (info->Relationship == RelationCache) {
                    if (info->Cache.Level == 1) l1 += info->Cache.CacheSize;
                    else if (info->Cache.Level == 2) l2 += info->Cache.CacheSize;
                    else if (info->Cache.Level == 3) l3 += info->Cache.CacheSize;
                }
                if (info->Size == 0) break;
                offset += info->Size;
            }
            if (cores > 0) m_cpuCores = cores;
            if (sockets > 0) m_cpuSockets = sockets;
            m_cacheL1 = formatCacheSize(l1);
            m_cacheL2 = formatCacheSize(l2);
            m_cacheL3 = formatCacheSize(l3);
        }
    }
    if (m_cacheL1.isEmpty()) m_cacheL1 = "—";
    if (m_cacheL2.isEmpty()) m_cacheL2 = "—";
    if (m_cacheL3.isEmpty()) m_cacheL3 = "—";

    // 2. GPU через DXGI
    IDXGIFactory4* fac = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(&fac))) && fac) {
        SIZE_T bestDed = 0;
        for (UINT idx = 0; ; ++idx) {
            IDXGIAdapter1* ad = nullptr;
            if (fac->EnumAdapters1(idx, &ad) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(ad->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                if (desc.DedicatedVideoMemory >= bestDed) {
                    bestDed = desc.DedicatedVideoMemory;
                    m_gpuName = QString::fromWCharArray(desc.Description).simplified();
                    m_gpuVramTotalGb = desc.DedicatedVideoMemory / (1024.0 * 1024.0 * 1024.0);
                    m_gpuSharedTotalGb = desc.SharedSystemMemory / (1024.0 * 1024.0 * 1024.0);
                }
            }
            ad->Release();
        }
        fac->Release();
    }
    if (m_gpuName.isEmpty()) m_gpuName = "Видеоадаптер Windows";

    // 3. Физические диски + сопоставление букв томов (C:, D:, E:...) и типа (SSD NVMe / SSD SATA / HDD SATA)
    QMap<int, QStringList> diskLetters;
    DWORD driveMask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(driveMask & (1u << i))) continue;
        QString root = QString("%1:\\").arg(QChar('A' + i));
        UINT dt = GetDriveTypeW(root.toStdWString().c_str());
        if (dt != DRIVE_FIXED && dt != DRIVE_REMOVABLE) continue;
        QString volPath = QString("\\\\.\\%1:").arg(QChar('A' + i));
        HANDLE hVol = CreateFileW(volPath.toStdWString().c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hVol != INVALID_HANDLE_VALUE) {
            VOLUME_DISK_EXTENTS vde{};
            DWORD ret = 0;
            if (DeviceIoControl(hVol, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, &vde, sizeof(vde), &ret, nullptr) && vde.NumberOfDiskExtents > 0) {
                diskLetters[static_cast<int>(vde.Extents[0].DiskNumber)] << QString("%1:").arg(QChar('A' + i));
            }
            CloseHandle(hVol);
        }
    }

    m_disksStatic.clear();
    for (int d = 0; d < 12; ++d) {
        QString devPath = QString("\\\\.\\PhysicalDrive%1").arg(d);
        HANDLE hDisk = CreateFileW(devPath.toStdWString().c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hDisk == INVALID_HANDLE_VALUE) {
            if (!diskLetters.contains(d)) continue;
        }
        DiskStaticInfo info;
        info.number = d;
        info.letters = diskLetters.contains(d) ? ("(" + diskLetters[d].join(" ") + ")") : "";
        info.mediaType = "Диск";
        info.model = QString("Физический диск %1").arg(d);

        if (hDisk != INVALID_HANDLE_VALUE) {
            STORAGE_PROPERTY_QUERY spq{};
            spq.PropertyId = StorageDeviceProperty;
            spq.QueryType = PropertyStandardQuery;
            BYTE outBuf[1024]{};
            DWORD ret = 0;
            int busType = 0;
            if (DeviceIoControl(hDisk, IOCTL_STORAGE_QUERY_PROPERTY, &spq, sizeof(spq), outBuf, sizeof(outBuf), &ret, nullptr)) {
                auto* sdd = reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(outBuf);
                busType = sdd->BusType;
                if (sdd->ProductIdOffset > 0 && sdd->ProductIdOffset < ret) {
                    info.model = QString::fromLatin1(reinterpret_cast<const char*>(outBuf + sdd->ProductIdOffset)).simplified();
                }
            }

            // Проверка SSD vs HDD через DeviceSeekPenaltyProperty
            bool isSsd = (busType == BusTypeNvme);
            STORAGE_PROPERTY_QUERY seekQ{};
            seekQ.PropertyId = StorageDeviceSeekPenaltyProperty;
            seekQ.QueryType = PropertyStandardQuery;
            DEVICE_SEEK_PENALTY_DESCRIPTOR seekD{};
            if (DeviceIoControl(hDisk, IOCTL_STORAGE_QUERY_PROPERTY, &seekQ, sizeof(seekQ), &seekD, sizeof(seekD), &ret, nullptr)) {
                isSsd = !seekD.IncursSeekPenalty;
            }
            if (busType == BusTypeNvme) info.mediaType = "SSD (NVMe)";
            else if (busType == BusTypeUsb) info.mediaType = "USB";
            else info.mediaType = isSsd ? "SSD (SATA)" : "HDD (SATA)";

            GET_LENGTH_INFORMATION lenInfo{};
            if (DeviceIoControl(hDisk, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0, &lenInfo, sizeof(lenInfo), &ret, nullptr)) {
                info.capacityGb = static_cast<double>(lenInfo.Length.QuadPart) / (1024.0 * 1024.0 * 1024.0);
            }
            CloseHandle(hDisk);
        }
        m_disksStatic.append(info);
    }
    m_diskPrev.resize(m_disksStatic.size());

    // Инициализируем устройства в списке
    m_devices.clear();
    PerfDeviceMetric cpu;
    cpu.id = "cpu"; cpu.title = "ЦП"; cpu.fullModel = m_cpuName;
    cpu.yAxisTopLeft = "Используется %"; cpu.yAxisTopRight = "100%";
    cpu.accent = QColor("#38BDF8");
    m_devices.append(cpu);

    PerfDeviceMetric ram;
    ram.id = "ram"; ram.title = "Память"; ram.fullModel = "Оперативная память (ОЗУ)";
    ram.yAxisTopLeft = "Использование памяти"; ram.yAxisTopRight = "100%";
    ram.accent = QColor("#8B5CF6");
    m_devices.append(ram);

    for (const auto& ds : m_disksStatic) {
        PerfDeviceMetric dm;
        dm.id = QString("disk_%1").arg(ds.number);
        dm.title = QString("Диск %1 %2").arg(ds.number).arg(ds.letters).trimmed();
        dm.subtitle1 = ds.mediaType;
        dm.fullModel = ds.model;
        dm.yAxisTopLeft = "Активное время"; dm.yAxisTopRight = "100%";
        dm.accent = QColor("#4ADE80");
        m_devices.append(dm);
    }

    PerfDeviceMetric net;
    net.id = "net"; net.title = "Сеть"; net.fullModel = "Сетевой адаптер";
    net.yAxisTopLeft = "Пропускная способность"; net.yAxisTopRight = "100 Мбит/с";
    net.accent = QColor("#F43F5E");
    m_devices.append(net);

    PerfDeviceMetric gpu;
    gpu.id = "gpu"; gpu.title = "Графический процессор"; gpu.fullModel = m_gpuName;
    gpu.yAxisTopLeft = "Используется %"; gpu.yAxisTopRight = "100%";
    gpu.accent = QColor("#C084FC");
    m_devices.append(gpu);
}

void Win11PerformanceWidget::sampleTick() {
    if (m_devices.isEmpty()) return;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    auto pushHist = [](QVector<double>& h, double v) {
        h.append(qBound(0.0, v, 100.0));
        if (h.size() > 60) h.removeFirst();
    };

    // --- 1. ЦП ---
    double cpuPct = 0.0;
    FILETIME fI{}, fK{}, fU{};
    if (GetSystemTimes(&fI, &fK, &fU)) {
        quint64 cI = ftToU64(fI), cK = ftToU64(fK), cU = ftToU64(fU);
        if (m_hasPrevCpu) {
            quint64 dI = cI - m_prevIdle, dK = cK - m_prevKernel, dU = cU - m_prevUser;
            quint64 dT = dK + dU;
            if (dT > 0) cpuPct = qBound(0.0, (double(dT > dI ? dT - dI : 0) * 100.0) / double(dT), 100.0);
        }
        m_prevIdle = cI; m_prevKernel = cK; m_prevUser = cU; m_hasPrevCpu = true;
    }
    double curGhz = queryCurrentCpuGhz(m_cpuLogical, m_cpuBaseGhz);

    PERFORMANCE_INFORMATION pi{};
    pi.cb = sizeof(pi);
    GetPerformanceInfo(&pi, sizeof(pi));

    quint64 upSec = GetTickCount64() / 1000ULL;
    quint64 upDays = upSec / 86400ULL;
    quint64 upH = (upSec % 86400ULL) / 3600ULL;
    quint64 upM = (upSec % 3600ULL) / 60ULL;
    quint64 upS = upSec % 60ULL;
    QString uptimeStr = QString("%1:%2:%3:%4")
        .arg(upDays)
        .arg(upH, 2, 10, QChar('0'))
        .arg(upM, 2, 10, QChar('0'))
        .arg(upS, 2, 10, QChar('0'));

    auto& dCpu = m_devices[0];
    pushHist(dCpu.history, cpuPct);
    dCpu.subtitle1 = QString("%1%  %2 ГГц").arg(qRound(cpuPct)).arg(curGhz, 0, 'f', 2).replace('.', ',');
    dCpu.subtitle2.clear();
    dCpu.bigStats = {
        {"Использование", QString("%1%").arg(qRound(cpuPct))},
        {"Скорость",      QString("%1 ГГц").arg(curGhz, 0, 'f', 2).replace('.', ',')},
        {"Процессы",      QString::number(pi.ProcessCount)},
        {"Потоки",        QString::number(pi.ThreadCount)},
        {"Дескрипторы",   QString::number(pi.HandleCount)},
        {"Время работы",  uptimeStr}
    };
    dCpu.specRows = {
        {"Базовая скорость:",        QString("%1 ГГц").arg(m_cpuBaseGhz, 0, 'f', 2).replace('.', ',')},
        {"Сокетов:",                 QString::number(m_cpuSockets)},
        {"Ядра:",                    QString::number(m_cpuCores)},
        {"Логических процессоров:",  QString::number(m_cpuLogical)},
        {"Виртуализация:",           m_cpuVirt ? "Включено" : "Отключено"},
        {"Поддержка Hyper-V:",       m_cpuHyperV ? "Да" : "Нет"},
        {"Кэш L1:",                  m_cacheL1},
        {"Кэш L2:",                  m_cacheL2},
        {"Кэш L3:",                  m_cacheL3}
    };

    // --- 2. Память ---
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    GlobalMemoryStatusEx(&mem);
    const double gb = 1024.0 * 1024.0 * 1024.0;
    double totalGb = mem.ullTotalPhys / gb;
    double availGb = mem.ullAvailPhys / gb;
    double usedGb  = qMax(0.0, totalGb - availGb);
    int ramPct = static_cast<int>(mem.dwMemoryLoad);
    double pageSz = pi.PageSize > 0 ? double(pi.PageSize) : 4096.0;
    double commitCurGb = (pi.CommitTotal * pageSz) / gb;
    double commitLimGb = (pi.CommitLimit * pageSz) / gb;
    double cachedGb    = (pi.SystemCache * pageSz) / gb;
    double pagedMb     = (pi.KernelPaged * pageSz) / (1024.0 * 1024.0);
    double nonPagedMb  = (pi.KernelNonpaged * pageSz) / (1024.0 * 1024.0);

    auto& dRam = m_devices[1];
    pushHist(dRam.history, ramPct);
    dRam.fullModel = QString("%1 ГБ").arg(totalGb, 0, 'f', 1).replace('.', ',');
    dRam.yAxisTopRight = dRam.fullModel;
    dRam.subtitle1 = QString("%1/%2 ГБ (%3%)")
        .arg(usedGb, 0, 'f', 1).arg(totalGb, 0, 'f', 1).arg(ramPct).replace('.', ',');
    dRam.subtitle2.clear();
    dRam.bigStats = {
        {"Используется",      QString("%1 ГБ").arg(usedGb, 0, 'f', 1).replace('.', ',')},
        {"Доступно",          QString("%1 ГБ").arg(availGb, 0, 'f', 1).replace('.', ',')},
        {"Выделено",          QString("%1/%2 ГБ").arg(commitCurGb, 0, 'f', 1).arg(commitLimGb, 0, 'f', 1).replace('.', ',')},
        {"Кэшировано",        QString("%1 ГБ").arg(cachedGb, 0, 'f', 1).replace('.', ',')},
        {"Выгружаемый пул",   QString("%1 МБ").arg(pagedMb, 0, 'f', 0)},
        {"Невыгружаемый пул", QString("%1 МБ").arg(nonPagedMb, 0, 'f', 0)}
    };
    dRam.specRows = {
        {"Всего физической памяти:", QString("%1 ГБ").arg(totalGb, 0, 'f', 2).replace('.', ',')},
        {"Загрузка ОЗУ:",            QString("%1%").arg(ramPct)},
        {"Размер страницы:",         QString("%1 байт").arg(pi.PageSize)},
        {"Файл подкачки (лимит):",   QString("%1 ГБ").arg(commitLimGb, 0, 'f', 1).replace('.', ',')}
    };

    // --- 3. Физические диски (IOCTL_DISK_PERFORMANCE) ---
    for (int di = 0; di < m_disksStatic.size(); ++di) {
        int devIdx = 2 + di;
        if (devIdx >= m_devices.size()) break;
        const auto& ds = m_disksStatic[di];
        auto& dm = m_devices[devIdx];

        double activePct = 0.0, readBps = 0.0, writeBps = 0.0;
        QString devPath = QString("\\\\.\\PhysicalDrive%1").arg(ds.number);
        HANDLE hDisk = CreateFileW(devPath.toStdWString().c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (hDisk != INVALID_HANDLE_VALUE) {
            DISK_PERFORMANCE dp{};
            DWORD ret = 0;
            if (DeviceIoControl(hDisk, IOCTL_DISK_PERFORMANCE, nullptr, 0, &dp, sizeof(dp), &ret, nullptr)) {
                auto& prev = m_diskPrev[di];
                quint64 rB = static_cast<quint64>(dp.BytesRead.QuadPart);
                quint64 wB = static_cast<quint64>(dp.BytesWritten.QuadPart);
                quint64 rT = static_cast<quint64>(dp.ReadTime.QuadPart);
                quint64 wT = static_cast<quint64>(dp.WriteTime.QuadPart);
                quint64 iT = static_cast<quint64>(dp.IdleTime.QuadPart);
                if (prev.valid && nowMs > prev.sampleMs) {
                    double dtSec = (nowMs - prev.sampleMs) / 1000.0;
                    if (dtSec > 0.05) {
                        readBps = double(rB >= prev.readBytes ? rB - prev.readBytes : 0) / dtSec;
                        writeBps = double(wB >= prev.writeBytes ? wB - prev.writeBytes : 0) / dtSec;
                        quint64 busy100ns = (rT >= prev.readTime ? rT - prev.readTime : 0) + (wT >= prev.writeTime ? wT - prev.writeTime : 0);
                        double total100ns = dtSec * 10000000.0;
                        activePct = qBound(0.0, (double(busy100ns) * 100.0) / total100ns, 100.0);
                        if (activePct < 1.0 && (readBps + writeBps) > 51200.0) {
                            activePct = qBound(1.0, ((readBps + writeBps) / (250.0 * 1024.0 * 1024.0)) * 100.0, 100.0);
                        }
                    }
                }
                prev = {rB, wB, rT, wT, iT, nowMs, true};
            }
            CloseHandle(hDisk);
        }
        pushHist(dm.history, activePct);
        dm.subtitle1 = ds.mediaType;
        dm.subtitle2 = QString("%1%").arg(qRound(activePct));
        dm.bigStats = {
            {"Активное время",  QString("%1%").arg(qRound(activePct))},
            {"Скорость чтения", formatDiskSpeed(readBps)},
            {"Скорость записи", formatDiskSpeed(writeBps)}
        };
        dm.specRows = {
            {"Ёмкость:",         ds.capacityGb > 0 ? QString("%1 ГБ").arg(ds.capacityGb, 0, 'f', 0) : "—"},
            {"Тома:",            ds.letters.isEmpty() ? "Без буквы" : ds.letters},
            {"Тип накопителя:",  ds.mediaType},
            {"Модель:",          ds.model}
        };
    }

    // --- 4. Сеть (GetIfTable — без лишних зависимостей) ---
    int netIdx = 2 + m_disksStatic.size();
    if (netIdx < m_devices.size()) {
        auto& dNet = m_devices[netIdx];
        DWORD sz = 0;
        GetIfTable(nullptr, &sz, FALSE);
        quint64 totalIn = 0, totalOut = 0;
        quint64 bestSpeed = 0;
        QString bestName, bestType;
        if (sz > 0) {
            QByteArray buf(static_cast<int>(sz), 0);
            auto* tbl = reinterpret_cast<MIB_IFTABLE*>(buf.data());
            if (GetIfTable(tbl, &sz, FALSE) == NO_ERROR) {
                for (DWORD i = 0; i < tbl->dwNumEntries; ++i) {
                    const auto& row = tbl->table[i];
                    if (row.dwOperStatus != IF_OPER_STATUS_OPERATIONAL) continue;
                    if (row.dwType != IF_TYPE_ETHERNET_CSMACD && row.dwType != IF_TYPE_IEEE80211) continue;
                    totalIn += row.dwInOctets;
                    totalOut += row.dwOutOctets;
                    if (row.dwSpeed >= bestSpeed) {
                        bestSpeed = row.dwSpeed;
                        bestName = QString::fromLatin1(reinterpret_cast<const char*>(row.bDescr), static_cast<int>(row.dwDescrLen)).trimmed();
                        bestType = (row.dwType == IF_TYPE_IEEE80211) ? "Wi-Fi" : "Ethernet";
                    }
                }
            }
        }
        double inBps = 0.0, outBps = 0.0;
        if (m_prevNetMs > 0 && nowMs > m_prevNetMs) {
            double dt = (nowMs - m_prevNetMs) / 1000.0;
            if (dt > 0.05) {
                inBps  = double(totalIn  >= m_prevNetIn  ? totalIn  - m_prevNetIn  : 0) / dt;
                outBps = double(totalOut >= m_prevNetOut ? totalOut - m_prevNetOut : 0) / dt;
            }
        }
        m_prevNetIn = totalIn; m_prevNetOut = totalOut; m_prevNetMs = nowMs;
        if (!bestType.isEmpty()) {
            m_netConnType = bestType;
            m_netAdapterName = bestName.isEmpty() ? bestType : bestName;
            m_netLinkMbps = bestSpeed / 1000000ULL;
        }
        double scaleMbps = qMax(10.0, double(m_netLinkMbps > 0 ? qMin<quint64>(m_netLinkMbps, 1000) : 100));
        double inPct  = qBound(0.0, ((inBps * 8.0) / (scaleMbps * 1e6)) * 100.0, 100.0);
        double outPct = qBound(0.0, ((outBps * 8.0) / (scaleMbps * 1e6)) * 100.0, 100.0);
        pushHist(dNet.history, inPct);
        pushHist(dNet.history2, outPct);
        dNet.title = m_netConnType;
        dNet.fullModel = m_netAdapterName;
        dNet.yAxisTopRight = QString("%1 Мбит/с").arg(qRound(scaleMbps));
        dNet.subtitle1 = (m_netConnType == "Wi-Fi") ? "Беспроводная сеть" : "Проводная сеть";
        dNet.subtitle2 = QString("О: %1  П: %2").arg(formatBitrate(outBps), formatBitrate(inBps));
        dNet.bigStats = {
            {"Отправка",  formatBitrate(outBps)},
            {"Получение", formatBitrate(inBps)}
        };
        dNet.specRows = {
            {"Адаптер:",          m_netAdapterName},
            {"Тип подключения:",  dNet.subtitle1},
            {"Скорость канала:",  m_netLinkMbps > 0 ? QString("%1 Мбит/с").arg(m_netLinkMbps) : "—"}
        };
    }

    // --- 5. GPU (DXGI VRAM + NVML температура и % загрузки) ---
    int gpuIdx = netIdx + 1;
    if (gpuIdx < m_devices.size()) {
        auto& dGpu = m_devices[gpuIdx];
        double vramUsedGb = 0.0;
        IDXGIFactory4* fac = nullptr;
        if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(&fac))) && fac) {
            IDXGIAdapter1* bestAd = nullptr;
            SIZE_T bestDed = 0;
            for (UINT i = 0; ; ++i) {
                IDXGIAdapter1* ad = nullptr;
                if (fac->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) break;
                DXGI_ADAPTER_DESC1 desc{};
                if (SUCCEEDED(ad->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && desc.DedicatedVideoMemory >= bestDed) {
                    if (bestAd) bestAd->Release();
                    bestAd = ad; bestDed = desc.DedicatedVideoMemory; continue;
                }
                ad->Release();
            }
            if (bestAd) {
                IDXGIAdapter3* ad3 = nullptr;
                if (SUCCEEDED(bestAd->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&ad3))) && ad3) {
                    DXGI_QUERY_VIDEO_MEMORY_INFO vmi{};
                    if (SUCCEEDED(ad3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vmi))) {
                        vramUsedGb = double(vmi.CurrentUsage) / gb;
                    }
                    ad3->Release();
                }
                bestAd->Release();
            }
            fac->Release();
        }
        int nvUtil = -1, nvTemp = -1;
        queryNvidiaGpu(nvUtil, nvTemp);
        int vramPct = (m_gpuVramTotalGb > 0.01) ? qBound(0, qRound((vramUsedGb * 100.0) / m_gpuVramTotalGb), 100) : 0;
        int gpuPct = (nvUtil >= 0) ? nvUtil : vramPct;

        pushHist(dGpu.history, gpuPct);
        dGpu.subtitle1 = m_gpuName;
        dGpu.subtitle2 = (nvTemp > 0) ? QString("%1% (%2 °C)").arg(gpuPct).arg(nvTemp) : QString("%1%").arg(gpuPct);
        dGpu.bigStats = {
            {"Использование",         QString("%1%").arg(gpuPct)},
            {"Выделенная память GPU", QString("%1/%2 ГБ").arg(vramUsedGb, 0, 'f', 1).arg(m_gpuVramTotalGb, 0, 'f', 1).replace('.', ',')},
            {"Общая память GPU",      QString("%1 ГБ").arg(m_gpuSharedTotalGb, 0, 'f', 1).replace('.', ',')},
            {"Температура GPU",       nvTemp > 0 ? QString("%1 °C").arg(nvTemp) : "—"}
        };
        dGpu.specRows = {
            {"Модель GPU:",       m_gpuName},
            {"Видеопамять VRAM:", QString("%1 ГБ").arg(m_gpuVramTotalGb, 0, 'f', 1).replace('.', ',')},
            {"Занято VRAM:",      QString("%1 ГБ (%2%)").arg(vramUsedGb, 0, 'f', 2).arg(vramPct).replace('.', ',')}
        };
    }

    rebuildSidebarCards();
    updateDetailPanel();
}

void Win11PerformanceWidget::rebuildSidebarCards() {
    if (!m_sidebarLayout || !m_sidebarHost) return;
    while (QLayoutItem* it = m_sidebarLayout->takeAt(0)) {
        if (QWidget* w = it->widget()) { w->hide(); w->deleteLater(); }
        delete it;
    }
    for (const auto& d : m_devices) {
        bool selected = (d.id == m_selectedId);
        auto* card = new QPushButton(m_sidebarHost);
        card->setCursor(Qt::PointingHandCursor);
        card->setFixedHeight(64);
        card->setStyleSheet(QString(
            "QPushButton { background: %1; border: 1px solid %2; border-radius: 6px; padding: 6px 8px; text-align: left; }"
            "QPushButton:hover { background: rgba(255,255,255,0.08); }"
        ).arg(selected ? "rgba(255,255,255,0.11)" : "transparent",
              selected ? "rgba(255,255,255,0.18)" : "transparent"));

        auto* hl = new QHBoxLayout(card);
        hl->setContentsMargins(6, 4, 6, 4);
        hl->setSpacing(10);

        auto* spark = new Win11SparklineWidget(card);
        spark->setData(d.history, d.accent);
        hl->addWidget(spark);

        auto* vl = new QVBoxLayout();
        vl->setContentsMargins(0, 0, 0, 0);
        vl->setSpacing(1);
        auto* tLbl = new QLabel(d.title, card);
        tLbl->setStyleSheet("color:#FFFFFF;font-size:13px;font-weight:600;background:transparent;border:none;");
        auto* s1 = new QLabel(d.subtitle1, card);
        s1->setStyleSheet("color:rgba(255,255,255,0.72);font-size:11px;background:transparent;border:none;");
        vl->addWidget(tLbl);
        vl->addWidget(s1);
        if (!d.subtitle2.isEmpty()) {
            auto* s2 = new QLabel(d.subtitle2, card);
            s2->setStyleSheet("color:rgba(255,255,255,0.62);font-size:10.5px;background:transparent;border:none;");
            vl->addWidget(s2);
        }
        hl->addLayout(vl, 1);

        QString devId = d.id;
        connect(card, &QPushButton::clicked, this, [this, devId]() {
            m_selectedId = devId;
            rebuildSidebarCards();
            updateDetailPanel();
        });
        m_sidebarLayout->addWidget(card);
    }
    m_sidebarLayout->addStretch();
}

void Win11PerformanceWidget::updateDetailPanel() {
    const PerfDeviceMetric* cur = nullptr;
    for (const auto& d : m_devices) {
        if (d.id == m_selectedId) { cur = &d; break; }
    }
    if (!cur && !m_devices.isEmpty()) cur = &m_devices.first();
    if (!cur) return;

    m_detTitleLbl->setText(cur->title);
    m_detModelLbl->setText(cur->fullModel);
    m_detAxisLeftLbl->setText(cur->yAxisTopLeft);
    m_detAxisRightLbl->setText(cur->yAxisTopRight);
    m_mainGraph->setData(cur->history, cur->history2, cur->accent);

    // Левая нижняя сетка крупных чисел
    while (QLayoutItem* it = m_bigStatsGrid->takeAt(0)) {
        if (QWidget* w = it->widget()) { w->hide(); w->deleteLater(); }
        delete it;
    }
    const int cols = 3;
    for (int i = 0; i < cur->bigStats.size(); ++i) {
        auto* box = new QWidget(m_bigStatsHost);
        auto* bl = new QVBoxLayout(box);
        bl->setContentsMargins(0, 0, 0, 0);
        bl->setSpacing(1);
        auto* cap = new QLabel(cur->bigStats[i].first, box);
        cap->setStyleSheet("color:rgba(255,255,255,0.62);font-size:11px;");
        auto* val = new QLabel(cur->bigStats[i].second, box);
        val->setStyleSheet("color:#FFFFFF;font-size:20px;font-weight:500;");
        bl->addWidget(cap);
        bl->addWidget(val);
        m_bigStatsGrid->addWidget(box, i / cols, i % cols);
    }

    // Правая нижняя таблица характеристик
    while (QLayoutItem* it = m_specsGrid->takeAt(0)) {
        if (QWidget* w = it->widget()) { w->hide(); w->deleteLater(); }
        delete it;
    }
    for (int i = 0; i < cur->specRows.size(); ++i) {
        auto* k = new QLabel(cur->specRows[i].first, m_specsHost);
        k->setStyleSheet("color:rgba(255,255,255,0.62);font-size:11.5px;");
        auto* v = new QLabel(cur->specRows[i].second, m_specsHost);
        v->setStyleSheet("color:#FFFFFF;font-size:11.5px;font-weight:500;");
        m_specsGrid->addWidget(k, i, 0, Qt::AlignLeft);
        m_specsGrid->addWidget(v, i, 1, Qt::AlignLeft);
    }
}

void Win11PerformanceWidget::openRunNewTaskDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle("Создание задачи");
    dlg.resize(440, 170);
    dlg.setStyleSheet(
        "QDialog{background:#181B24;color:#FFFFFF;}"
        "QLineEdit{background:rgba(255,255,255,0.08);color:#FFFFFF;border:1px solid rgba(255,255,255,0.18);border-radius:6px;padding:6px 8px;font-size:12px;}"
        "QPushButton{background:rgba(255,255,255,0.09);color:#FFFFFF;border:1px solid rgba(255,255,255,0.16);border-radius:6px;padding:6px 12px;font-size:12px;}"
        "QPushButton:hover{background:rgba(96,205,255,0.24);}"
    );
    auto* vl = new QVBoxLayout(&dlg);
    vl->addWidget(new QLabel("Введите имя программы, папки, документа или ресурса Интернета:", &dlg));
    auto* row = new QHBoxLayout();
    auto* edit = new QLineEdit(&dlg);
    edit->setPlaceholderText("Например: cmd, explorer, msconfig, notepad...");
    auto* browseBtn = new QPushButton("Обзор...", &dlg);
    row->addWidget(edit, 1);
    row->addWidget(browseBtn);
    vl->addLayout(row);

    auto* chkAdmin = new QCheckBox("Создать задачу с правами администратора", &dlg);
    chkAdmin->setStyleSheet("color:#E2E8F0;font-size:12px;");
    vl->addWidget(chkAdmin);

    auto* btns = new QHBoxLayout();
    auto* okBtn = new QPushButton("ОК", &dlg);
    okBtn->setStyleSheet("QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:6px;padding:6px 18px;font-weight:700;}");
    auto* cancelBtn = new QPushButton("Отмена", &dlg);
    btns->addStretch();
    btns->addWidget(okBtn);
    btns->addWidget(cancelBtn);
    vl->addLayout(btns);

    connect(browseBtn, &QPushButton::clicked, &dlg, [&]() {
        QString f = QFileDialog::getOpenFileName(&dlg, "Выберите программу", "", "Программы (*.exe *.bat *.cmd *.msc);;Все файлы (*.*)");
        if (!f.isEmpty()) edit->setText(QDir::toNativeSeparators(f));
    });
    connect(okBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);

    if (dlg.exec() == QDialog::Accepted) {
        QString cmd = edit->text().trimmed();
        if (cmd.isEmpty()) return;
        std::wstring wCmd = cmd.toStdWString();
        ShellExecuteW(nullptr, chkAdmin->isChecked() ? L"runas" : L"open", wCmd.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}
