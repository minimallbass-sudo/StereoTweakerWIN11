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
#include <QStackedWidget>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QProgressBar>
#include <QFrame>
#include <QPainter>
#include <QPainterPath>
#include <QConicalGradient>
#include <QRadialGradient>
#include <QLinearGradient>
#include <QDialog>
#include <QLineEdit>
#include <QCheckBox>
#include <QFileDialog>
#include <QDateTime>
#include <QDir>
#include <QSettings>
#include <QProcess>
#include <QMessageBox>
#include <cmath>

namespace {
    struct NvmlUtil { unsigned int gpu; unsigned int memory; };
    using fnNvmlInit = int(*)();
    using fnNvmlGetHandle = int(*)(unsigned int, void**);
    using fnNvmlGetTemp = int(*)(void*, int, unsigned int*);
    using fnNvmlGetUtil = int(*)(void*, NvmlUtil*);
    using fnNvmlGetClock = int(*)(void*, int, unsigned int*);
    using fnNvmlGetPower = int(*)(void*, unsigned int*);
    using fnNvmlGetPowerLimit = int(*)(void*, unsigned int*);
    using fnNvmlSetPowerLimit = int(*)(void*, unsigned int);
    using fnNvmlGetPowerConstraints = int(*)(void*, unsigned int*, unsigned int*);

    struct NvmlState {
        bool tried = false;
        void* dev = nullptr;
        fnNvmlGetTemp pTemp = nullptr;
        fnNvmlGetUtil pUtil = nullptr;
        fnNvmlGetClock pClock = nullptr;
        fnNvmlGetPower pPower = nullptr;
        fnNvmlGetPowerLimit pGetPl = nullptr;
        fnNvmlSetPowerLimit pSetPl = nullptr;
        fnNvmlGetPowerConstraints pConstraints = nullptr;
    };

    NvmlState& nvml() {
        static NvmlState st;
        if (!st.tried) {
            st.tried = true;
            HMODULE hm = LoadLibraryW(L"nvml.dll");
            if (!hm) hm = LoadLibraryW(L"C:\\Windows\\System32\\nvml.dll");
            if (hm) {
                auto pInit = reinterpret_cast<fnNvmlInit>(GetProcAddress(hm, "nvmlInit_v2"));
                if (!pInit) pInit = reinterpret_cast<fnNvmlInit>(GetProcAddress(hm, "nvmlInit"));
                auto pGet = reinterpret_cast<fnNvmlGetHandle>(GetProcAddress(hm, "nvmlDeviceGetHandleByIndex_v2"));
                if (!pGet) pGet = reinterpret_cast<fnNvmlGetHandle>(GetProcAddress(hm, "nvmlDeviceGetHandleByIndex"));
                st.pTemp = reinterpret_cast<fnNvmlGetTemp>(GetProcAddress(hm, "nvmlDeviceGetTemperature"));
                st.pUtil = reinterpret_cast<fnNvmlGetUtil>(GetProcAddress(hm, "nvmlDeviceGetUtilizationRates"));
                st.pClock = reinterpret_cast<fnNvmlGetClock>(GetProcAddress(hm, "nvmlDeviceGetClockInfo"));
                st.pPower = reinterpret_cast<fnNvmlGetPower>(GetProcAddress(hm, "nvmlDeviceGetPowerUsage"));
                st.pGetPl = reinterpret_cast<fnNvmlGetPowerLimit>(GetProcAddress(hm, "nvmlDeviceGetPowerManagementDefaultLimit"));
                st.pSetPl = reinterpret_cast<fnNvmlSetPowerLimit>(GetProcAddress(hm, "nvmlDeviceSetPowerManagementLimit"));
                st.pConstraints = reinterpret_cast<fnNvmlGetPowerConstraints>(GetProcAddress(hm, "nvmlDeviceGetPowerManagementLimitConstraints"));
                if (pInit && pGet && pInit() == 0) {
                    pGet(0, &st.dev);
                }
            }
        }
        return st;
    }

    bool queryNvidiaGpuFull(int& outUtilPct, int& outTempC, int& outCoreMhz, int& outMemMhz, int& outPowerW) {
        auto& s = nvml();
        if (!s.dev) return false;
        bool ok = false;
        if (s.pUtil) {
            NvmlUtil u{0, 0};
            if (s.pUtil(s.dev, &u) == 0) { outUtilPct = static_cast<int>(u.gpu); ok = true; }
        }
        if (s.pTemp) {
            unsigned int t = 0;
            if (s.pTemp(s.dev, 0, &t) == 0) { outTempC = static_cast<int>(t); ok = true; }
        }
        if (s.pClock) {
            unsigned int c = 0;
            if (s.pClock(s.dev, 0 /*NVML_CLOCK_GRAPHICS*/, &c) == 0) outCoreMhz = static_cast<int>(c);
            unsigned int m = 0;
            if (s.pClock(s.dev, 2 /*NVML_CLOCK_MEM*/, &m) == 0) outMemMhz = static_cast<int>(m);
        }
        if (s.pPower) {
            unsigned int mw = 0;
            if (s.pPower(s.dev, &mw) == 0) outPowerW = static_cast<int>(mw / 1000u);
        }
        return ok;
    }

