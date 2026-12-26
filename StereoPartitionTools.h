#pragma once
#include <QWidget>
#include <QString>
#include <QVector>
#include <functional>
#include <atomic>

struct DiskPartitionInfo {
    int diskNumber = 0;
    int partitionNumber = 0;
    QString driveLetter;       // "C", "D" или пусто
    QString label;
    QString fileSystem;        // "NTFS", "FAT32", "exFAT", "RAW"
    QString partitionStyle;    // "GPT", "MBR"
    QString busType;           // "NVMe", "SATA", "USB"
    QString diskModel;
    double sizeGb = 0.0;
    double freeGb = 0.0;
    double minSizeGb = 0.0;
    double maxSizeGb = 0.0;
    bool isSystem = false;
    bool isBoot = false;
    bool isRemovable = false;
};

struct PhysicalDiskInfo {
    int diskNumber = 0;
    QString friendlyName;
    QString busType;
    QString partitionStyle;
    double sizeGb = 0.0;
    bool isSystem = false;
    bool isRemovable = false;
};

struct DuplicateFileItem {
    QString path;
    QString name;
    quint64 sizeBytes = 0;
    qint64 modifiedMs = 0;
    bool suggestedDelete = false;
    QString aiReason;
};

struct DuplicateGroup {
    QString groupKey;
    QString matchKind; // "Точный SHA-256", "Похожее имя (копия)"
    quint64 sizeBytes = 0;
    QVector<DuplicateFileItem> files;
};

class StereoPartitionEngine {
public:
    using LogFn = std::function<void(const QString& line)>;

    static QVector<DiskPartitionInfo> scanPartitions();
    static QVector<PhysicalDiskInfo> scanPhysicalDisks();

    // Изменение размера тома (сжатие / расширение)
    static bool resizePartitionGb(int diskNum, int partNum, double newSizeGb, LogFn onLog, QString* errOut = nullptr);

    // Безопасное объединение двух томов на одном диске (перенос файлов -> удаление второго -> расширение первого)
    static bool mergePartitions(const DiskPartitionInfo& primary, const DiskPartitionInfo& secondary,
                                const QString& mergeFolderName, LogFn onLog, QString* errOut = nullptr);

    // Конвертация файловой системы (FAT32->NTFS без потери данных, или форматирование в NTFS/exFAT/FAT32)
    static bool convertFileSystem(const QString& driveLetter, const QString& targetFs, bool losslessOnly,
                                  LogFn onLog, QString* errOut = nullptr);

    // Конвертация MBR -> GPT через mbr2gpt.exe
    static bool convertMbrToGpt(int diskNumber, bool validateOnly, LogFn onLog, QString* errOut = nullptr);

    // Перенос ОС Windows на целевой диск (UEFI GPT + копирование системы + bcdboot)
    static bool migrateOsToDisk(int targetDiskNumber, LogFn onLog, QString* errOut = nullptr);

    // Создание загрузочной USB-флешки из ISO-образа (UEFI GPT / Legacy MBR + автосплит install.wim > 4ГБ)
    static bool createBootableUsb(int usbDiskNumber, const QString& isoPath, bool uefiGpt,
                                  LogFn onLog, QString* errOut = nullptr);

    // Многоэтапный поиск дубликатов (SHA-256 + умный поиск копий по имени)
    static QVector<DuplicateGroup> scanDuplicates(const QString& rootDir, int typeFilterIdx,
                                                  quint64 minSizeBytes, bool includeNameCopies,
                                                  std::atomic_bool& cancelFlag, LogFn onProgress);

    // ИИ-анализ найденных дубликатов (работает с локальной LLM и облачными API через AiAssistant)
    static QString analyzeDuplicatesWithAi(QVector<DuplicateGroup>& groups, int aiModeOverride,
                                           QString* providerOut = nullptr);
};

// Готовые UI-вкладки для Stereo Partition Disk:
//  - Тома и разделы (размер, объединение, ФС, MBR->GPT)
//  - Перенос ОС и создание загрузочного носителя (USB)
//  - Расширенный поиск дубликатов (SHA-256 + ИИ)
class StereoPartitionManagersWidget : public QWidget {
    Q_OBJECT
public:
    explicit StereoPartitionManagersWidget(QWidget* parent = nullptr);

    QWidget* createVolumesTab();
    QWidget* createOsAndUsbTab();
    QWidget* createDuplicatesAiTab();

signals:
    void openDriveInTreeRequested(const QString& rootPath);
};
