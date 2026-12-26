#pragma once
#include <QWidget>
#include <QVector>
#include <QString>
#include <atomic>

class QComboBox;
class QLabel;
class QTableWidget;
class QPushButton;
class QProgressBar;
class QTabWidget;

struct DiskSmartAttr {
    QString idHex;
    QString name;
    int current = 100;
    int worst = 100;
    int threshold = 0;
    QString rawVal;
    QString status; // "Хорошо", "Внимание", "Критично"
};

struct DiskHealthInfo {
    int diskNumber = 0;
    QString model;
    QString serial;
    QString firmware;
    QString busType;
    QString mediaType;
    QString letters;
    double sizeGb = 0.0;
    quint64 totalLba = 0;
    int logicalSector = 512;
    int physicalSector = 4096;
    int tempC = 0;
    int wearPct = 0;
    int healthPct = 100;
    QString healthStatus = "Хорошо";
    quint64 powerOnHours = 0;
    quint64 readErrors = 0;
    quint64 writeErrors = 0;
    double readTb = 0.0;
    double writtenTb = 0.0;
    QVector<DiskSmartAttr> smartAttrs;
};

// Цветная карта анализа поверхности диска (как в Easy Disk Checker / Victoria)
class DiskSurfaceMapWidget : public QWidget {
    Q_OBJECT
public:
    explicit DiskSurfaceMapWidget(QWidget* parent = nullptr);
    void reset(int totalBlocks);
    void setBlockResult(int idx, int category); // 0=pending, 1=<50ms, 2=<500ms, 3=<1.5s, 4=>1.5s, 5=Error

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVector<quint8> m_blocks;
};

// Полная диагностика дисков: аналог CrystalDiskInfo + CrystalDiskMark + Easy Disk Checker + Acronis Disk Director
class StereoDiskHealthWidget : public QWidget {
    Q_OBJECT
public:
    explicit StereoDiskHealthWidget(QWidget* parent = nullptr);
    ~StereoDiskHealthWidget() override;

    void refreshDisksAsync();

signals:
    void openDriveInTreeRequested(const QString& rootPath);

private:
    void setupUi();
    void displaySelectedDisk();
    void runBenchmarkAsync();
    void runSurfaceScanAsync();
    void stopSurfaceScan();
    void openAcronisToolsAction(const QString& actionId);

    QComboBox* m_diskCombo = nullptr;
    QLabel* m_healthBadgeLbl = nullptr;
    QLabel* m_tempBadgeLbl = nullptr;
    QLabel* m_passportLbl = nullptr;
    QLabel* m_reliabilityLbl = nullptr;
    QTableWidget* m_smartTable = nullptr;

    // Бенчмарк (аналог CrystalDiskMark)
    QProgressBar* m_benchSeqReadBar = nullptr;
    QLabel* m_benchSeqReadLbl = nullptr;
    QProgressBar* m_benchSeqWriteBar = nullptr;
    QLabel* m_benchSeqWriteLbl = nullptr;
    QProgressBar* m_benchRndReadBar = nullptr;
    QLabel* m_benchRndReadLbl = nullptr;
    QProgressBar* m_benchRndWriteBar = nullptr;
    QLabel* m_benchRndWriteLbl = nullptr;
    QPushButton* m_benchStartBtn = nullptr;

    // Анализ поверхности (как на скрине Easy Disk Checker)
    DiskSurfaceMapWidget* m_surfaceMap = nullptr;
    QProgressBar* m_surfProgBar = nullptr;
    QLabel* m_surfStatsLbl = nullptr;
    QPushButton* m_surfStartBtn = nullptr;
    QPushButton* m_surfStopBtn = nullptr;

    QLabel* m_feedbackLbl = nullptr;
    QVector<DiskHealthInfo> m_disks;
    std::atomic_bool m_surfRunning{false};
    std::atomic_bool m_surfCancel{false};
    std::atomic_bool m_benchRunning{false};
};