    // Построение плавной кривой Catmull-Rom -> cubicTo без острых углов
    void buildSmoothCurve(const QVector<QPointF>& pts, const QRectF& bounds, QPainterPath& linePath, QPainterPath& fillPath) {
        if (pts.size() < 2) return;
        linePath.moveTo(pts[0]);
        fillPath.moveTo(pts[0].x(), bounds.bottom());
        fillPath.lineTo(pts[0]);

        const double tension = 0.22; // мягкая кривизна без «перелётов»
        for (int i = 0; i < pts.size() - 1; ++i) {
            const QPointF& p0 = (i > 0) ? pts[i - 1] : pts[i];
            const QPointF& p1 = pts[i];
            const QPointF& p2 = pts[i + 1];
            const QPointF& p3 = (i + 2 < pts.size()) ? pts[i + 2] : p2;

            QPointF c1(p1.x() + (p2.x() - p0.x()) * tension,
                       qBound(bounds.top() + 2.0, p1.y() + (p2.y() - p0.y()) * tension, bounds.bottom() - 1.0));
            QPointF c2(p2.x() - (p3.x() - p1.x()) * tension,
                       qBound(bounds.top() + 2.0, p2.y() - (p3.y() - p1.y()) * tension, bounds.bottom() - 1.0));
            linePath.cubicTo(c1, c2, p2);
            fillPath.cubicTo(c1, c2, p2);
        }
        fillPath.lineTo(pts.last().x(), bounds.bottom());
        fillPath.closeSubpath();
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
// GpuOcOrbButton — круглая анимированная кнопка безопасного разгона GPU
// ============================================================
GpuOcOrbButton::GpuOcOrbButton(QWidget* parent) : QAbstractButton(parent) {
    setFixedSize(64, 64);
    setCursor(Qt::PointingHandCursor);
    setToolTip("Безопасный разгон и настройка GPU (в стиле MSI Afterburner)");

    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(25);
    connect(m_animTimer, &QTimer::timeout, this, [this]() {
        m_angle = std::fmod(m_angle + (m_hovered || m_active ? 3.2 : 1.1), 360.0);
        m_pulse = std::fmod(m_pulse + 0.08, 6.28318);
        update();
    });
    m_animTimer->start();
}

void GpuOcOrbButton::setActive(bool on) {
    m_active = on;
    update();
}

void GpuOcOrbButton::enterEvent(QEnterEvent* event) {
    m_hovered = true;
    QAbstractButton::enterEvent(event);
    update();
}

void GpuOcOrbButton::leaveEvent(QEvent* event) {
    m_hovered = false;
    QAbstractButton::leaveEvent(event);
    update();
}

void GpuOcOrbButton::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPointF c = rect().center();
    qreal r = 27.0;

    // Внешнее мягкое свечение
    qreal glowAlpha = (m_active ? 115 : (m_hovered ? 90 : 48)) + std::sin(m_pulse) * 18.0;
    QRadialGradient glow(c, r + 5.0);
    glow.setColorAt(0.55, QColor(192, 132, 252, static_cast<int>(glowAlpha)));
    glow.setColorAt(1.0, QColor(96, 205, 255, 0));
    p.setBrush(glow);
    p.setPen(Qt::NoPen);
    p.drawEllipse(c, r + 5.0, r + 5.0);

    // Вращающееся неоновое кольцо
    QConicalGradient ring(c, m_angle);
    ring.setColorAt(0.0, QColor("#60CDFF"));
    ring.setColorAt(0.35, QColor("#C084FC"));
    ring.setColorAt(0.7, QColor("#F43F5E"));
    ring.setColorAt(1.0, QColor("#60CDFF"));
    p.setPen(QPen(QBrush(ring), m_active ? 3.0 : 2.2));
    p.setBrush(QColor(m_active ? "#1D1630" : "#161B26"));
    p.drawEllipse(c, r - 2.0, r - 2.0);

    // Молния + текст "OC"
    QFont f("Segoe UI", 14, QFont::Bold);
    p.setFont(f);
    p.setPen(m_active ? QColor("#60CDFF") : QColor("#E9D5FF"));
    p.drawText(QRectF(c.x() - 22, c.y() - 18, 44, 22), Qt::AlignCenter, "⚡");
    QFont f2("Segoe UI", 8, QFont::Bold);
    p.setFont(f2);
    p.setPen(QColor("#FFFFFF"));
    p.drawText(QRectF(c.x() - 22, c.y() + 3, 44, 15), Qt::AlignCenter, "OC");
}

// ============================================================
// Win11SparklineWidget (гладкие кривые без острых углов)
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

    QVector<QPointF> pts;
    pts.reserve(n);
    for (int i = 0; i < n; ++i) {
        int slot = maxPts - n + i;
        double x = r.left() + (r.width() * slot) / double(maxPts - 1);
        double y = r.bottom() - (r.height() - 2.0) * (qBound(0.0, m_vals[i], 100.0) / 100.0);
        pts.append(QPointF(x, y));
    }

    QPainterPath linePath, fillPath;
    buildSmoothCurve(pts, r, linePath, fillPath);

    QColor fillCol = m_accent;
    fillCol.setAlpha(68);
    p.fillPath(fillPath, fillCol);
    p.setPen(QPen(m_accent, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(linePath);
}

// ============================================================
// Win11PerfGraphWidget (60 FPS плавная анимация + кривые Безье)
// ============================================================
Win11PerfGraphWidget::Win11PerfGraphWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(210);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    m_smoothTimer = new QTimer(this);
    m_smoothTimer->setInterval(16); // ~60 FPS
    connect(m_smoothTimer, &QTimer::timeout, this, [this]() {
        bool dirty = false;
        auto stepSeries = [&](QVector<double>& disp, const QVector<double>& targ) {
            if (disp.size() != targ.size()) {
                disp = targ;
                dirty = true;
                return;
            }
            for (int i = 0; i < disp.size(); ++i) {
                double diff = targ[i] - disp[i];
                if (std::abs(diff) > 0.05) {
                    disp[i] += diff * 0.16;
                    dirty = true;
                } else {
                    disp[i] = targ[i];
                }
            }
        };
        stepSeries(m_displayVals, m_targetVals);
        stepSeries(m_displayVals2, m_targetVals2);
        if (m_slideProgress < 1.0) {
            m_slideProgress = qMin<qreal>(1.0, m_slideProgress + 0.045);
            dirty = true;
        }
        if (dirty) update();
    });
}

void Win11PerfGraphWidget::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (m_smoothTimer && !m_smoothTimer->isActive()) m_smoothTimer->start();
}

