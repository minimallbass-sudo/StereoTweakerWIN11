#include "StereoOptimaizerEngine.h"
#include "AppLogger.h"

#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QDateTime>
#include <QRegularExpression>
#include <algorithm>

namespace {
    QString normalizePath(const QString& p) {
        QString n = QDir::toNativeSeparators(QDir::cleanPath(p.trimmed()));
        while (n.size() > 3 && n.endsWith('\\')) n.chop(1);
        return n;
    }

    QString getKnownFolderPathByGuid(const GUID& rfid) {
        PWSTR path = nullptr;
        QString out;
        if (SUCCEEDED(SHGetKnownFolderPath(rfid, 0, nullptr, &path)) && path) {
            out = QDir::toNativeSeparators(QString::fromWCharArray(path));
            CoTaskMemFree(path);
        }
        return out;
    }

    bool guidFromString(const QString& s, GUID* out) {
        if (!out) return false;
        QString braced = s.trimmed();
        if (!braced.startsWith('{')) braced = "{" + braced + "}";
        return SUCCEEDED(CLSIDFromString(braced.toStdWString().c_str(), out));
    }

    int runRobocopy(const QString& src, const QString& dst, int threads, const QStringList& extraExcludeDirs = {}) {
        QStringList args = {
            src, dst,
            "/E", "/COPY:DAT", "/DCOPY:DAT", "/XJ",
            "/R:1", "/W:1",
            QString("/MT:%1").arg(qBound(1, threads, 16)),
            "/NFL", "/NDL", "/NJH", "/NJS", "/NC", "/NS", "/NP"
        };
        if (!extraExcludeDirs.isEmpty()) {
            args << "/XD";
            for (const QString& d : extraExcludeDirs) args << d;
        }
        QProcess proc;
        proc.start("robocopy.exe", args);
        if (!proc.waitForStarted(5000)) return 16;
        proc.waitForFinished(-1);
        return proc.exitCode();
    }

    QString systemDriveLetter() {
        QString sd = qEnvironmentVariable("SystemDrive");
        return sd.isEmpty() ? QString("C:") : sd.toUpper();
    }
}

OptimaizerSettings StereoOptimaizerEngine::loadSettings() {
    QSettings st("StereoTipLab", "StereoTweaker");
    OptimaizerSettings s;

    // Автовыбор лучшего несистемного диска по умолчанию
    QString bestDrive = "D:\\";
    double bestFree = -1.0;
    for (const auto& d : scanDrives()) {
        if (!d.isSystemDrive && d.freeGb > bestFree) {
            bestFree = d.freeGb;
            bestDrive = d.rootPath;
        }
    }

    s.defaultTargetDrive = st.value("Optimaizer/TargetDrive", bestDrive).toString();
    s.installersTargetDir = st.value("Optimaizer/InstallersDir", bestDrive + "Installers").toString();
    s.useJunction = st.value("Optimaizer/UseJunction", true).toBool();
    s.removeSourceAfterKnownMove = st.value("Optimaizer/RemoveSourceKnown", true).toBool();
    s.removeNumberedDuplicates = st.value("Optimaizer/RemoveNumberedDups", true).toBool();
    s.rollbackOnLock = st.value("Optimaizer/RollbackOnLock", true).toBool();
    s.robocopyThreads = qBound(1, st.value("Optimaizer/Threads", 8).toInt(), 16);
    s.minFreeSpaceReserveGb = qBound(1, st.value("Optimaizer/ReserveGb", 5).toInt(), 100);

    const QStringList defProtected = {
        "C:\\Windows", "C:\\Program Files", "C:\\Program Files (x86)",
        "C:\\ProgramData", "C:\\Users", "C:\\Recovery", "C:\\System Volume Information"
    };
    s.protectedPaths = st.value("Optimaizer/ProtectedPaths", defProtected).toStringList();
    return s;
}

void StereoOptimaizerEngine::saveSettings(const OptimaizerSettings& s) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Optimaizer/TargetDrive", s.defaultTargetDrive);
    st.setValue("Optimaizer/InstallersDir", s.installersTargetDir);
    st.setValue("Optimaizer/UseJunction", s.useJunction);
    st.setValue("Optimaizer/RemoveSourceKnown", s.removeSourceAfterKnownMove);
    st.setValue("Optimaizer/RemoveNumberedDups", s.removeNumberedDuplicates);
    st.setValue("Optimaizer/RollbackOnLock", s.rollbackOnLock);
    st.setValue("Optimaizer/Threads", s.robocopyThreads);
    st.setValue("Optimaizer/ReserveGb", s.minFreeSpaceReserveGb);
    st.setValue("Optimaizer/ProtectedPaths", s.protectedPaths);
    st.sync();
}

