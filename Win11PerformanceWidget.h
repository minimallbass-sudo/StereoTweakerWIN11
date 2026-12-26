#pragma once
#include <QWidget>
#include <QVector>
#include <QColor>
#include <QString>
#include <QPair>
#include <QTimer>

class QLabel;
class QVBoxLayout;
class QGridLayout;
class QScrollArea;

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

// Мини-график спарклайн внутри карточки слева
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

// Большой 60-секундный сетчатый график Windows 11 справа
class Win11PerfGraphWidget : public QWidget {
    Q_OBJECT
public:
    explicit Win11PerfGraphWidget(QWidget* parent = nullptr);
    void setData(const QVector<double>& vals, const QVector<double>& vals2, const QColor& accent);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVector<double> m_vals;
    QVector<double> m_vals2;
    QColor m_accent = QColor("#38BDF8");
};

// Полная вкладка «Производительность» в стиле Диспетчера задач Windows 11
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

    QTimer* m_timer = nullptr;
    bool m_paused = false;
    bool m_hwInited = false;
    QString m_selectedId = "cpu";

    // Левая панель карточек
    QWidget* m_sidebarHost = nullptr;
    QVBoxLayout* m_sidebarLayout = nullptr;

    // Правая детальная панель
    QLabel* m_detTitleLbl = nullptr;
    QLabel* m_detModelLbl = nullptr;
    QLabel* m_detAxisLeftLbl = nullptr;
    QLabel* m_detAxisRightLbl = nullptr;
    Win11PerfGraphWidget* m_mainGraph = nullptr;
    QWidget* m_bigStatsHost = nullptr;
    QGridLayout* m_bigStatsGrid = nullptr;
    QWidget* m_specsHost = nullptr;
    QGridLayout* m_specsGrid = nullptr;

    QVector<PerfDeviceMetric> m_devices;

    // Кэш аппаратных характеристик (один раз при старте)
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

    struct DiskStaticInfo {
        int number = 0;
        QString letters;    // "(C:)"
        QString mediaType;  // "SSD (NVMe)", "SSD (SATA)", "HDD (SATA)"
        QString model;
        double capacityGb = 0.0;
    };
    QVector<DiskStaticInfo> m_disksStatic;

    // Для дельт счётчиков (CPU, сеть, диски)
    quint64 m_prevIdle = 0, m_prevKernel = 0, m_prevUser = 0;
    bool m_hasPrevCpu = false;
    quint64 m_prevNetIn = 0, m_prevNetOut = 0;
    qint64 m_prevNetMs = 0;
    QString m_netAdapterName = "Ethernet";
    QString m_netConnType = "Локальная сеть";
    QString m_netIp = "—";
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