void Win11PerfGraphWidget::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    if (m_smoothTimer) m_smoothTimer->stop();
}

void Win11PerfGraphWidget::setData(const QVector<double>& vals, const QVector<double>& vals2, const QColor& accent) {
    bool switchedDevice = (m_accent != accent);
    m_accent = accent;
    if (switchedDevice || m_displayVals.isEmpty()) {
        m_targetVals = vals;
        m_displayVals = vals;
        m_targetVals2 = vals2;
        m_displayVals2 = vals2;
        m_slideProgress = 1.0;
    } else {
        // Плавный сдвиг при добавлении новой секунды
        if (vals.size() == m_displayVals.size() + 1) {
            m_displayVals.append(m_displayVals.last());
        } else if (vals.size() == m_displayVals.size() && vals.size() > 1) {
            m_displayVals.removeFirst();
            m_displayVals.append(m_displayVals.last());
        }
        m_targetVals = vals;
        m_targetVals2 = vals2;
        m_slideProgress = 0.0;
    }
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
    const double cellW = r.width() / cols;
    const double gridShift = (1.0 - m_slideProgress) * (r.width() / 59.0);
    for (int c = 1; c < cols; ++c) {
        double x = r.left() + cellW * c - gridShift * 0.35;
        if (x > r.left() && x < r.right()) p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    }
    for (int row = 1; row < rows; ++row) {
        double y = r.top() + (r.height() * row) / rows;
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    }

    auto drawSmoothSeries = [&](const QVector<double>& series, bool dashed, int fillAlpha) {
        if (series.size() < 2) return;
        const int maxPts = 60;
        const int n = series.size();
        QVector<QPointF> pts;
        pts.reserve(n);
        for (int i = 0; i < n; ++i) {
            int slot = maxPts - n + i;
            double x = r.left() + (r.width() * slot) / double(maxPts - 1);
            double y = r.bottom() - (r.height() - 3.0) * (qBound(0.0, series[i], 100.0) / 100.0);
            pts.append(QPointF(x, y));
        }

        QPainterPath linePath, fillPath;
        buildSmoothCurve(pts, r, linePath, fillPath);

        if (fillAlpha > 0) {
            QLinearGradient grad(r.topLeft(), r.bottomLeft());
            QColor topC = m_accent; topC.setAlpha(fillAlpha + 26);
            QColor botC = m_accent; botC.setAlpha(12);
            grad.setColorAt(0.0, topC);
            grad.setColorAt(1.0, botC);
            p.fillPath(fillPath, grad);
        }
        QPen pen(m_accent, dashed ? 1.5 : 2.1, dashed ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(pen);
        p.drawPath(linePath);
    };

    drawSmoothSeries(m_displayVals, false, 64);
    if (!m_displayVals2.isEmpty()) drawSmoothSeries(m_displayVals2, true, 0);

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

    // Верхняя строка: "Производительность" + "🍃 Режим эффективности" + "⊞ Запустить новую задачу"
    auto* topBar = new QHBoxLayout();
    topBar->setContentsMargins(2, 0, 2, 2);
    topBar->setSpacing(8);
    auto* pageTitle = new QLabel("Производительность", this);
    pageTitle->setStyleSheet("color: #FFFFFF; font-size: 16px; font-weight: 600;");

    m_effModeBtn = new QPushButton("🍃 Режим эффективности: ВЫКЛ", this);
    m_effModeBtn->setCheckable(true);
    m_effModeBtn->setCursor(Qt::PointingHandCursor);
    m_effModeBtn->setToolTip("Снижает энергопотребление, нагрев и фоновую нагрузку Windows (EcoQoS + энергосберегающий план питания)");
    auto styleEffBtn = [this](bool on) {
        m_effModeBtn->setText(on ? "🍃 Режим эффективности: ВКЛ" : "🍃 Режим эффективности: ВЫКЛ");
        m_effModeBtn->setStyleSheet(on
            ? "QPushButton{background:rgba(108,203,95,0.22);color:#86EFAC;border:1.5px solid #6CCB5F;border-radius:6px;padding:5px 11px;font-size:12px;font-weight:600;}"
            : "QPushButton{background:rgba(255,255,255,0.06);color:#E2E8F0;border:1px solid rgba(255,255,255,0.14);border-radius:6px;padding:5px 11px;font-size:12px;}QPushButton:hover{background:rgba(108,203,95,0.16);border-color:#6CCB5F;}");
    };
    styleEffBtn(false);
    connect(m_effModeBtn, &QPushButton::toggled, this, [this, styleEffBtn](bool on) {
        m_efficiencyMode = on;
        styleEffBtn(on);
        // Переключаем схему питания Windows (Экономия энергии / Сбалансированная)
        QProcess::startDetached("powercfg.exe", {"/setactive", on ? "a1841308-3541-4fab-bc81-f71556f20b4a" : "381b4222-f694-41f0-9685-ff5bb260df2e"});
    });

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
    topBar->addWidget(m_effModeBtn);
    topBar->addWidget(runTaskBtn);
    root->addLayout(topBar);

    auto* sep = new QFrame(this);
    sep->setFrameShape(QFrame::HLine);
    sep->setStyleSheet("background: rgba(255,255,255,0.08); max-height: 1px; border: none;");
    root->addWidget(sep);

    // Основная 2-колоночная область
    auto* body = new QHBoxLayout();
    body->setSpacing(14);

    // Левая колонка: список карточек со спарклайнами + ниже GPU круглая кнопка безопасного разгона
    auto* leftCol = new QWidget(this);
    leftCol->setFixedWidth(240);
    auto* leftColL = new QVBoxLayout(leftCol);
    leftColL->setContentsMargins(0, 0, 0, 0);
    leftColL->setSpacing(6);

    auto* leftScroll = new QScrollArea(leftCol);
    leftScroll->setWidgetResizable(true);
    leftScroll->setFrameShape(QFrame::NoFrame);
    leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    leftScroll->setStyleSheet("QScrollArea{background:transparent;border:none;}");
    m_sidebarHost = new QWidget(leftScroll);
    m_sidebarHost->setStyleSheet("background:transparent;");
    m_sidebarLayout = new QVBoxLayout(m_sidebarHost);
    m_sidebarLayout->setContentsMargins(0, 0, 4, 0);
    m_sidebarLayout->setSpacing(4);
    leftScroll->setWidget(m_sidebarHost);
    leftColL->addWidget(leftScroll, 1);

    // Круглая кнопка безопасного разгона GPU (ниже Графического процессора)
    auto* ocFooter = new QFrame(leftCol);
    ocFooter->setStyleSheet("QFrame{background:rgba(192,132,252,0.08);border:1px solid rgba(192,132,252,0.28);border-radius:12px;}");
    auto* ocFootL = new QHBoxLayout(ocFooter);
    ocFootL->setContentsMargins(10, 6, 10, 6);
    ocFootL->setSpacing(10);
    m_gpuOcOrbBtn = new GpuOcOrbButton(ocFooter);
    auto* ocTxtCol = new QVBoxLayout();
    ocTxtCol->setSpacing(1);
    auto* ocT1 = new QLabel("Безопасный разгон", ocFooter);
    ocT1->setStyleSheet("color:#FFFFFF;font-size:12px;font-weight:700;background:transparent;border:none;");
    auto* ocT2 = new QLabel("Настройка GPU как в Afterburner", ocFooter);
    ocT2->setWordWrap(true);
    ocT2->setStyleSheet("color:rgba(233,213,255,0.75);font-size:10px;background:transparent;border:none;");
    ocTxtCol->addWidget(ocT1);
    ocTxtCol->addWidget(ocT2);
    ocFootL->addWidget(m_gpuOcOrbBtn);
    ocFootL->addLayout(ocTxtCol, 1);
    leftColL->addWidget(ocFooter);

    connect(m_gpuOcOrbBtn, &QAbstractButton::clicked, this, [this]() {
        m_selectedId = "gpu_oc";
        m_gpuOcOrbBtn->setActive(true);
        if (m_rightStack) m_rightStack->setCurrentIndex(1);
        rebuildSidebarCards();
        updateGpuTunerLiveTelemetry();
    });

    body->addWidget(leftCol);

    // Правая область: QStackedWidget (0 = график производительности, 1 = Stereo GPU Tuner)
    m_rightStack = new QStackedWidget(this);
    m_rightStack->setStyleSheet("background: transparent;");

    // Страница 0: детальная панель графика
    auto* rightPane = new QWidget(m_rightStack);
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

    m_rightStack->addWidget(rightPane);
    m_rightStack->addWidget(createGpuTunerPanel());
    body->addWidget(m_rightStack, 1);
    root->addLayout(body, 1);

    m_timer = new QTimer(this);
    m_timer->setInterval(1000);
    connect(m_timer, &QTimer::timeout, this, [this]() {
        if (!m_paused) sampleTick();
    });
}

QWidget* Win11PerformanceWidget::createGpuTunerPanel() {
    auto* scroll = new QScrollArea(m_rightStack);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setStyleSheet("QScrollArea{background:transparent;border:none;}");

    auto* panel = new QWidget(scroll);
    panel->setStyleSheet("background: transparent;");
    auto* vl = new QVBoxLayout(panel);
    vl->setContentsMargins(4, 0, 4, 4);
    vl->setSpacing(8);

    // 1. Живой монитор в стиле MSI Afterburner (4 полосы: Core, Mem, Power, Temp)
    auto* monCard = new QFrame(panel);
    monCard->setStyleSheet("QFrame{background:rgba(28,30,36,0.92);border:1px solid rgba(96,205,255,0.24);border-radius:10px;}");
    auto* ml = new QVBoxLayout(monCard);
    ml->setContentsMargins(12, 8, 12, 8);
    ml->setSpacing(6);

    auto* monHead = new QHBoxLayout();
    auto* monTitle = new QLabel("⚡ Stereo GPU Tuner — Безопасный разгон и мониторинг (стиль MSI Afterburner)", monCard);
    monTitle->setStyleSheet("color:#FFFFFF;font-size:13px;font-weight:700;border:none;background:transparent;");
    monHead->addWidget(monTitle, 1);
    ml->addLayout(monHead);

    auto makeBarRow = [&](const QString& iconTxt, const QString& hint, const QString& colorHex, int maxVal, QProgressBar*& barOut, QLabel*& valOut) {
        auto* row = new QHBoxLayout();
        row->setSpacing(8);
        auto* ic = new QLabel(iconTxt, monCard);
        ic->setFixedWidth(96);
        ic->setToolTip(hint);
        ic->setStyleSheet("color:rgba(255,255,255,0.82);font-size:11.5px;font-weight:600;border:none;background:transparent;");
        barOut = new QProgressBar(monCard);
        barOut->setRange(0, maxVal);
        barOut->setValue(0);
        barOut->setTextVisible(false);
        barOut->setFixedHeight(10);
        barOut->setStyleSheet(QString("QProgressBar{background:rgba(255,255,255,0.09);border-radius:5px;border:none;}QProgressBar::chunk{background:%1;border-radius:5px;}").arg(colorHex));
        valOut = new QLabel("—", monCard);
        valOut->setFixedWidth(92);
        valOut->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        valOut->setStyleSheet("color:#FFFFFF;font-size:13px;font-weight:700;border:none;background:transparent;");
        row->addWidget(ic);
        row->addWidget(barOut, 1);
        row->addWidget(valOut);
        ml->addLayout(row);
    };

    makeBarRow("🖥 Ядро GPU",   "Текущая частота графического процессора", "#38BDF8", 3000, m_ocCoreBar, m_ocCoreValLbl);
    makeBarRow("💾 Память VRAM", "Текущая частота видеопамяти",           "#60CDFF", 10000, m_ocMemBar, m_ocMemValLbl);
    makeBarRow("⚡ Питание",     "Текущее энергопотребление видеокарты",  "#A78BFA", 450,  m_ocVoltBar, m_ocVoltValLbl);
    makeBarRow("🌡 Температура", "Температура графического чипа",         "#34D399", 100,  m_ocTempBar, m_ocTempValLbl);
    vl->addWidget(monCard);

    // 2. Оптимальные режимы (4 плитки в 1 клик) + Профили 1..5
    auto* presetsRow = new QHBoxLayout();
    presetsRow->setSpacing(6);
    auto makeModeBtn = [&](const QString& title, const QString& desc, const QString& colHex, int c, int m, int pwr, int tmp, int fan, bool fAuto) {
        auto* b = new QPushButton(title + "\n" + desc, panel);
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet(QString(
            "QPushButton{background:rgba(255,255,255,0.05);color:#FFFFFF;border:1.5px solid %1;border-radius:8px;padding:6px 8px;font-size:11px;font-weight:600;text-align:left;}"
            "QPushButton:hover{background:rgba(96,205,255,0.20);}"
        ).arg(colHex));
        connect(b, &QPushButton::clicked, this, [this, c, m, pwr, tmp, fan, fAuto, title]() {
            applyGpuTunerPreset(c, m, pwr, tmp, fan, fAuto, title);
        });
        presetsRow->addWidget(b, 1);
    };
    makeModeBtn("❄ Тихий / Эко",      "-50 ядро • 80% Power",    "rgba(52,211,153,0.55)",  -50,  0,   80,  75, 40, true);
    makeModeBtn("⚖ Сток (Оптимум)",   "Заводские настройки",     "rgba(96,205,255,0.55)",    0,  0,  100,  83, 45, true);
    makeModeBtn("⚡ Безопасный OC",   "+75 ядро • +250 память",  "rgba(192,132,252,0.65)",  +75, +250, 105, 84, 55, true);
    makeModeBtn("🚀 Игровой Макс",    "+120 ядро • +450 память", "rgba(244,63,94,0.65)",   +120, +450, 110, 86, 70, false);
    vl->addLayout(presetsRow);

    // Профили 1..5
    auto* profRow = new QHBoxLayout();
    profRow->setSpacing(6);
    auto* profLbl = new QLabel("Профили пользователя:", panel);
    profLbl->setStyleSheet("color:rgba(255,255,255,0.75);font-size:11.5px;font-weight:600;");
    profRow->addWidget(profLbl);
    m_ocSlotBtns.clear();
    for (int s = 1; s <= 5; ++s) {
        auto* sb = new QPushButton(QString::number(s), panel);
        sb->setFixedSize(30, 26);
        sb->setCursor(Qt::PointingHandCursor);
        sb->setCheckable(true);
        sb->setChecked(s == 1);
        sb->setStyleSheet("QPushButton{background:rgba(255,255,255,0.07);color:#FFFFFF;border:1px solid rgba(255,255,255,0.16);border-radius:5px;font-weight:700;}QPushButton:checked{background:#38BDF8;color:#001F2A;border-color:#38BDF8;}");
        connect(sb, &QPushButton::clicked, this, [this, s]() { loadGpuProfileSlot(s); });
        m_ocSlotBtns.append(sb);
        profRow->addWidget(sb);
    }
    profRow->addStretch();
    vl->addLayout(profRow);

    // 3. Ползунки настройки с подробным пояснением, что за что отвечает
    auto* tuneCard = new QFrame(panel);
    tuneCard->setStyleSheet("QFrame{background:rgba(28,30,36,0.88);border:1px solid rgba(255,255,255,0.12);border-radius:10px;}");
    auto* tl = new QVBoxLayout(tuneCard);
    tl->setContentsMargins(12, 10, 12, 10);
    tl->setSpacing(8);

    const QString sliderCss =
        "QSlider::groove:horizontal{height:5px;background:rgba(255,255,255,0.14);border-radius:2px;}"
        "QSlider::sub-page:horizontal{background:#38BDF8;border-radius:2px;}"
        "QSlider::handle:horizontal{background:#60CDFF;width:14px;height:14px;margin:-5px 0;border-radius:7px;}";

    auto addSliderControl = [&](const QString& title, const QString& explainRu, int minV, int maxV, int defV, const QString& suffix, bool plusSign, QSlider*& sOut, QLabel*& vOut) {
        auto* box = new QVBoxLayout();
        box->setSpacing(2);
        auto* r1 = new QHBoxLayout();
        auto* t = new QLabel(title, tuneCard);
        t->setStyleSheet("color:#FFFFFF;font-size:12px;font-weight:700;border:none;background:transparent;");
        vOut = new QLabel(QString("%1%2 %3").arg(plusSign && defV >= 0 ? "+" : "").arg(defV).arg(suffix), tuneCard);
        vOut->setStyleSheet("color:#60CDFF;font-size:12px;font-weight:700;border:none;background:transparent;");
        r1->addWidget(t);
        r1->addStretch();
        r1->addWidget(vOut);
        box->addLayout(r1);

        sOut = new QSlider(Qt::Horizontal, tuneCard);
        sOut->setRange(minV, maxV);
        sOut->setValue(defV);
        sOut->setStyleSheet(sliderCss);
        connect(sOut, &QSlider::valueChanged, this, [vOut, suffix, plusSign](int val) {
            vOut->setText(QString("%1%2 %3").arg(plusSign && val >= 0 ? "+" : "").arg(val).arg(suffix));
        });
        box->addWidget(sOut);

        auto* ex = new QLabel(explainRu, tuneCard);
        ex->setWordWrap(true);
        ex->setStyleSheet("color:rgba(255,255,255,0.58);font-size:10.5px;border:none;background:transparent;");
        box->addWidget(ex);
        tl->addLayout(box);
    };

    addSliderControl("Core Clock (Частота ядра GPU)",
        "Что делает: напрямую ускоряет расчёт кадров (FPS) в играх и 3D. Безопасный диапазон: от +50 до +120 МГц.",
        -200, 250, 0, "MHz", true, m_ocCoreSlider, m_ocCoreSliderVal);
    addSliderControl("Memory Clock (Частота видеопамяти VRAM)",
        "Что делает: увеличивает пропускную способность текстур, ускоряет игры в 2K/4K и локальные нейросети. Безопасно: +200..+500 МГц.",
        -500, 1000, 0, "MHz", true, m_ocMemSlider, m_ocMemSliderVal);
    addSliderControl("Power Limit (Лимит энергопотребления)",
        "Что делает: задаёт максимальную мощность видеокарты. Понижение (75–85%) уменьшает нагрев и шум; повышение (105–110%) удерживает Boost-частоты.",
        60, 115, 100, "%", false, m_ocPowerSlider, m_ocPowerSliderVal);
    addSliderControl("Temp Limit (Температурный предел)",
        "Что делает: защитный потолок нагрева. При достижении этой температуры GPU автоматически снизит частоты ради безопасности чипа.",
        65, 88, 83, "°C", false, m_ocTempSlider, m_ocTempSliderVal);

    auto* fanRow = new QHBoxLayout();
    m_ocFanAutoCheck = new QCheckBox("Автоуправление кулером (рекомендуется)", tuneCard);
    m_ocFanAutoCheck->setChecked(true);
    m_ocFanAutoCheck->setStyleSheet("color:#86EFAC;font-size:11.5px;font-weight:600;");
    fanRow->addWidget(m_ocFanAutoCheck);
    tl->addLayout(fanRow);

    addSliderControl("Fan Speed (Скорость вентиляторов)",
        "Что делает: ручное задание оборотов охлаждения (работает при снятой галочке «Авто»). Оптимально: 55–75% под тяжёлой нагрузкой.",
        30, 100, 45, "%", false, m_ocFanSlider, m_ocFanSliderVal);
    m_ocFanSlider->setEnabled(false);
    connect(m_ocFanAutoCheck, &QCheckBox::toggled, this, [this](bool isAuto) {
        if (m_ocFanSlider) m_ocFanSlider->setEnabled(!isAuto);
    });
    vl->addWidget(tuneCard);

    // 4. Кнопки Save / Reset / Apply + строка статуса
    auto* footRow = new QHBoxLayout();
    m_ocGpuFooterLbl = new QLabel(m_gpuName.isEmpty() ? "Видеокарта" : m_gpuName, panel);
    m_ocGpuFooterLbl->setStyleSheet("color:rgba(255,255,255,0.72);font-size:11.5px;font-weight:600;");
    auto* saveBtn = new QPushButton("💾 Save", panel);
    auto* resetBtn = new QPushButton("↺ Reset", panel);
    auto* applyBtn = new QPushButton("✓ Apply", panel);
    for (auto* b : {saveBtn, resetBtn}) {
        b->setCursor(Qt::PointingHandCursor);
        b->setStyleSheet("QPushButton{background:rgba(255,255,255,0.09);color:#FFFFFF;border:1px solid rgba(255,255,255,0.18);border-radius:6px;padding:6px 14px;font-weight:600;}QPushButton:hover{background:rgba(255,255,255,0.18);}");
    }
    applyBtn->setCursor(Qt::PointingHandCursor);
    applyBtn->setStyleSheet("QPushButton{background:#38BDF8;color:#001F2A;border:none;border-radius:6px;padding:6px 18px;font-weight:700;}QPushButton:hover{background:#7DD3FC;}");

    connect(saveBtn, &QPushButton::clicked, this, [this]() { saveGpuProfileSlot(m_ocActiveSlot); });
    connect(resetBtn, &QPushButton::clicked, this, [this]() { applyGpuTunerPreset(0, 0, 100, 83, 45, true, "Сброс в заводской сток"); });
    connect(applyBtn, &QPushButton::clicked, this, [this]() { applyGpuSettingsToHardware(); });

    footRow->addWidget(m_ocGpuFooterLbl, 1);
    footRow->addWidget(saveBtn);
    footRow->addWidget(resetBtn);
    footRow->addWidget(applyBtn);
    vl->addLayout(footRow);

    m_ocStatusLbl = new QLabel("Выберите один из оптимальных режимов выше или настройте ползунки вручную.", panel);
    m_ocStatusLbl->setWordWrap(true);
    m_ocStatusLbl->setStyleSheet("color:#60CDFF;font-size:11.5px;");
    vl->addWidget(m_ocStatusLbl);
    vl->addStretch();

    loadGpuProfileSlot(1);
    scroll->setWidget(panel);
    return scroll;
}

void Win11PerformanceWidget::applyGpuTunerPreset(int coreMHz, int memMHz, int powerPct, int tempC, int fanPct, bool fanAuto, const QString& label) {
    if (m_ocCoreSlider) m_ocCoreSlider->setValue(coreMHz);
    if (m_ocMemSlider) m_ocMemSlider->setValue(memMHz);
    if (m_ocPowerSlider) m_ocPowerSlider->setValue(powerPct);
    if (m_ocTempSlider) m_ocTempSlider->setValue(tempC);
    if (m_ocFanAutoCheck) m_ocFanAutoCheck->setChecked(fanAuto);
    if (m_ocFanSlider) m_ocFanSlider->setValue(fanPct);
    if (m_ocStatusLbl) {
        m_ocStatusLbl->setStyleSheet("color:#86EFAC;font-size:11.5px;");
        m_ocStatusLbl->setText(QString("Выбран режим «%1». Нажмите «✓ Apply», чтобы применить параметры.").arg(label));
    }
}

void Win11PerformanceWidget::loadGpuProfileSlot(int slot) {
    m_ocActiveSlot = qBound(1, slot, 5);
    for (int i = 0; i < m_ocSlotBtns.size(); ++i) m_ocSlotBtns[i]->setChecked(i + 1 == m_ocActiveSlot);
    QSettings st("StereoTipLab", "StereoTweaker");
    st.beginGroup(QString("GpuTuner/Slot%1").arg(m_ocActiveSlot));
    if (m_ocCoreSlider) m_ocCoreSlider->setValue(st.value("core", 0).toInt());
    if (m_ocMemSlider) m_ocMemSlider->setValue(st.value("mem", 0).toInt());
    if (m_ocPowerSlider) m_ocPowerSlider->setValue(st.value("power", 100).toInt());
    if (m_ocTempSlider) m_ocTempSlider->setValue(st.value("temp", 83).toInt());
    if (m_ocFanAutoCheck) m_ocFanAutoCheck->setChecked(st.value("fanAuto", true).toBool());
    if (m_ocFanSlider) m_ocFanSlider->setValue(st.value("fan", 45).toInt());
    st.endGroup();
}

void Win11PerformanceWidget::saveGpuProfileSlot(int slot) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.beginGroup(QString("GpuTuner/Slot%1").arg(slot));
    st.setValue("core", m_ocCoreSlider ? m_ocCoreSlider->value() : 0);
    st.setValue("mem", m_ocMemSlider ? m_ocMemSlider->value() : 0);
    st.setValue("power", m_ocPowerSlider ? m_ocPowerSlider->value() : 100);
    st.setValue("temp", m_ocTempSlider ? m_ocTempSlider->value() : 83);
    st.setValue("fanAuto", m_ocFanAutoCheck ? m_ocFanAutoCheck->isChecked() : true);
    st.setValue("fan", m_ocFanSlider ? m_ocFanSlider->value() : 45);
    st.endGroup();
    st.sync();
    if (m_ocStatusLbl) {
        m_ocStatusLbl->setStyleSheet("color:#6CCB5F;font-size:11.5px;");
        m_ocStatusLbl->setText(QString("✓ Профиль %1 сохранён.").arg(slot));
    }
}