QVector<DriveSpaceInfo> StereoOptimaizerEngine::scanDrives() {
    QVector<DriveSpaceInfo> list;
    const QString sysDrv = systemDriveLetter();
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        QString letter = QString(QChar('A' + i)) + ":";
        QString root = letter + "\\";
        UINT type = GetDriveTypeW(root.toStdWString().c_str());
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) continue;

        ULARGE_INTEGER freeAvail{}, totalBytes{}, totalFree{};
        if (!GetDiskFreeSpaceExW(root.toStdWString().c_str(), &freeAvail, &totalBytes, &totalFree)) continue;
        if (totalBytes.QuadPart == 0) continue;

        wchar_t volBuf[128]{};
        GetVolumeInformationW(root.toStdWString().c_str(), volBuf, 128, nullptr, nullptr, nullptr, nullptr, 0);

        DriveSpaceInfo info;
        info.rootPath = root;
        info.letter = letter;
        info.volumeLabel = QString::fromWCharArray(volBuf);
        if (info.volumeLabel.isEmpty()) info.volumeLabel = (letter == sysDrv) ? "Система" : "Локальный диск";
        info.totalGb = static_cast<double>(totalBytes.QuadPart) / (1024.0 * 1024.0 * 1024.0);
        info.freeGb = static_cast<double>(freeAvail.QuadPart) / (1024.0 * 1024.0 * 1024.0);
        info.usedGb = qMax(0.0, info.totalGb - info.freeGb);
        info.usedPercent = qBound(0, static_cast<int>((info.usedGb / info.totalGb) * 100.0 + 0.5), 100);
        info.isSystemDrive = (letter.compare(sysDrv, Qt::CaseInsensitive) == 0);
        list.append(info);
    }
    return list;
}

QVector<KnownFolderInfo> StereoOptimaizerEngine::scanKnownFolders() {
    const QString sysDrv = systemDriveLetter();
    struct Def { QString id; QString title; QString guid; GUID rfid; };
    const QVector<Def> defs = {
        {"Desktop",   "Рабочий стол", "B4BFCC3A-DB2C-424C-B029-7FE99A87C641", FOLDERID_Desktop},
        {"Downloads", "Загрузки",     "374DE290-123F-4565-9164-39C4925E467B", FOLDERID_Downloads},
        {"Documents", "Документы",    "FDD39AD0-238F-46AF-ADB4-6C85480369C7", FOLDERID_Documents},
        {"Pictures",  "Изображения",  "33E28130-4E1E-4676-835A-98395C3BC3BB", FOLDERID_Pictures},
        {"Videos",    "Видео",        "18989B1D-99B5-455B-841C-AB7C74E4DDFC", FOLDERID_Videos},
        {"Music",     "Музыка",       "4BD8D571-6D19-48D3-BE97-422220080E43", FOLDERID_Music}
    };
    QVector<KnownFolderInfo> out;
    for (const auto& d : defs) {
        KnownFolderInfo k;
        k.id = d.id;
        k.titleRu = d.title;
        k.guidStr = d.guid;
        k.currentPath = getKnownFolderPathByGuid(d.rfid);
        k.isOnSystemDrive = k.currentPath.startsWith(sysDrv, Qt::CaseInsensitive);
        out.append(k);
    }
    return out;
}

bool StereoOptimaizerEngine::isReparsePoint(const QString& path) {
    DWORD attr = GetFileAttributesW(normalizePath(path).toStdWString().c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_REPARSE_POINT) != 0);
}

bool StereoOptimaizerEngine::isProtectedPath(const QString& path, const OptimaizerSettings& s) {
    QString norm = normalizePath(path).toLower();
    if (norm.size() <= 3) return true; // корень диска C:\ запрещён
    for (const QString& p : s.protectedPaths) {
        QString pn = normalizePath(p).toLower();
        if (norm == pn) return true;
    }
    return false;
}

