#pragma once
#include <QString>
#include <QVector>
#include <QIcon>

struct InstalledProgram {
    QString displayName;
    QString publisher;
    QString version;
    QString description;
    QString iconPath;
    QString uninstallString;
    QString installLocation;
    QString regKeyPath;
    bool isHkcu = false;
    int launchCount = 0;
    qint64 lastUsedEpoch = 0;
    QString lastUsedLabel;
};

struct LeftoverItem {
    QString path;
    bool isRegistry = false;
    bool isHkcu = true;
};

struct OrphanProgramCandidate {
    QString name;
    QString folderPath;
    QString mainExePath;
    qint64 sizeBytes = 0;
};

class AppUninstaller {
public:
    static QVector<InstalledProgram> loadInstalledPrograms();
    static QIcon iconForProgram(const InstalledProgram& app);
    static bool runStandardUninstaller(const InstalledProgram& app, QString* errorOut = nullptr);
    static QVector<LeftoverItem> scanLeftovers(const InstalledProgram& app);
    static int cleanLeftovers(const QVector<LeftoverItem>& items, const InstalledProgram& app);

    // Поиск ранее установленных программ (на всех дисках или в выбранной папке) и связывание с системой
    static QVector<OrphanProgramCandidate> scanOrphanedPrograms(const QString& customRootDir = QString());
    static bool registerProgramInSystem(const OrphanProgramCandidate& cand, QString* errorOut = nullptr);

    // Перенос установленной программы на другой диск с сохранением NTFS Junction
    static bool moveProgramToDrive(const InstalledProgram& app, const QString& targetParentDir, QString* reportOut = nullptr);
};