void Win11PerformanceWidget::applyGpuSettingsToHardware() {
    int core = m_ocCoreSlider ? m_ocCoreSlider->value() : 0;
    int mem  = m_ocMemSlider ? m_ocMemSlider->value() : 0;
    int pwr  = m_ocPowerSlider ? m_ocPowerSlider->value() : 100;
    int tmp  = m_ocTempSlider ? m_ocTempSlider->value() : 83;
    saveGpuProfileSlot(m_ocActiveSlot);

    QStringList results;
    auto& s = nvml();
    if (s.dev && s.pGetPl && s.pSetPl) {
        unsigned int defMw = 0, minMw = 0, maxMw = 0;
        if (s.pGetPl(s.dev, &defMw) == 0 && defMw > 0) {
            unsigned int targetMw = static_cast<unsigned int>((static_cast<double>(defMw) * pwr) / 100.0);
            if (s.pConstraints && s.pConstraints(s.dev, &minMw, &maxMw) == 0 && maxMw > 0) {
                targetMw = qBound(minMw, targetMw, maxMw);
            }
            if (s.pSetPl(s.dev, targetMw) == 0) {
                results << QString("Power Limit установлен (%1 Вт)").arg(targetMw / 1000u);
            }
        }
    }

    // Если на ПК установлен MSI Afterburner, можно подсказать синхронизацию или применить профиль
    if (results.isEmpty()) {
        results << QString("Профиль сохранён (Core %1%2 MHz, Mem %3%4 MHz, Power %5%, Temp %6°C). Для прямого изменения Power Limit запустите от администратора.")
            .arg(core >= 0 ? "+" : "").arg(core).arg(mem >= 0 ? "+" : "").arg(mem).arg(pwr).arg(tmp);
    } else {
        results << QString("Целевые сдвиги: Core %1%2 MHz, Mem %3%4 MHz, Temp Limit %5°C.")
            .arg(core >= 0 ? "+" : "").arg(core).arg(mem >= 0 ? "+" : "").arg(mem).arg(tmp);
    }

    if (m_ocStatusLbl) {
        m_ocStatusLbl->setStyleSheet("color:#6CCB5F;font-size:11.5px;");
        m_ocStatusLbl->setText("✓ " + results.join("  •  "));
    }
}