double StereoOptimaizerEngine::freeSpaceGbForPath(const QString& path) {
    QString root = normalizePath(path).left(3);
    if (root.size() < 2 || root[1] != ':') return 0.0;
    if (root.size() == 2) root += "\\";
    ULARGE_INTEGER freeAvail{}, totalBytes{}, totalFree{};
    if (!GetDiskFreeSpaceExW(root.toStdWString().c_str(), &freeAvail, &totalBytes, &totalFree)) return 0.0;
    return static_cast<double>(freeAvail.QuadPart) / (1024.0 * 1024.0 * 1024.0);
}

double StereoOptimaizerEngine::calculateDirSizeGb(const QString& path, int maxDepth) {
    if (isReparsePoint(path)) return 0.0;
    qint64 totalBytes = 0;
    int filesCount = 0;
    auto walk = [&](auto& self, const QString& dirPath, int depth) -> void {
        if (depth > maxDepth || filesCount > 25000) return;
        QDir d(dirPath);
        const auto entries = d.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
        for (const QFileInfo& fi : entries) {
            if (fi.isSymLink() || isReparsePoint(fi.absoluteFilePath())) continue;
            if (fi.isDir()) {
                self(self, fi.absoluteFilePath(), depth + 1);
            } else {
                totalBytes += fi.size();
                if (++filesCount > 25000) return;
            }
        }
    };
    walk(walk, path, 0);
    return static_cast<double>(totalBytes) / (1024.0 * 1024.0 * 1024.0);
}

QVector<HeavyFolderCandidate> StereoOptimaizerEngine::scanHeavyFoldersOnSystemDrive(double minSizeGb) {
    QVector<HeavyFolderCandidate> out;
    const QString sysRoot = systemDriveLetter() + "\\";
    const OptimaizerSettings cfg = loadSettings();

    QDir rootDir(sysRoot);
    for (const QFileInfo& fi : rootDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString full = normalizePath(fi.absoluteFilePath());
        if (isProtectedPath(full, cfg)) continue;
        if (fi.fileName().startsWith('$') || fi.fileName().startsWith('.')) continue;

        HeavyFolderCandidate c;
        c.path = full;
        c.name = fi.fileName();
        c.isAlreadyJunction = isReparsePoint(full);
        c.sizeGb = c.isAlreadyJunction ? 0.0 : calculateDirSizeGb(full, 4);
        if (c.isAlreadyJunction || c.sizeGb >= minSizeGb) {
            out.append(c);
        }
    }

    std::sort(out.begin(), out.end(), [](const HeavyFolderCandidate& a, const HeavyFolderCandidate& b) {
        return a.sizeGb > b.sizeGb;
    });
    return out;
}

bool StereoOptimaizerEngine::migrateKnownFolder(const KnownFolderInfo& folder,
                                                const QString& targetBaseDir,
                                                const OptimaizerSettings& s,
                                                std::function<void(const QString&)> onLog,
                                                QString* errorOut) {
    const QString src = normalizePath(folder.currentPath);
    QString base = normalizePath(targetBaseDir);
    if (!base.endsWith('\\')) base += "\\";
    const QString dst = normalizePath(base + folder.id);

    if (src.compare(dst, Qt::CaseInsensitive) == 0) {
        if (onLog) onLog("SKIP " + folder.titleRu + ": уже находится в " + dst);
        return true;
    }

    const double sizeGb = calculateDirSizeGb(src, 5);
    const double freeGb = freeSpaceGbForPath(dst);
    if (freeGb < sizeGb + s.minFreeSpaceReserveGb) {
        QString msg = QString("Недостаточно места на целевом диске для «%1»: нужно ~%2 ГБ (+%3 ГБ запас), свободно %4 ГБ.")
                          .arg(folder.titleRu).arg(sizeGb, 0, 'f', 2).arg(s.minFreeSpaceReserveGb).arg(freeGb, 0, 'f', 2);
        if (errorOut) *errorOut = msg;
        if (onLog) onLog("ERR " + msg);
        return false;
    }

    QDir().mkpath(dst);
    if (onLog) onLog(QString("Копирование «%1»: %2 → %3 (~%4 ГБ)…").arg(folder.titleRu, src, dst).arg(sizeGb, 0, 'f', 2));

    int rc = runRobocopy(src, dst, s.robocopyThreads, {"AutoLogger", "AV_block_remover"});
    if (rc >= 8) {
        QString msg = QString("Ошибка robocopy (код %1) при копировании «%2». Исходная папка не тронута.").arg(rc).arg(folder.titleRu);
        if (errorOut) *errorOut = msg;
        if (onLog) onLog("ERR " + msg);
        return false;
    }

    GUID rfid{};
    if (!guidFromString(folder.guidStr, &rfid)) {
        if (errorOut) *errorOut = "Некорректный GUID системной папки.";
        return false;
    }

    HRESULT hr = SHSetKnownFolderPath(rfid, 0, nullptr, dst.toStdWString().c_str());
    if (FAILED(hr)) {
        QString msg = QString("SHSetKnownFolderPath вернул ошибку 0x%1 для «%2».").arg(static_cast<unsigned long>(hr), 8, 16, QChar('0')).arg(folder.titleRu);
        if (errorOut) *errorOut = msg;
        if (onLog) onLog("ERR " + msg);
        return false;
    }

    if (s.removeSourceAfterKnownMove) {
        QDir srcDir(src);
        for (const QFileInfo& fi : srcDir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot)) {
            if (fi.fileName().compare("desktop.ini", Qt::CaseInsensitive) == 0) continue;
            if (fi.isDir() && !isReparsePoint(fi.absoluteFilePath())) {
                QDir(fi.absoluteFilePath()).removeRecursively();
            } else {
                QFile::remove(fi.absoluteFilePath());
            }
        }
    }

    QString okMsg = QString("✓ Папка «%1» перенесена и перенаправлена в %2").arg(folder.titleRu, dst);
    if (onLog) onLog(okMsg);
    AppLogger::log("StereoOptimaizer: " + okMsg);
    return true;
}

