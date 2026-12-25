#pragma once
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

struct DriveSpaceInfo {
    QString rootPath;      // "C:\\"
    QString letter;        // "C:"
    QString volumeLabel;   // "Система", "DATA"
    double totalGb = 0.0;
    double freeGb = 0.0;
    double usedGb = 0.0;
    int usedPercent = 0;
    bool isSystemDrive = false;
};

struct KnownFolderInfo {
    QString id;            // "Desktop", "Downloads", "Documents", "Pictures", "Videos", "Music"
    QString titleRu;       // "Рабочий стол", "Загрузки"...
    QString guidStr;       // GUID FOLDERID_*
    QString currentPath;
    bool isOnSystemDrive = true;
};

struct JunctionMoveRecord {
    QString label;
    QString sourcePath;    // где лежит Junction (напр. C:\LDPlayer)
    QString targetPath;    // куда физически перенесено (напр. D:\Programs\LDPlayer)
    QString movedAt;
    bool junctionValid = false;
};

struct HeavyFolderCandidate {
    QString path;
    QString name;
    double sizeGb = 0.0;
    bool isAlreadyJunction = false;
};

struct OptimaizerSettings {
    QString defaultTargetDrive = "D:\\";
    QString installersTargetDir = "D:\\Installers";
    bool useJunction = true;           // Перенос + NTFS Junction (false = только копия)
    bool removeSourceAfterKnownMove = true;
    bool removeNumberedDuplicates = true;
    bool rollbackOnLock = true;        // Откатить копию, если исходник заблокирован процессом
    int robocopyThreads = 8;           // 2, 4, 8, 16
    int minFreeSpaceReserveGb = 5;     // Минимальный страховочный запас на целевом диске
    QStringList protectedPaths;        // Защищённые пути (нельзя переносить/удалять)
};

class StereoOptimaizerEngine {
public:
    static OptimaizerSettings loadSettings();
    static void saveSettings(const OptimaizerSettings& s);

    static QVector<DriveSpaceInfo> scanDrives();
    static QVector<KnownFolderInfo> scanKnownFolders();
    static QVector<HeavyFolderCandidate> scanHeavyFoldersOnSystemDrive(double minSizeGb = 0.5);

    static bool isProtectedPath(const QString& path, const OptimaizerSettings& s);
    static bool isReparsePoint(const QString& path);
    static double freeSpaceGbForPath(const QString& path);
    static double calculateDirSizeGb(const QString& path, int maxDepth = 4);

    // Перенос стандартной папки Windows с перенаправлением SHSetKnownFolderPath
    static bool migrateKnownFolder(const KnownFolderInfo& folder,
                                   const QString& targetBaseDir,
                                   const OptimaizerSettings& s,
                                   std::function<void(const QString&)> onLog,
                                   QString* errorOut = nullptr);

    // Безопасный перенос произвольной папки через robocopy + NTFS Junction (mklink /J)
    static bool moveFolderWithJunction(const QString& srcPath,
                                       const QString& dstPath,
                                       const OptimaizerSettings& s,
                                       std::function<void(const QString&)> onLog,
                                       QString* errorOut = nullptr);

    // Обратный возврат папки из Junction на исходное место
    static bool restoreJunctionFolder(const JunctionMoveRecord& rec,
                                      const OptimaizerSettings& s,
                                      std::function<void(const QString&)> onLog,
                                      QString* errorOut = nullptr);

    // Умная сортировка установщиков (.exe/.msi) и удаление пронумерованных дубликатов "name (1).exe"
    static bool organizeFiles(const QString& sourceDir,
                              const QString& installersDst,
                              bool dryRun,
                              const OptimaizerSettings& s,
                              std::function<void(const QString&)> onLog,
                              QString* summaryOut = nullptr);

    static QVector<JunctionMoveRecord> loadJunctionRecords();
    static void saveJunctionRecord(const JunctionMoveRecord& rec);
    static void removeJunctionRecord(const QString& sourcePath);
};