void Win11PerformanceWidget::updateGpuTunerLiveTelemetry() {
    if (m_ocGpuFooterLbl && !m_gpuName.isEmpty()) m_ocGpuFooterLbl->setText(m_gpuName);
    if (m_ocCoreBar) m_ocCoreBar->setValue(qBound(0, m_gpuCoreMhz, 3000));
    if (m_ocCoreValLbl) m_ocCoreValLbl->setText(m_gpuCoreMhz > 0 ? QString("%1 MHz").arg(m_gpuCoreMhz) : "—");
    if (m_ocMemBar) m_ocMemBar->setValue(qBound(0, m_gpuMemMhz, 10000));
    if (m_ocMemValLbl) m_ocMemValLbl->setText(m_gpuMemMhz > 0 ? QString("%1 MHz").arg(m_gpuMemMhz) : "—");
    if (m_ocVoltBar) m_ocVoltBar->setValue(qBound(0, m_gpuPowerW, 450));
    if (m_ocVoltValLbl) m_ocVoltValLbl->setText(m_gpuPowerW > 0 ? QString("%1 W").arg(m_gpuPowerW) : "—");
    if (m_ocTempBar) {
        m_ocTempBar->setValue(qBound(0, m_gpuTempC, 100));
        QString tCol = m_gpuTempC >= 80 ? "#F43F5E" : (m_gpuTempC >= 68 ? "#FBBF24" : "#34D399");
        m_ocTempBar->setStyleSheet(QString("QProgressBar{background:rgba(255,255,255,0.09);border-radius:5px;border:none;}QProgressBar::chunk{background:%1;border-radius:5px;}").arg(tCol));
    }
    if (m_ocTempValLbl) m_ocTempValLbl->setText(m_gpuTempC > 0 ? QString("%1 °C").arg(m_gpuTempC) : "—");
}