bool StereoOptimaizerEngine::moveFolderWithJunction(const QString& srcPath,
                                                    const QString& dstPath,
                                                    const OptimaizerSettings& s,
                                                    std::function<void(const QString&)> onLog,
                                                    QString* errorOut) {
    const QString src = normalizePath(srcPath);
    const QString dst = normalizePath(dstPath);

    if (!QDir(src).exists()) {
        if (errorOut) *errorOut = "Исходная папка не найдена: " + src;
        return false;
    }
    if (isProtectedPath(src, s)) {
        if (errorOut) *errorOut = "Запрещено переносить защищённую системную папку: " + src;
        return false;
    }
    if (isReparsePoint(src)) {
        if (errorOut) *errorOut = "Папка уже является NTFS Junction / символической ссылкой.";
        return false;
    }
    if (QDir(dst).exists() && !QDir(dst).isEmpty()) {
        if (errorOut) *errorOut = "Целевая папка уже существует и не пуста: " + dst;
        return false;
    }

    const double sizeGb = calculateDirSizeGb(src, 6);
    const double freeGb = freeSpaceGbForPath(dst);
    if (freeGb < sizeGb + s.minFreeSpaceReserveGb) {
        QString msg = QString("Недостаточно места на целевом диске: нужно ~%1 ГБ (+%2 ГБ запас), свободно %3 ГБ.")
                          .arg(sizeGb, 0, 'f', 2).arg(s.minFreeSpaceReserveGb).arg(freeGb, 0, 'f', 2);
        if (errorOut) *errorOut = msg;
        if (onLog) onLog("ERR " + msg);
        return false;
    }

    QDir().mkpath(QFileInfo(dst).absolutePath());
    if (onLog) onLog(QString("Копирование %1 → %2 (~%3 ГБ, потоков: %4)…").arg(src, dst).arg(sizeGb, 0, 'f', 2).arg(s.robocopyThreads));

    int rc = runRobocopy(src, dst, s.robocopyThreads);
    if (rc >= 8) {
        QString msg = QString("Ошибка robocopy (код %1). Исходная папка не изменена.").arg(rc);
        if (errorOut) *errorOut = msg;
        if (onLog) onLog("ERR " + msg);
        return false;
    }

    if (!s.useJunction) {
        if (onLog) onLog("✓ Режим резервного копирования: скопировано в " + dst);
        return true;
    }

    // Удаляем исходную папку перед созданием NTFS Junction
    QProcess::execute("cmd.exe", {"/c", "rd", "/s", "/q", src});
    if (QDir(src).exists()) {
        QString msg = "Не удалось удалить исходную папку (часть файлов занята запущенной программой). Закройте программу и повторите.";
        if (s.rollbackOnLock) {
            QProcess::execute("cmd.exe", {"/c", "rd", "/s", "/q", dst});
            msg += " Временная копия в " + dst + " очищена для сохранности.";
        }
        if (errorOut) *errorOut = msg;
        if (onLog) onLog("WARN " + msg);
        return false;
    }

    // Создаём NTFS Junction: mklink /J "<src>" "<dst>"
    int mkRes = QProcess::execute("cmd.exe", {"/c", "mklink", "/J", src, dst});
    if (mkRes != 0 || !isReparsePoint(src)) {
        QString msg = "Не удалось создать NTFS Junction! Данные в целости сохранены в " + dst;
        if (errorOut) *errorOut = msg;
        if (onLog) onLog("ERR " + msg);
        return false;
    }

    JunctionMoveRecord rec;
    rec.label = QFileInfo(src).fileName();
    rec.sourcePath = src;
    rec.targetPath = dst;
    rec.movedAt = QDateTime::currentDateTime().toString("dd.MM.yyyy HH:mm");
    rec.junctionValid = true;
    saveJunctionRecord(rec);

    QString okMsg = QString("✓ Перенесено и связано через NTFS Junction: %1 ⇒ %2").arg(src, dst);
    if (onLog) onLog(okMsg);
    AppLogger::log("StereoOptimaizer: " + okMsg);
    return true;
}

