#pragma once
#include <QWidget>
#include <QVector>
#include <QColor>
#include <QString>
#include <QPair>
#include <QTimer>
#include <QAbstractButton>

class QLabel;
class QVBoxLayout;
class QGridLayout;
class QScrollArea;
class QStackedWidget;
class QSlider;
class QProgressBar;
class QPushButton;
class QCheckBox;

struct PerfDeviceMetric {
    QString id;              // "cpu", "ram", "disk_0", "net", "gpu"
    QString title;           // "ЦП", "Память", "Диск 0 (C:)", "Wi-Fi", "Графический процессор"
    QString subtitle1;       // "22% 4,56 ГГц" / "HDD (SATA)" / "Беспроводная сеть" / "NVIDIA GeForce RTX..."
    QString subtitle2;       // "3%" / "О: 40,0 П: 184 кбит/с" / "2% (34 °C)"
    QString fullModel;       // "AMD Ryzen 7 5700X 8-Core Processor"
    QString yAxisTopLeft;    // "Используется %" / "Использование памяти" / "Активное время" / "Пропускная способность"
    QString yAxisTopRight;   // "100%" / "32,0 ГБ" / "100 Мбит/с"
    QColor accent;
    QVector<double> history; // до 60 точек (0..100)
    QVector<double> history2;// опционально 2-я линия (например, отправка/получение)
    QVector<QPair<QString, QString>> bigStats;   // левая нижняя сетка крупных значений
    QVector<QPair<QString, QString>> specRows;   // правая нижняя таблица характеристик
};

// Круглая анимированная кнопка безопасного разгона GPU (ниже карточки GPU)
class GpuOcOrbButton : public QAbstractButton {
    Q_OBJECT
public:
    explicit GpuOcOrbButton(QWidget* parent = nullptr);
    void setActive(bool on);

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    QTimer* m_animTimer = nullptr;
    qreal m_angle = 0.0;
    qreal m_pulse = 0.0;
    bool m_hovered = false;
    bool m_active = false;
};

// Мини-график спарклайн внутри карточки слева (гладкая кривая без острых углов)
class Win11SparklineWidget : public QWidget {
    Q_OBJECT
public:
    explicit Win11SparklineWidget(QWidget* parent = nullptr);
    void setData(const QVector<double>& vals, const QColor& accent);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVector<double> m_vals;
    QColor m_accent = QColor("#38BDF8");
};

// Большой 60-секундный сетчатый график Windows 11 справа (60 FPS плавная анимация + кривые Безье)
class Win11PerfGraphWidget : public QWidget {
    Q_OBJECT
public:
    explicit Win11PerfGraphWidget(QWidget* parent = nullptr);
    void setData(const QVector<double>& vals, const QVector<double>& vals2, const QColor& accent);

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    QVector<double> m_targetVals;
    QVector<double> m_displayVals;
    QVector<double> m_targetVals2;
    QVector<double> m_displayVals2;
    QColor m_accent = QColor("#38BDF8");
    QTimer* m_smoothTimer = nullptr;
    qreal m_slideProgress = 1.0;
};

// Полная вкладка «Производительность» в стиле Диспетчера задач Windows 11 + Stereo GPU Tuner (MSI Afterburner)
class Win11PerformanceWidget : public QWidget {
    Q_OBJECT
public:
    explicit Win11PerformanceWidget(QWidget* parent = nullptr);
    ~Win11PerformanceWidget() override;

    void setPaused(bool paused);
    void refreshNow();

protected:
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void initStaticHardwareInfo();
    void sampleTick();
    void rebuildSidebarCards();
    void updateDetailPanel();
    void openRunNewTaskDialog();
    QWidget* createGpuTunerPanel();
    void updateGpuTunerLiveTelemetry();
    void applyGpuTunerPreset(int coreMHz, int memMHz, int powerPct, int tempC, int fanPct, bool fanAuto, const QString& label);
    void applyGpuSettingsToHardware();
    void loadGpuProfileSlot(int slot);
    void saveGpuProfileSlot(int slot);

    QTimer* m_timer = nullptr;
    bool m_paused = false;
    bool m_hwInited = false;
    bool m_efficiencyMode = false;
    QString m_selectedId = "cpu"; // или "gpu_oc" для панели безопасного разгона