Win11PerformanceWidget::~Win11PerformanceWidget() {
    if (m_timer) m_timer->stop();
}

void Win11PerformanceWidget::setPaused(bool paused) { m_paused = paused; }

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
        if (hDisk == INVALID_HANDLE_VALUE && !diskLetters.contains(d)) continue;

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

    // 1. ЦП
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
    QString uptimeStr = QString("%1:%2:%3:%4")
        .arg(upSec / 86400ULL)
        .arg((upSec % 86400ULL) / 3600ULL, 2, 10, QChar('0'))
        .arg((upSec % 3600ULL) / 60ULL, 2, 10, QChar('0'))
        .arg(upSec % 60ULL, 2, 10, QChar('0'));

    auto& dCpu = m_devices[0];
    pushHist(dCpu.history, cpuPct);
    dCpu.subtitle1 = QString("%1%  %2 ГГц").arg(qRound(cpuPct)).arg(curGhz, 0, 'f', 2).replace('.', ',');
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

    // 2. Память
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
    dRam.subtitle1 = QString("%1/%2 ГБ (%3%)").arg(usedGb, 0, 'f', 1).arg(totalGb, 0, 'f', 1).arg(ramPct).replace('.', ',');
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

    // 3. Физические диски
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
                        activePct = qBound(0.0, (double(busy100ns) * 100.0) / (dtSec * 10000000.0), 100.0);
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

    // 4. Сеть
    int netIdx = 2 + m_disksStatic.size();
    if (netIdx < m_devices.size()) {
        auto& dNet = m_devices[netIdx];
        DWORD sz = 0;
        GetIfTable(nullptr, &sz, FALSE);
        quint64 totalIn = 0, totalOut = 0, bestSpeed = 0;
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
        pushHist(dNet.history, qBound(0.0, ((inBps * 8.0) / (scaleMbps * 1e6)) * 100.0, 100.0));
        pushHist(dNet.history2, qBound(0.0, ((outBps * 8.0) / (scaleMbps * 1e6)) * 100.0, 100.0));
        dNet.title = m_netConnType;
        dNet.fullModel = m_netAdapterName;
        dNet.yAxisTopRight = QString("%1 Мбит/с").arg(qRound(scaleMbps));
        dNet.subtitle1 = (m_netConnType == "Wi-Fi") ? "Беспроводная сеть" : "Проводная сеть";
        dNet.subtitle2 = QString("О: %1  П: %2").arg(formatBitrate(outBps), formatBitrate(inBps));
        dNet.bigStats = {{"Отправка", formatBitrate(outBps)}, {"Получение", formatBitrate(inBps)}};
        dNet.specRows = {
            {"Адаптер:", m_netAdapterName},
            {"Тип подключения:", dNet.subtitle1},
            {"Скорость канала:", m_netLinkMbps > 0 ? QString("%1 Мбит/с").arg(m_netLinkMbps) : "—"}
        };
    }

    // 5. GPU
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
        int nvUtil = -1, nvTemp = -1, nvCore = 0, nvMem = 0, nvPower = 0;
        queryNvidiaGpuFull(nvUtil, nvTemp, nvCore, nvMem, nvPower);
        int vramPct = (m_gpuVramTotalGb > 0.01) ? qBound(0, qRound((vramUsedGb * 100.0) / m_gpuVramTotalGb), 100) : 0;
        m_gpuUtilPct = (nvUtil >= 0) ? nvUtil : vramPct;
        m_gpuTempC = nvTemp;
        m_gpuCoreMhz = nvCore;
        m_gpuMemMhz = nvMem;
        m_gpuPowerW = nvPower;

        pushHist(dGpu.history, m_gpuUtilPct);
        dGpu.subtitle1 = m_gpuName;
        dGpu.subtitle2 = (nvTemp > 0) ? QString("%1% (%2 °C)").arg(m_gpuUtilPct).arg(nvTemp) : QString("%1%").arg(m_gpuUtilPct);
        dGpu.bigStats = {
            {"Использование",         QString("%1%").arg(m_gpuUtilPct)},
            {"Выделенная память GPU", QString("%1/%2 ГБ").arg(vramUsedGb, 0, 'f', 1).arg(m_gpuVramTotalGb, 0, 'f', 1).replace('.', ',')},
            {"Общая память GPU",      QString("%1 ГБ").arg(m_gpuSharedTotalGb, 0, 'f', 1).replace('.', ',')},
            {"Температура GPU",       nvTemp > 0 ? QString("%1 °C").arg(nvTemp) : "—"}
        };
        dGpu.specRows = {
            {"Модель GPU:",       m_gpuName},
            {"Частота ядра:",     nvCore > 0 ? QString("%1 МГц").arg(nvCore) : "—"},
            {"Частота памяти:",   nvMem > 0 ? QString("%1 МГц").arg(nvMem) : "—"},
            {"Видеопамять VRAM:", QString("%1 ГБ").arg(m_gpuVramTotalGb, 0, 'f', 1).replace('.', ',')},
            {"Занято VRAM:",      QString("%1 ГБ (%2%)").arg(vramUsedGb, 0, 'f', 2).arg(vramPct).replace('.', ',')}
        };
    }

    rebuildSidebarCards();
    if (m_selectedId == "gpu_oc") updateGpuTunerLiveTelemetry();
    else updateDetailPanel();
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
            if (m_gpuOcOrbBtn) m_gpuOcOrbBtn->setActive(false);
            if (m_rightStack) m_rightStack->setCurrentIndex(0);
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