bool StereoOptimaizerEngine::restoreJunctionFolder(const JunctionMoveRecord& rec,
                                                   const OptimaizerSettings& s,
                                                   std::function<void(const QString&)> onLog,
                                                   QString* errorOut) {
    const QString src = normalizePath(rec.sourcePath);
    const QString dst = normalizePath(rec.targetPath);
    if (!QDir(dst).exists()) {
        if (errorOut) *errorOut = "Целевая папка данных не найдена: " + dst;
        return false;
    }
    if (isReparsePoint(src)) {
        // Удаляем ТОЛЬКО ссылку-точку (rd без /s удаляет junction, не трогая данные!)
        QProcess::execute("cmd.exe", {"/c", "rd", src});
    }
    if (QDir(src).exists()) {
        if (errorOut) *errorOut = "Не удалось снять NTFS Junction: " + src;
        return false;
    }
    if (onLog) onLog(QString("Возврат данных %1 → %2…").arg(dst, src));
    int rc = runRobocopy(dst, src, s.robocopyThreads);
    if (rc >= 8) {
        QProcess::execute("cmd.exe", {"/c", "mklink", "/J", src, dst});
        if (errorOut) *errorOut = QString("Ошибка возврата robocopy (код %1). Ссылка восстановлена.").arg(rc);
        return false;
    }
    QProcess::execute("cmd.exe", {"/c", "rd", "/s", "/q", dst});
    removeJunctionRecord(src);
    if (onLog) onLog("✓ Папка полностью возвращена на исходный путь: " + src);
    return true;
}