    // Левая панель карточек
    QWidget* m_sidebarHost = nullptr;
    QVBoxLayout* m_sidebarLayout = nullptr;
    GpuOcOrbButton* m_gpuOcOrbBtn = nullptr;
    QPushButton* m_effModeBtn = nullptr;

    // Правая область (переключение между Графиком и Stereo GPU Tuner)
    QStackedWidget* m_rightStack = nullptr;

    // Правая детальная панель (страница 0)
    QLabel* m_detTitleLbl = nullptr;
    QLabel* m_detModelLbl = nullptr;
    QLabel* m_detAxisLeftLbl = nullptr;
    QLabel* m_detAxisRightLbl = nullptr;
    Win11PerfGraphWidget* m_mainGraph = nullptr;
    QWidget* m_bigStatsHost = nullptr;
    QGridLayout* m_bigStatsGrid = nullptr;
    QWidget* m_specsHost = nullptr;
    QGridLayout* m_specsGrid = nullptr;

    // Панель безопасного разгона GPU (страница 1, стиль MSI Afterburner)
    QProgressBar* m_ocCoreBar = nullptr;
    QLabel* m_ocCoreValLbl = nullptr;
    QProgressBar* m_ocMemBar = nullptr;
    QLabel* m_ocMemValLbl = nullptr;
    QProgressBar* m_ocVoltBar = nullptr;
    QLabel* m_ocVoltValLbl = nullptr;
    QProgressBar* m_ocTempBar = nullptr;
    QLabel* m_ocTempValLbl = nullptr;
    QSlider* m_ocCoreSlider = nullptr;
    QLabel* m_ocCoreSliderVal = nullptr;
    QSlider* m_ocMemSlider = nullptr;
    QLabel* m_ocMemSliderVal = nullptr;
    QSlider* m_ocPowerSlider = nullptr;
    QLabel* m_ocPowerSliderVal = nullptr;
    QSlider* m_ocTempSlider = nullptr;
    QLabel* m_ocTempSliderVal = nullptr;
    QSlider* m_ocFanSlider = nullptr;
    QLabel* m_ocFanSliderVal = nullptr;
    QCheckBox* m_ocFanAutoCheck = nullptr;
    QLabel* m_ocStatusLbl = nullptr;
    QLabel* m_ocGpuFooterLbl = nullptr;
    int m_ocActiveSlot = 1;
    QVector<QPushButton*> m_ocSlotBtns;

    QVector<PerfDeviceMetric> m_devices;

    // Кэш аппаратных характеристик
    QString m_cpuName;
    double m_cpuBaseGhz = 0.0;
    int m_cpuSockets = 1;
    int m_cpuCores = 0;
    int m_cpuLogical = 0;
    bool m_cpuVirt = false;
    bool m_cpuHyperV = false;
    QString m_cacheL1, m_cacheL2, m_cacheL3;
    QString m_gpuName;
    double m_gpuVramTotalGb = 0.0;
    double m_gpuSharedTotalGb = 0.0;

    // Живые телеметрические данные GPU (для Afterburner-монитора)
    int m_gpuCoreMhz = 0;
    int m_gpuMemMhz = 0;
    int m_gpuPowerW = 0;
    int m_gpuTempC = 0;
    int m_gpuUtilPct = 0;

    struct DiskStaticInfo {
        int number = 0;
        QString letters;
        QString mediaType;
        QString model;
        double capacityGb = 0.0;
    };
    QVector<DiskStaticInfo> m_disksStatic;

    quint64 m_prevIdle = 0, m_prevKernel = 0, m_prevUser = 0;
    bool m_hasPrevCpu = false;
    quint64 m_prevNetIn = 0, m_prevNetOut = 0;
    qint64 m_prevNetMs = 0;
    QString m_netAdapterName = "Ethernet";
    QString m_netConnType = "Локальная сеть";
    quint64 m_netLinkMbps = 0;

    struct DiskPrevSample {
        quint64 readBytes = 0;
        quint64 writeBytes = 0;
        quint64 readTime = 0;
        quint64 writeTime = 0;
        quint64 idleTime = 0;
        qint64 sampleMs = 0;
        bool valid = false;
    };
    QVector<DiskPrevSample> m_diskPrev;
};