bool StereoOptimaizerEngine::organizeFiles(const QString& sourceDir,
                                           const QString& installersDst,
                                           bool dryRun,
                                           const OptimaizerSettings& s,
                                           std::function<void(const QString&)> onLog,
                                           QString* summaryOut) {
    const QString src = normalizePath(sourceDir);
    const QString dst = normalizePath(installersDst);
    if (!QDir(src).exists()) {
        if (summaryOut) *summaryOut = "Исходная папка не найдена: " + src;
        return false;
    }
    if (!dryRun) QDir().mkpath(dst);

    int movedFiles = 0;
    int removedDups = 0;
    double freedMb = 0.0;
    QRegularExpression dupRe(R"(^(.+?)\s*\(\d+\)$)");

    QDir d(src);
    for (const QFileInfo& fi : d.entryInfoList(QDir::Files)) {
        const QString ext = fi.suffix().toLower();
        if (ext != "exe" && ext != "msi") continue;
        const double szMb = static_cast<double>(fi.size()) / (1024.0 * 1024.0);

        if (s.removeNumberedDuplicates) {
            auto m = dupRe.match(fi.completeBaseName());
            if (m.hasMatch()) {
                QString origName = m.captured(1).trimmed() + "." + fi.suffix();
                if (QFileInfo::exists(src + "\\" + origName) || QFileInfo::exists(dst + "\\" + origName)) {
                    if (onLog) onLog(QString("%1 Дубликат установщика: %2 (%3 МБ)").arg(dryRun ? "[ПРЕДПРОСМОТР]" : "[УДАЛЁН]", fi.fileName()).arg(szMb, 0, 'f', 1));
                    if (!dryRun) QFile::remove(fi.absoluteFilePath());
                    ++removedDups;
                    freedMb += szMb;
                    continue;
                }
            }
        }

        const QString targetPath = dst + "\\" + fi.fileName();
        if (QFileInfo::exists(targetPath) && QFileInfo(targetPath).size() == fi.size()) {
            if (onLog) onLog(QString("%1 Уже есть в целевой папке: %2 (%3 МБ)").arg(dryRun ? "[ПРЕДПРОСМОТР]" : "[ОЧИЩЕН]", fi.fileName()).arg(szMb, 0, 'f', 1));
            if (!dryRun) QFile::remove(fi.absoluteFilePath());
            ++removedDups;
            freedMb += szMb;
        } else if (!QFileInfo::exists(targetPath)) {
            if (onLog) onLog(QString("%1 Перенос: %2 → %3 (%4 МБ)").arg(dryRun ? "[ПРЕДПРОСМОТР]" : "[ПЕРЕНЕСЁН]", fi.fileName(), dst).arg(szMb, 0, 'f', 1));
            if (!dryRun) {
                if (QFile::copy(fi.absoluteFilePath(), targetPath)) {
                    QFile::remove(fi.absoluteFilePath());
                    ++movedFiles;
                    freedMb += szMb;
                }
            } else {
                ++movedFiles;
                freedMb += szMb;
            }
        }
    }

    QString sum = QString("%1 Установщиков к переносу/перенесено: %2, дубликатов: %3, освобождается ~%4 МБ.")
                      .arg(dryRun ? "Предпросмотр:" : "Готово:")
                      .arg(movedFiles).arg(removedDups).arg(freedMb, 0, 'f', 1);
    if (summaryOut) *summaryOut = sum;
    if (onLog) onLog(sum);
    return true;
}

QVector<JunctionMoveRecord> StereoOptimaizerEngine::loadJunctionRecords() {
    QSettings st("StereoTipLab", "StereoTweaker");
    QVector<JunctionMoveRecord> list;
    int n = st.beginReadArray("Optimaizer/Junctions");
    for (int i = 0; i < n; ++i) {
        st.setArrayIndex(i);
        JunctionMoveRecord r;
        r.label = st.value("label").toString();
        r.sourcePath = st.value("source").toString();
        r.targetPath = st.value("target").toString();
        r.movedAt = st.value("movedAt").toString();
        r.junctionValid = isReparsePoint(r.sourcePath) && QDir(r.targetPath).exists();
        if (!r.sourcePath.isEmpty()) list.append(r);
    }
    st.endArray();
    return list;
}

void StereoOptimaizerEngine::saveJunctionRecord(const JunctionMoveRecord& rec) {
    auto list = loadJunctionRecords();
    list.erase(std::remove_if(list.begin(), list.end(), [&](const JunctionMoveRecord& x) {
        return x.sourcePath.compare(rec.sourcePath, Qt::CaseInsensitive) == 0;
    }), list.end());
    list.append(rec);

    QSettings st("StereoTipLab", "StereoTweaker");
    st.remove("Optimaizer/Junctions");
    st.beginWriteArray("Optimaizer/Junctions");
    for (int i = 0; i < list.size(); ++i) {
        st.setArrayIndex(i);
        st.setValue("label", list[i].label);
        st.setValue("source", list[i].sourcePath);
        st.setValue("target", list[i].targetPath);
        st.setValue("movedAt", list[i].movedAt);
    }
    st.endArray();
    st.sync();
}

void StereoOptimaizerEngine::removeJunctionRecord(const QString& sourcePath) {
    auto list = loadJunctionRecords();
    list.erase(std::remove_if(list.begin(), list.end(), [&](const JunctionMoveRecord& x) {
        return x.sourcePath.compare(sourcePath, Qt::CaseInsensitive) == 0;
    }), list.end());

    QSettings st("StereoTipLab", "StereoTweaker");
    st.remove("Optimaizer/Junctions");
    st.beginWriteArray("Optimaizer/Junctions");
    for (int i = 0; i < list.size(); ++i) {
        st.setArrayIndex(i);
        st.setValue("label", list[i].label);
        st.setValue("source", list[i].sourcePath);
        st.setValue("target", list[i].targetPath);
        st.setValue("movedAt", list[i].movedAt);
    }
    st.endArray();
    st.sync();
}
