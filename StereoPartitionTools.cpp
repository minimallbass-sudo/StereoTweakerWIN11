#include "StereoPartitionTools.h"
#include "AiAssistant.h"
#include "AppLogger.h"

#include <windows.h>
#include <shellapi.h>
#include <QProcess>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <QHash>
#include <QSet>
#include <QDateTime>
#include <QElapsedTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFormLayout>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QLineEdit>
#include <QCheckBox>
#include <QTableWidget>
#include <QTreeWidget>
#include <QHeaderView>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QFileDialog>
#include <QMessageBox>
#include <QPointer>
#include <QApplication>
#include <algorithm>
#include <thread>

namespace {

QString runPsScript(const QString& script, int timeoutMs, StereoPartitionEngine::LogFn onLog = nullptr, int* exitCodeOut = nullptr) {
    if (exitCodeOut) *exitCodeOut = -1;
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start("powershell.exe", {"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-Command",
                               "[Console]::OutputEncoding=[System.Text.Encoding]::UTF8; $OutputEncoding=[System.Text.Encoding]::UTF8; " + script});
    if (!p.waitForStarted(6000)) return QString();
    QByteArray all;
    QElapsedTimer t;
    t.start();
    while (p.state() != QProcess::NotRunning) {
        if (p.waitForReadyRead(200)) {
            QByteArray ch = p.readAll();
            if (!ch.isEmpty()) {
                all.append(ch);
                if (onLog) {
                    const QString s = QString::fromUtf8(ch);
                    for (const QString& ln : s.split('\n', Qt::SkipEmptyParts)) {
                        if (!ln.trimmed().isEmpty()) onLog(ln.trimmed());
                    }
                }
            }
        }
        if (t.elapsed() > timeoutMs) {
            p.kill();
            p.waitForFinished(1500);
            break;
        }
    }
    QByteArray rest = p.readAll();
    if (!rest.isEmpty()) {
        all.append(rest);
        if (onLog) {
            for (const QString& ln : QString::fromUtf8(rest).split('\n', Qt::SkipEmptyParts)) {
                if (!ln.trimmed().isEmpty()) onLog(ln.trimmed());
            }
        }
    }
    if (exitCodeOut) *exitCodeOut = p.exitCode();
    return QString::fromUtf8(all);
}

QString fmtSize(quint64 b) {
    if (b >= (1ULL << 30)) return QString("%1 ГБ").arg(b / double(1ULL << 30), 0, 'f', 2);
    if (b >= (1ULL << 20)) return QString("%1 МБ").arg(b / double(1ULL << 20), 0, 'f', 1);
    if (b >= (1ULL << 10)) return QString("%1 КБ").arg(b / 1024.0, 0, 'f', 0);
    return QString("%1 Б").arg(b);
}

bool sendToTrash(const QString& path) {
    std::wstring w = QDir::toNativeSeparators(path).toStdWString();
    w.push_back(L'\0');
    w.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = w.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0;
}

bool matchTypeFilter(const QString& ext, int filterIdx) {
    // 0=Все, 1=Фото, 2=Видео, 3=Документы, 4=Архивы/ISO, 5=Музыка, 6=Установщики
    if (filterIdx == 0) return true;
    if (filterIdx == 1) return ext == "jpg" || ext == "jpeg" || ext == "png" || ext == "webp" || ext == "gif" || ext == "bmp" || ext == "heic";
    if (filterIdx == 2) return ext == "mp4" || ext == "mkv" || ext == "avi" || ext == "mov" || ext == "webm" || ext == "wmv";
    if (filterIdx == 3) return ext == "pdf" || ext == "doc" || ext == "docx" || ext == "xls" || ext == "xlsx" || ext == "ppt" || ext == "pptx" || ext == "txt";
    if (filterIdx == 4) return ext == "zip" || ext == "rar" || ext == "7z" || ext == "iso" || ext == "tar" || ext == "gz";
    if (filterIdx == 5) return ext == "mp3" || ext == "wav" || ext == "flac" || ext == "ogg" || ext == "m4a" || ext == "aac";
    if (filterIdx == 6) return ext == "exe" || ext == "msi" || ext == "msix" || ext == "appx";
    return true;
}

QByteArray computeFastPartialHash(const QString& path, quint64 size) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(f.read(65536));
    if (size > 131072) {
        f.seek(qint64(size - 65536));
        h.addData(f.read(65536));
    }
    return h.result();
}

QByteArray computeFullSha256(const QString& path, std::atomic_bool& cancelFlag) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash h(QCryptographicHash::Sha256);
    QByteArray buf(524288, Qt::Uninitialized);
    while (!f.atEnd()) {
        if (cancelFlag.load()) return {};
        qint64 n = f.read(buf.data(), buf.size());
        if (n <= 0) break;
        h.addData(QByteArrayView(buf.constData(), n));
    }
    return h.result();
}

void collectFilesWin32(const QString& dirPath, int filterIdx, quint64 minBytes,
                       std::atomic_bool& cancelFlag, QVector<DuplicateFileItem>& out, int depth = 0) {
    if (depth > 14 || cancelFlag.load()) return;
    QString base = QDir::toNativeSeparators(dirPath);
    if (!base.endsWith('\\')) base += '\\';
    // Пропускаем системные каталоги Windows
    const QString low = base.toLower();
    if (low.startsWith("c:\\windows\\") || low.startsWith("c:\\$recycle.bin\\") ||
        low.startsWith("c:\\system volume information\\")) return;

    std::wstring pat = L"\\\\?\\" + base.toStdWString() + L"*";
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW(pat.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (cancelFlag.load()) break;
        const wchar_t* fn = fd.cFileName;
        if (fn[0] == L'.' && (fn[1] == L'\0' || (fn[1] == L'.' && fn[2] == L'\0'))) continue;
        const bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const bool isReparse = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        const QString name = QString::fromWCharArray(fn);
        const QString full = base + name;
        if (isDir) {
            if (!isReparse) collectFilesWin32(full, filterIdx, minBytes, cancelFlag, out, depth + 1);
        } else {
            ULARGE_INTEGER sz{};
            sz.LowPart = fd.nFileSizeLow;
            sz.HighPart = fd.nFileSizeHigh;
            if (sz.QuadPart < minBytes) continue;
            const int dot = name.lastIndexOf('.');
            const QString ext = (dot >= 0) ? name.mid(dot + 1).toLower() : QString();
            if (!matchTypeFilter(ext, filterIdx)) continue;
            ULARGE_INTEGER ft{};
            ft.LowPart = fd.ftLastWriteTime.dwLowDateTime;
            ft.HighPart = fd.ftLastWriteTime.dwHighDateTime;
            const qint64 modMs = (ft.QuadPart > 116444736000000000ULL)
                ? static_cast<qint64>((ft.QuadPart - 116444736000000000ULL) / 10000ULL) : 0;
            out.append({full, name, sz.QuadPart, modMs, false, QString()});
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

QString normalizeCopyBaseName(const QString& fileName) {
    QFileInfo fi(fileName);
    QString base = fi.completeBaseName().toLower().trimmed();
    static const QRegularExpression reCopy(R"((\s*\(\d+\)|\s*-\s*копия(\s*\(\d+\))?|\s*-\s*copy(\s*\(\d+\))?|_copy)$)",
                                           QRegularExpression::CaseInsensitiveOption);
    base.remove(reCopy);
    return base.trimmed() + "." + fi.suffix().toLower();
}

} // namespace

// ============================================================
// StereoPartitionEngine
// ============================================================
QVector<DiskPartitionInfo> StereoPartitionEngine::scanPartitions() {
    QVector<DiskPartitionInfo> out;
    const QString ps =
        "Get-Disk | Sort-Object Number | ForEach-Object { "
        "  $d = $_; "
        "  Get-Partition -DiskNumber $d.Number -ErrorAction SilentlyContinue | Sort-Object PartitionNumber | ForEach-Object { "
        "    $p = $_; "
        "    $v = Get-Volume -Partition $p -ErrorAction SilentlyContinue; "
        "    $sup = $null; try { $sup = Get-PartitionSupportedSize -DiskNumber $d.Number -PartitionNumber $p.PartitionNumber -ErrorAction SilentlyContinue } catch {} "
        "    $sz = [math]::Round($p.Size / 1GB, 2); "
        "    $fr = if ($v) { [math]::Round($v.SizeRemaining / 1GB, 2) } else { 0 }; "
        "    $mn = if ($sup) { [math]::Round($sup.SizeMin / 1GB, 2) } else { $sz }; "
        "    $mx = if ($sup) { [math]::Round($sup.SizeMax / 1GB, 2) } else { $sz }; "
        "    $dl = if ($p.DriveLetter) { [string]$p.DriveLetter } else { '' }; "
        "    $lb = if ($v -and $v.FileSystemLabel) { ($v.FileSystemLabel -replace '\\|','/') } else { '' }; "
        "    $fs = if ($v -and $v.FileSystem) { [string]$v.FileSystem } else { [string]$p.Type }; "
        "    $mod = ($d.FriendlyName -replace '\\|','/'); "
        "    $rem = if ($d.BusType -eq 'USB' -or $d.IsBoot -eq $false -and $v -and $v.DriveType -eq 'Removable') { 1 } else { 0 }; "
        "    Write-Output ('PART|' + $d.Number + '|' + $p.PartitionNumber + '|' + $dl + '|' + $lb + '|' + $fs + '|' + $d.PartitionStyle + '|' + $d.BusType + '|' + $mod + '|' + $sz + '|' + $fr + '|' + $mn + '|' + $mx + '|' + ([int]$p.IsSystem) + '|' + ([int]$p.IsBoot) + '|' + $rem); "
        "  } "
        "}";
    const QString res = runPsScript(ps, 18000);
    for (const QString& ln : res.split('\n', Qt::SkipEmptyParts)) {
        if (!ln.trimmed().startsWith("PART|")) continue;
        const QStringList c = ln.trimmed().split('|');
        if (c.size() < 16) continue;
        DiskPartitionInfo info;
        info.diskNumber = c[1].toInt();
        info.partitionNumber = c[2].toInt();
        info.driveLetter = c[3].trimmed();
        info.label = c[4].trimmed();
        info.fileSystem = c[5].trimmed();
        info.partitionStyle = c[6].trimmed();
        info.busType = c[7].trimmed();
        info.diskModel = c[8].trimmed();
        info.sizeGb = c[9].toDouble();
        info.freeGb = c[10].toDouble();
        info.minSizeGb = c[11].toDouble();
        info.maxSizeGb = c[12].toDouble();
        info.isSystem = (c[13] == "1") || (info.driveLetter.compare("C", Qt::CaseInsensitive) == 0);
        info.isBoot = (c[14] == "1");
        info.isRemovable = (c[15] == "1") || (info.busType.compare("USB", Qt::CaseInsensitive) == 0);
        out.append(info);
    }
    return out;
}

QVector<PhysicalDiskInfo> StereoPartitionEngine::scanPhysicalDisks() {
    QVector<PhysicalDiskInfo> out;
    const QString ps =
        "Get-Disk | Sort-Object Number | ForEach-Object { "
        "  $rem = if ($_.BusType -eq 'USB') { 1 } else { 0 }; "
        "  Write-Output ('DISK|' + $_.Number + '|' + ($_.FriendlyName -replace '\\|','/') + '|' + $_.BusType + '|' + $_.PartitionStyle + '|' + [math]::Round($_.Size/1GB,1) + '|' + ([int]$_.IsSystem) + '|' + $rem); "
        "}";
    const QString res = runPsScript(ps, 12000);
    for (const QString& ln : res.split('\n', Qt::SkipEmptyParts)) {
        if (!ln.trimmed().startsWith("DISK|")) continue;
        const QStringList c = ln.trimmed().split('|');
        if (c.size() < 8) continue;
        PhysicalDiskInfo d;
        d.diskNumber = c[1].toInt();
        d.friendlyName = c[2].trimmed();
        d.busType = c[3].trimmed();
        d.partitionStyle = c[4].trimmed();
        d.sizeGb = c[5].toDouble();
        d.isSystem = (c[6] == "1");
        d.isRemovable = (c[7] == "1");
        out.append(d);
    }
    return out;
}

bool StereoPartitionEngine::resizePartitionGb(int diskNum, int partNum, double newSizeGb, LogFn onLog, QString* errOut) {
    if (newSizeGb < 1.0) {
        if (errOut) *errOut = "Размер тома должен быть не меньше 1 ГБ.";
        return false;
    }
    const quint64 bytes = static_cast<quint64>(newSizeGb * 1024.0 * 1024.0 * 1024.0);
    if (onLog) onLog(QString("Изменение размера Диск %1, Раздел %2 → %3 ГБ…").arg(diskNum).arg(partNum).arg(newSizeGb, 0, 'f', 2));
    const QString ps = QString(
        "$ErrorActionPreference='Stop'; "
        "Resize-Partition -DiskNumber %1 -PartitionNumber %2 -Size %3; "
        "Write-Output 'OK_RESIZE';")
        .arg(diskNum).arg(partNum).arg(bytes);
    int rc = 0;
    const QString out = runPsScript(ps, 120000, onLog, &rc);
    if (rc == 0 && out.contains("OK_RESIZE")) return true;
    if (errOut) *errOut = out.trimmed().isEmpty() ? "Не удалось изменить размер тома (нужны права администратора)." : out.trimmed().right(240);
    return false;
}

bool StereoPartitionEngine::mergePartitions(const DiskPartitionInfo& primary, const DiskPartitionInfo& secondary,
                                            const QString& mergeFolderName, LogFn onLog, QString* errOut) {
    if (primary.diskNumber != secondary.diskNumber) {
        if (errOut) *errOut = "Объединять можно только разделы на одном физическом диске.";
        return false;
    }
    if (secondary.isSystem || secondary.isBoot || secondary.driveLetter.compare("C", Qt::CaseInsensitive) == 0) {
        if (errOut) *errOut = "Нельзя удалить системный/загрузочный раздел! Выберите его в качестве основного (первого).";
        return false;
    }
    if (primary.driveLetter.isEmpty() || secondary.driveLetter.isEmpty()) {
        if (errOut) *errOut = "У обоих разделов должны быть буквы дисков.";
        return false;
    }
    const double secUsed = qMax(0.0, secondary.sizeGb - secondary.freeGb);
    if (secUsed + 0.5 > primary.freeGb) {
        if (errOut) *errOut = QString("На основном томе %1: недостаточно свободного места (%2 ГБ) для переноса данных (%3 ГБ) с тома %4:.")
            .arg(primary.driveLetter).arg(primary.freeGb, 0, 'f', 1).arg(secUsed, 0, 'f', 1).arg(secondary.driveLetter);
        return false;
    }

    const QString dstDir = QString("%1:\\%2").arg(primary.driveLetter, mergeFolderName.trimmed().isEmpty() ? "Merged_" + secondary.driveLetter : mergeFolderName.trimmed());
    const QString srcDir = QString("%1:\\").arg(secondary.driveLetter);
    if (onLog) onLog(QString("1/3 Перенос всех файлов %1 → %2 (robocopy)…").arg(srcDir, dstDir));
    QDir().mkpath(dstDir);

    QProcess rcProc;
    rcProc.start("robocopy.exe", {srcDir, dstDir, "/E", "/COPY:DAT", "/R:2", "/W:2", "/MT:8",
                                  "/XD", "System Volume Information", "$RECYCLE.BIN"});
    rcProc.waitForFinished(600000);
    if (rcProc.exitCode() >= 8) {
        if (errOut) *errOut = QString("Ошибка robocopy (код %1) — объединение отменено, данные не тронуты.").arg(rcProc.exitCode());
        return false;
    }

    if (onLog) onLog(QString("2/3 Удаление освободившегося раздела %1: (Диск %2, Раздел %3)…")
        .arg(secondary.driveLetter).arg(secondary.diskNumber).arg(secondary.partitionNumber));
    const QString psMerge = QString(
        "$ErrorActionPreference='Stop'; "
        "Remove-Partition -DiskNumber %1 -PartitionNumber %2 -Confirm:$false; "
        "Start-Sleep -Seconds 2; "
        "$sup = Get-PartitionSupportedSize -DiskNumber %1 -PartitionNumber %3; "
        "Resize-Partition -DiskNumber %1 -PartitionNumber %3 -Size $sup.SizeMax; "
        "Write-Output 'OK_MERGE';")
        .arg(primary.diskNumber).arg(secondary.partitionNumber).arg(primary.partitionNumber);
    int rc = 0;
    const QString out = runPsScript(psMerge, 120000, onLog, &rc);
    if (rc == 0 && out.contains("OK_MERGE")) {
        if (onLog) onLog("3/3 Тома успешно объединены!");
        return true;
    }
    if (errOut) *errOut = out.trimmed().right(240);
    return false;
}

bool StereoPartitionEngine::convertFileSystem(const QString& driveLetter, const QString& targetFs, bool losslessOnly,
                                              LogFn onLog, QString* errOut) {
    const QString dl = driveLetter.trimmed().left(1).toUpper();
    if (dl.isEmpty() || dl == "C") {
        if (errOut) *errOut = "Нельзя конвертировать или форматировать системный диск C:.";
        return false;
    }
    const QString fs = targetFs.trimmed().toUpper();
    if (losslessOnly && fs == "NTFS") {
        if (onLog) onLog(QString("Безопасная конвертация %1: FAT32 → NTFS без потери данных (convert.exe)…").arg(dl));
        const QString ps = QString("cmd.exe /c \"echo Y | convert.exe %1: /fs:ntfs /NoSecurity\"").arg(dl);
        int rc = 0;
        const QString out = runPsScript(ps, 180000, onLog, &rc);
        if (rc == 0) return true;
        if (errOut) *errOut = out.trimmed().right(220);
        return false;
    }
    if (onLog) onLog(QString("Форматирование тома %1: в файловую систему %2…").arg(dl, fs));
    const QString ps = QString(
        "$ErrorActionPreference='Stop'; "
        "Format-Volume -DriveLetter '%1' -FileSystem '%2' -Confirm:$false | Out-Null; "
        "Write-Output 'OK_FMT';").arg(dl, fs);
    int rc = 0;
    const QString out = runPsScript(ps, 180000, onLog, &rc);
    if (rc == 0 && out.contains("OK_FMT")) return true;
    if (errOut) *errOut = out.trimmed().right(220);
    return false;
}

bool StereoPartitionEngine::convertMbrToGpt(int diskNumber, bool validateOnly, LogFn onLog, QString* errOut) {
    const QString mode = validateOnly ? "/validate" : "/convert";
    if (onLog) onLog(QString("Запуск mbr2gpt.exe %1 /disk:%2 /allowFullOS…").arg(mode).arg(diskNumber));
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start("mbr2gpt.exe", {mode, QString("/disk:%1").arg(diskNumber), "/allowFullOS"});
    if (!p.waitForFinished(120000)) {
        p.kill();
        if (errOut) *errOut = "mbr2gpt превысил время ожидания.";
        return false;
    }
    const QString out = QString::fromLocal8Bit(p.readAll()).trimmed();
    if (onLog && !out.isEmpty()) onLog(out);
    if (p.exitCode() == 0) return true;
    if (errOut) *errOut = out.isEmpty() ? QString("mbr2gpt код ошибки: %1").arg(p.exitCode()) : out.right(260);
    return false;
}

bool StereoPartitionEngine::migrateOsToDisk(int targetDiskNumber, LogFn onLog, QString* errOut) {
    if (onLog) onLog(QString("Подготовка целевого диска %1 (GPT: EFI 260 МБ + Windows NTFS)…").arg(targetDiskNumber));
    const QString ps = QString(
        "$ErrorActionPreference='Stop'; "
        "$d = Get-Disk -Number %1; "
        "if ($d.IsSystem -or $d.IsBoot) { throw 'Нельзя выбрать текущий системный диск как целевой!' } "
        "Clear-Disk -Number %1 -RemoveData -RemoveOEM -Confirm:$false; "
        "Initialize-Disk -Number %1 -PartitionStyle GPT; "
        "$efi = New-Partition -DiskNumber %1 -Size 260MB -GptType '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}'; "
        "Format-Volume -Partition $efi -FileSystem FAT32 -NewFileSystemLabel 'SYSTEM' -Confirm:$false | Out-Null; "
        "$efi | Add-PartitionAccessPath -AssignDriveLetter; "
        "$efiLetter = (Get-Partition -DiskNumber %1 -PartitionNumber $efi.PartitionNumber).DriveLetter; "
        "New-Partition -DiskNumber %1 -Size 16MB -GptType '{e3c9e316-0b5c-4db8-817d-f92df00215ae}' | Out-Null; "
        "$osPart = New-Partition -DiskNumber %1 -UseMaximumSize -AssignDriveLetter; "
        "Format-Volume -Partition $osPart -FileSystem NTFS -NewFileSystemLabel 'Windows_Migrated' -Confirm:$false | Out-Null; "
        "$osLetter = (Get-Partition -DiskNumber %1 -PartitionNumber $osPart.PartitionNumber).DriveLetter; "
        "Write-Output ('READY|' + $efiLetter + '|' + $osLetter);")
        .arg(targetDiskNumber);

    int rc = 0;
    const QString prepOut = runPsScript(ps, 120000, onLog, &rc);
    QString efiL, osL;
    for (const QString& ln : prepOut.split('\n', Qt::SkipEmptyParts)) {
        if (ln.trimmed().startsWith("READY|")) {
            const auto parts = ln.trimmed().split('|');
            if (parts.size() >= 3) { efiL = parts[1]; osL = parts[2]; }
        }
    }
    if (rc != 0 || efiL.isEmpty() || osL.isEmpty()) {
        if (errOut) *errOut = prepOut.trimmed().right(240);
        return false;
    }

    if (onLog) onLog(QString("Копирование системы C:\\ → %1:\\ (это займёт несколько минут)…").arg(osL));
    QProcess rcP;
    rcP.start("robocopy.exe", {"C:\\", osL + ":\\", "/E", "/COPYALL", "/B", "/XJ", "/R:1", "/W:1", "/MT:8",
                               "/XF", "pagefile.sys", "hiberfil.sys", "swapfile.sys",
                               "/XD", "C:\\System Volume Information", "C:\\$Recycle.Bin"});
    rcP.waitForFinished(1800000);

    if (onLog) onLog(QString("Установка UEFI-загрузчика Windows (bcdboot %1:\\Windows /s %2: /f UEFI)…").arg(osL, efiL));
    QProcess bcd;
    bcd.start("bcdboot.exe", {osL + ":\\Windows", "/s", efiL + ":", "/f", "UEFI"});
    bcd.waitForFinished(30000);
    if (bcd.exitCode() != 0) {
        if (errOut) *errOut = "Файлы скопированы, но bcdboot вернул код " + QString::number(bcd.exitCode());
        return false;
    }
    if (onLog) onLog("✓ Перенос ОС завершён! Перезагрузите ПК и выберите новый диск в BIOS/UEFI.");
    return true;
}

bool StereoPartitionEngine::createBootableUsb(int usbDiskNumber, const QString& isoPath, bool uefiGpt,
                                              LogFn onLog, QString* errOut) {
    if (!QFileInfo::exists(isoPath)) {
        if (errOut) *errOut = "ISO-файл не найден: " + isoPath;
        return false;
    }
    QString isoEsc = QDir::toNativeSeparators(isoPath);
    isoEsc.replace("'", "''");
    const QString style = uefiGpt ? "GPT" : "MBR";
    const QString fs = uefiGpt ? "FAT32" : "NTFS";

    if (onLog) onLog(QString("1/4 Разметка USB-диска %1 (%2 / %3)…").arg(usbDiskNumber).arg(style, fs));
    const QString ps = QString(
        "$ErrorActionPreference='Stop'; "
        "$d = Get-Disk -Number %1; "
        "if ($d.IsSystem -or $d.IsBoot) { throw 'Нельзя форматировать системный диск!' } "
        "Clear-Disk -Number %1 -RemoveData -Confirm:$false; "
        "Initialize-Disk -Number %1 -PartitionStyle %2; "
        "$p = New-Partition -DiskNumber %1 -UseMaximumSize -AssignDriveLetter %3; "
        "Format-Volume -Partition $p -FileSystem %4 -NewFileSystemLabel 'STEREO_BOOT' -Confirm:$false | Out-Null; "
        "$usbL = (Get-Partition -DiskNumber %1 -PartitionNumber $p.PartitionNumber).DriveLetter; "
        "$img = Mount-DiskImage -ImagePath '%5' -PassThru; "
        "$isoL = ($img | Get-Volume).DriveLetter; "
        "Write-Output ('MOUNTED|' + $isoL + '|' + $usbL);")
        .arg(usbDiskNumber).arg(style, uefiGpt ? "" : "-IsActive", fs, isoEsc);

    int rc = 0;
    const QString out = runPsScript(ps, 120000, onLog, &rc);
    QString isoL, usbL;
    for (const QString& ln : out.split('\n', Qt::SkipEmptyParts)) {
        if (ln.trimmed().startsWith("MOUNTED|")) {
            const auto parts = ln.trimmed().split('|');
            if (parts.size() >= 3) { isoL = parts[1]; usbL = parts[2]; }
        }
    }
    if (rc != 0 || isoL.isEmpty() || usbL.isEmpty()) {
        if (errOut) *errOut = out.trimmed().right(240);
        return false;
    }

    const QString wimPath = isoL + ":\\sources\\install.wim";
    const bool needSplit = uefiGpt && QFileInfo::exists(wimPath) && QFileInfo(wimPath).size() > 4000000000LL;

    if (onLog) onLog(QString("2/4 Копирование файлов образа %1:\\ → %2:\\ …").arg(isoL, usbL));
    QStringList rcArgs = {isoL + ":\\", usbL + ":\\", "/E", "/R:2", "/W:2", "/MT:4"};
    if (needSplit) {
        rcArgs << "/XF" << "install.wim";
    }
    QProcess cp;
    cp.start("robocopy.exe", rcArgs);
    cp.waitForFinished(1200000);

    if (needSplit) {
        if (onLog) onLog("3/4 install.wim > 4 ГБ — автоматическое разделение на части (DISM /Split-Image) для FAT32 UEFI…");
        QProcess dism;
        dism.start("dism.exe", {"/Split-Image", "/ImageFile:" + wimPath,
                                "/SWMFile:" + usbL + ":\\sources\\install.swm", "/FileSize:3800"});
        dism.waitForFinished(900000);
        if (dism.exitCode() != 0) {
            runPsScript(QString("Dismount-DiskImage -ImagePath '%1' -ErrorAction SilentlyContinue").arg(isoEsc), 10000);
            if (errOut) *errOut = "DISM /Split-Image завершился с ошибкой " + QString::number(dism.exitCode());
            return false;
        }
    }

    if (!uefiGpt) {
        if (onLog) onLog("3/4 Запись загрузочного сектора BIOS (bootsect /nt60)…");
        QProcess bs;
        bs.start("bootsect.exe", {"/nt60", usbL + ":", "/force"});
        bs.waitForFinished(20000);
    }

    if (onLog) onLog("4/4 Отключение ISO-образа…");
    runPsScript(QString("Dismount-DiskImage -ImagePath '%1' -ErrorAction SilentlyContinue").arg(isoEsc), 15000);
    if (onLog) onLog(QString("✓ Загрузочный носитель %1: успешно создан!").arg(usbL));
    return true;
}

QVector<DuplicateGroup> StereoPartitionEngine::scanDuplicates(const QString& rootDir, int typeFilterIdx,
                                                              quint64 minSizeBytes, bool includeNameCopies,
                                                              std::atomic_bool& cancelFlag, LogFn onProgress) {
    QVector<DuplicateGroup> result;
    if (onProgress) onProgress("1/3 Сбор списка файлов в " + rootDir + "…");
    QVector<DuplicateFileItem> allFiles;
    collectFilesWin32(rootDir, typeFilterIdx, minSizeBytes, cancelFlag, allFiles);
    if (cancelFlag.load()) return result;

    // 1. Группировка по точному размеру
    if (onProgress) onProgress(QString("2/3 Найдено файлов: %1. Вычисление SHA-256…").arg(allFiles.size()));
    QHash<quint64, QVector<int>> bySize;
    for (int i = 0; i < allFiles.size(); ++i) {
        bySize[allFiles[i].sizeBytes].append(i);
    }

    QSet<QString> exactMatchedPaths;
    for (auto it = bySize.begin(); it != bySize.end(); ++it) {
        if (cancelFlag.load()) break;
        if (it.value().size() < 2) continue;

        QHash<QByteArray, QVector<int>> byPartial;
        for (int idx : it.value()) {
            const QByteArray ph = computeFastPartialHash(allFiles[idx].path, it.key());
            if (!ph.isEmpty()) byPartial[ph].append(idx);
        }
        for (auto pit = byPartial.begin(); pit != byPartial.end(); ++pit) {
            if (cancelFlag.load()) break;
            if (pit.value().size() < 2) continue;
            QHash<QByteArray, QVector<int>> byFull;
            for (int idx : pit.value()) {
                const QByteArray fh = computeFullSha256(allFiles[idx].path, cancelFlag);
                if (!fh.isEmpty()) byFull[fh].append(idx);
            }
            for (auto fit = byFull.begin(); fit != byFull.end(); ++fit) {
                if (fit.value().size() < 2) continue;
                DuplicateGroup grp;
                grp.groupKey = QString::fromLatin1(fit.key().toHex().left(12));
                grp.matchKind = "Точный SHA-256";
                grp.sizeBytes = it.key();
                for (int idx : fit.value()) {
                    grp.files.append(allFiles[idx]);
                    exactMatchedPaths.insert(allFiles[idx].path);
                }
                // Сортируем: самый старый / короткий путь — оригинал, остальные — кандидаты на удаление
                std::sort(grp.files.begin(), grp.files.end(), [](const DuplicateFileItem& a, const DuplicateFileItem& b) {
                    if (a.path.size() != b.path.size()) return a.path.size() < b.path.size();
                    return a.modifiedMs < b.modifiedMs;
                });
                for (int k = 1; k < grp.files.size(); ++k) grp.files[k].suggestedDelete = true;
                result.append(grp);
            }
        }
    }

    // 2. Поиск похожих копий по имени (например "отчёт (1).docx", "setup - копия.exe")
    if (includeNameCopies && !cancelFlag.load()) {
        if (onProgress) onProgress("3/3 Поиск пронумерованных и похожих копий по имени…");
        QHash<QString, QVector<int>> byNorm;
        for (int i = 0; i < allFiles.size(); ++i) {
            if (exactMatchedPaths.contains(allFiles[i].path)) continue;
            const QString norm = normalizeCopyBaseName(allFiles[i].name);
            if (!norm.isEmpty()) byNorm[norm].append(i);
        }
        for (auto it = byNorm.begin(); it != byNorm.end(); ++it) {
            if (it.value().size() < 2) continue;
            DuplicateGroup grp;
            grp.groupKey = it.key();
            grp.matchKind = "Похожее имя / копия";
            grp.sizeBytes = allFiles[it.value().first()].sizeBytes;
            for (int idx : it.value()) grp.files.append(allFiles[idx]);
            std::sort(grp.files.begin(), grp.files.end(), [](const DuplicateFileItem& a, const DuplicateFileItem& b) {
                return a.modifiedMs > b.modifiedMs; // Самую свежую версию оставляем
            });
            for (int k = 1; k < grp.files.size(); ++k) grp.files[k].suggestedDelete = true;
            result.append(grp);
        }
    }

    std::sort(result.begin(), result.end(), [](const DuplicateGroup& a, const DuplicateGroup& b) {
        return (a.sizeBytes * quint64(a.files.size())) > (b.sizeBytes * quint64(b.files.size()));
    });
    if (onProgress) onProgress(QString("Готово. Найдено групп дубликатов: %1").arg(result.size()));
    return result;
}

QString StereoPartitionEngine::analyzeDuplicatesWithAi(QVector<DuplicateGroup>& groups, int aiModeOverride, QString* providerOut) {
    if (groups.isEmpty()) return "Список дубликатов пуст — сначала выполните сканирование.";
    const int prevMode = AiAssistant::aiMode();
    if (aiModeOverride >= 0 && aiModeOverride <= 2) {
        AiAssistant::setAiMode(aiModeOverride);
    }

    QString prompt = "Проанализируй найденные дубликаты файлов на Windows 11. Для каждой группы кратко скажи, "
                     "какой файл лучше ОСТАВИТЬ, а какие безопасно удалить в Корзину (особенно копии в Загрузках, "
                     "Temp, файлы с (1), старые установщики). Ответь кратко и структурированно по-русски:\n\n";
    const int limit = qMin(18, groups.size());
    for (int i = 0; i < limit; ++i) {
        const auto& g = groups[i];
        prompt += QString("Группа %1 (%2, %3):\n").arg(i + 1).arg(g.matchKind, fmtSize(g.sizeBytes));
        for (const auto& f : g.files) {
            prompt += QString("  - %1 (%2, изм. %3)\n")
                .arg(f.path, fmtSize(f.sizeBytes), QDateTime::fromMSecsSinceEpoch(f.modifiedMs).toString("dd.MM.yyyy"));
        }
    }

    bool usedLlm = false;
    QString prov;
    const QString reply = AiAssistant::ask(
        "Ты — эксперт по очистке дисков Windows 11 в Stereo Partition Disk. Давай чёткие и безопасные рекомендации по удалению дубликатов.",
        prompt, &usedLlm, &prov);

    if (aiModeOverride >= 0 && aiModeOverride <= 2) {
        AiAssistant::setAiMode(prevMode);
    }
    if (providerOut) *providerOut = prov;
    return reply;
}

// ============================================================
// StereoPartitionManagersWidget — UI для 3 новых вкладок
// ============================================================
StereoPartitionManagersWidget::StereoPartitionManagersWidget(QWidget* parent) : QWidget(parent) {}

QWidget* StereoPartitionManagersWidget::createVolumesTab() {
    auto* page = new QWidget();
    page->setStyleSheet("background:transparent;");
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(10);

    const QString cardStyle = "QFrame{background:rgba(255,255,255,0.045);border:1px solid rgba(96,205,255,0.20);border-radius:10px;}QLabel{border:none;background:transparent;}";
    const QString btnAccent = "QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:7px;padding:6px 14px;font-weight:700;font-size:12px;}QPushButton:hover{background:#8AE0FF;}";
    const QString btnSub = "QPushButton{background:rgba(255,255,255,0.08);color:#E2E8F0;border:1px solid rgba(255,255,255,0.16);border-radius:7px;padding:6px 12px;font-size:12px;font-weight:600;}QPushButton:hover{background:rgba(96,205,255,0.22);color:#fff;}";

    auto* topRow = new QHBoxLayout();
    auto* hdr = new QLabel("💽 Управление томами и файловыми системами (нужны права Администратора)", page);
    hdr->setStyleSheet("color:#60CDFF;font-size:13px;font-weight:700;");
    auto* refreshBtn = new QPushButton("↻ Обновить диски", page);
    refreshBtn->setStyleSheet(btnSub);
    topRow->addWidget(hdr, 1);
    topRow->addWidget(refreshBtn);
    root->addLayout(topRow);

    auto* tbl = new QTableWidget(page);
    tbl->setColumnCount(7);
    tbl->setHorizontalHeaderLabels({"Диск / Раздел", "Буква", "Метка", "ФС / Стиль", "Размер", "Свободно", "Допустимо (мин–макс)"});
    tbl->horizontalHeader()->setStretchLastSection(true);
    tbl->setColumnWidth(0, 155);
    tbl->setColumnWidth(1, 55);
    tbl->setColumnWidth(2, 130);
    tbl->setColumnWidth(3, 105);
    tbl->setColumnWidth(4, 90);
    tbl->setColumnWidth(5, 90);
    tbl->verticalHeader()->setVisible(false);
    tbl->setSelectionBehavior(QAbstractItemView::SelectRows);
    tbl->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tbl->setToolTip("Нажмите дважды по диску с буквой — сразу откроется анализ в Stereo Tree");
    tbl->setStyleSheet("QTableWidget{background:rgba(12,18,30,0.8);color:#F1F5F9;border:1px solid rgba(255,255,255,0.12);border-radius:8px;font-size:12px;}");
    connect(tbl, &QTableWidget::cellDoubleClicked, this, [this, tbl](int row, int) {
        if (row < 0) return;
        QTableWidgetItem* lIt = tbl->item(row, 1);
        if (!lIt) return;
        QString letter = lIt->text().trimmed().remove(':');
        if (letter.size() == 1 && letter[0].isLetter()) {
            emit openDriveInTreeRequested(letter.toUpper() + ":\\");
        }
    });
    root->addWidget(tbl, 1);

    // 3 карточки действий в одну сетку: Размер тома, Объединение томов, Конвертация ФС и MBR->GPT
    auto* actGrid = new QGridLayout();
    actGrid->setSpacing(10);

    // 1. Изменение размера
    auto* cResize = new QFrame(page);
    cResize->setStyleSheet(cardStyle);
    auto* rl = new QVBoxLayout(cResize);
    rl->setContentsMargins(12, 10, 12, 10);
    rl->addWidget(new QLabel("<b style='color:#60CDFF;'>↔ Изменить размер выбранного тома</b>", cResize));
    auto* rzRow = new QHBoxLayout();
    auto* rzSpin = new QDoubleSpinBox(cResize);
    rzSpin->setRange(1.0, 32000.0);
    rzSpin->setDecimals(1);
    rzSpin->setSuffix(" ГБ");
    auto* rzBtn = new QPushButton("Применить размер", cResize);
    rzBtn->setStyleSheet(btnAccent);
    rzRow->addWidget(rzSpin, 1);
    rzRow->addWidget(rzBtn);
    rl->addLayout(rzRow);
    actGrid->addWidget(cResize, 0, 0);

    // 2. Объединение томов
    auto* cMerge = new QFrame(page);
    cMerge->setStyleSheet(cardStyle);
    auto* ml = new QVBoxLayout(cMerge);
    ml->setContentsMargins(12, 10, 12, 10);
    ml->addWidget(new QLabel("<b style='color:#24D37F;'>🔗 Объединить два тома на одном диске</b>", cMerge));
    auto* mgRow = new QHBoxLayout();
    auto* mgPrimCombo = new QComboBox(cMerge);
    auto* mgSecCombo = new QComboBox(cMerge);
    auto* mgBtn = new QPushButton("Объединить", cMerge);
    mgBtn->setStyleSheet("QPushButton{background:rgba(36,211,127,0.22);color:#7CE070;border:1px solid rgba(36,211,127,0.48);border-radius:7px;padding:6px 12px;font-weight:700;}");
    mgRow->addWidget(new QLabel("Осн:", cMerge));
    mgRow->addWidget(mgPrimCombo, 1);
    mgRow->addWidget(new QLabel("+Втор:", cMerge));
    mgRow->addWidget(mgSecCombo, 1);
    mgRow->addWidget(mgBtn);
    ml->addLayout(mgRow);
    actGrid->addWidget(cMerge, 0, 1);

    // 3. Конвертация ФС и MBR -> GPT
    auto* cFs = new QFrame(page);
    cFs->setStyleSheet(cardStyle);
    auto* fl = new QHBoxLayout(cFs);
    fl->setContentsMargins(12, 8, 12, 8);
    fl->addWidget(new QLabel("<b style='color:#F59E0B;'>🔄 Конвертация ФС / MBR→GPT:</b>", cFs));
    auto* fsCombo = new QComboBox(cFs);
    fsCombo->addItems({"FAT32 → NTFS (без потери данных)", "Форматировать в NTFS", "Форматировать в exFAT", "Форматировать в FAT32"});
    auto* fsBtn = new QPushButton("Конвертировать том", cFs);
    fsBtn->setStyleSheet(btnSub);
    auto* mbrValBtn = new QPushButton("Проверить MBR→GPT", cFs);
    mbrValBtn->setStyleSheet(btnSub);
    auto* mbrConvBtn = new QPushButton("Конвертировать диск в GPT", cFs);
    mbrConvBtn->setStyleSheet("QPushButton{background:rgba(245,158,11,0.20);color:#FCD34D;border:1px solid rgba(245,158,11,0.45);border-radius:7px;padding:6px 12px;font-weight:700;}");
    fl->addWidget(fsCombo, 1);
    fl->addWidget(fsBtn);
    fl->addWidget(mbrValBtn);
    fl->addWidget(mbrConvBtn);
    actGrid->addWidget(cFs, 1, 0, 1, 2);
    root->addLayout(actGrid);

    auto* logEdit = new QPlainTextEdit(page);
    logEdit->setReadOnly(true);
    logEdit->setMaximumHeight(90);
    logEdit->setPlaceholderText("Журнал операций с разделами…");
    logEdit->setStyleSheet("QPlainTextEdit{background:rgba(8,12,22,0.85);color:#CBD5E1;border:1px solid rgba(255,255,255,0.10);border-radius:8px;font-size:11.5px;padding:6px;}");
    root->addWidget(logEdit);

    auto partsStore = std::make_shared<QVector<DiskPartitionInfo>>();
    auto reloadParts = [tbl, mgPrimCombo, mgSecCombo, partsStore, logEdit]() {
        logEdit->appendPlainText("Сканирование дисков и разделов…");
        QPointer<QTableWidget> tblP(tbl);
        QPointer<QComboBox> p1(mgPrimCombo), p2(mgSecCombo);
        QPointer<QPlainTextEdit> logP(logEdit);
        std::thread([tblP, p1, p2, partsStore, logP]() {
            auto list = StereoPartitionEngine::scanPartitions();
            QMetaObject::invokeMethod(qApp, [tblP, p1, p2, partsStore, logP, list]() {
                if (!tblP) return;
                *partsStore = list;
                tblP->setRowCount(list.size());
                if (p1) p1->clear();
                if (p2) p2->clear();
                for (int i = 0; i < list.size(); ++i) {
                    const auto& it = list[i];
                    tblP->setItem(i, 0, new QTableWidgetItem(QString("Диск %1 • Раздел %2 (%3)").arg(it.diskNumber).arg(it.partitionNumber).arg(it.diskModel.left(18))));
                    tblP->setItem(i, 1, new QTableWidgetItem(it.driveLetter.isEmpty() ? "—" : (it.driveLetter + ":")));
                    tblP->setItem(i, 2, new QTableWidgetItem(it.label.isEmpty() ? (it.isSystem ? "Система" : "Том") : it.label));
                    tblP->setItem(i, 3, new QTableWidgetItem(it.fileSystem + " / " + it.partitionStyle));
                    tblP->setItem(i, 4, new QTableWidgetItem(QString("%1 ГБ").arg(it.sizeGb, 0, 'f', 1)));
                    tblP->setItem(i, 5, new QTableWidgetItem(QString("%1 ГБ").arg(it.freeGb, 0, 'f', 1)));
                    tblP->setItem(i, 6, new QTableWidgetItem(QString("%1 – %2 ГБ").arg(it.minSizeGb, 0, 'f', 1).arg(it.maxSizeGb, 0, 'f', 1)));
                    if (!it.driveLetter.isEmpty()) {
                        const QString itemLbl = QString("%1: (Диск %2, %3 ГБ)").arg(it.driveLetter).arg(it.diskNumber).arg(it.sizeGb, 0, 'f', 1);
                        if (p1) p1->addItem(itemLbl, i);
                        if (p2) p2->addItem(itemLbl, i);
                    }
                }
                if (logP) logP->appendPlainText(QString("Найдено разделов: %1").arg(list.size()));
            }, Qt::QueuedConnection);
        }).detach();
    };

    connect(refreshBtn, &QPushButton::clicked, page, reloadParts);
    connect(tbl, &QTableWidget::currentCellChanged, page, [rzSpin, partsStore](int row, int, int, int) {
        if (row >= 0 && row < partsStore->size()) {
            const auto& it = (*partsStore)[row];
            rzSpin->setRange(qMax(1.0, it.minSizeGb), qMax(it.sizeGb, it.maxSizeGb));
            rzSpin->setValue(it.sizeGb);
        }
    });

    connect(rzBtn, &QPushButton::clicked, page, [page, tbl, rzSpin, partsStore, logEdit, reloadParts]() {
        const int row = tbl->currentRow();
        if (row < 0 || row >= partsStore->size()) { QMessageBox::warning(page, "Том", "Выберите раздел в таблице."); return; }
        const auto it = (*partsStore)[row];
        const double newGb = rzSpin->value();
        if (QMessageBox::warning(page, "Изменение размера тома",
                QString("Изменить размер тома %1: (Диск %2, Раздел %3) с %4 ГБ до %5 ГБ?\n\nРекомендуется предварительно создать точку восстановления / резервную копию.")
                    .arg(it.driveLetter).arg(it.diskNumber).arg(it.partitionNumber).arg(it.sizeGb, 0, 'f', 1).arg(newGb, 0, 'f', 1),
                QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
        QPointer<QPlainTextEdit> logP(logEdit);
        std::thread([it, newGb, logP, reloadParts]() {
            QString err;
            bool ok = StereoPartitionEngine::resizePartitionGb(it.diskNumber, it.partitionNumber, newGb, [logP](const QString& l) {
                QMetaObject::invokeMethod(qApp, [logP, l]() { if (logP) logP->appendPlainText(l); }, Qt::QueuedConnection);
            }, &err);
            QMetaObject::invokeMethod(qApp, [logP, ok, err, reloadParts]() {
                if (logP) logP->appendPlainText(ok ? "✓ Размер тома изменён!" : ("✕ Ошибка: " + err));
                if (ok) reloadParts();
            }, Qt::QueuedConnection);
        }).detach();
    });

    connect(mgBtn, &QPushButton::clicked, page, [page, mgPrimCombo, mgSecCombo, partsStore, logEdit, reloadParts]() {
        const int i1 = mgPrimCombo->currentData().toInt();
        const int i2 = mgSecCombo->currentData().toInt();
        if (i1 == i2 || i1 < 0 || i2 < 0 || i1 >= partsStore->size() || i2 >= partsStore->size()) {
            QMessageBox::warning(page, "Объединение", "Выберите два разных тома на одном диске.");
            return;
        }
        const auto p1 = (*partsStore)[i1];
        const auto p2 = (*partsStore)[i2];
        if (QMessageBox::warning(page, "Объединение томов",
                QString("Объединить %1: и %2:?\nВсе файлы с %2: будут перенесены в %1:\\Merged_%2, после чего том %2: будет удалён, а %1: расширен.")
                    .arg(p1.driveLetter, p2.driveLetter),
                QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
        QPointer<QPlainTextEdit> logP(logEdit);
        std::thread([p1, p2, logP, reloadParts]() {
            QString err;
            bool ok = StereoPartitionEngine::mergePartitions(p1, p2, "Merged_" + p2.driveLetter, [logP](const QString& l) {
                QMetaObject::invokeMethod(qApp, [logP, l]() { if (logP) logP->appendPlainText(l); }, Qt::QueuedConnection);
            }, &err);
            QMetaObject::invokeMethod(qApp, [logP, ok, err, reloadParts]() {
                if (logP) logP->appendPlainText(ok ? "✓ Объединение завершено!" : ("✕ Ошибка: " + err));
                if (ok) reloadParts();
            }, Qt::QueuedConnection);
        }).detach();
    });

    connect(fsBtn, &QPushButton::clicked, page, [page, tbl, fsCombo, partsStore, logEdit, reloadParts]() {
        const int row = tbl->currentRow();
        if (row < 0 || row >= partsStore->size()) { QMessageBox::warning(page, "ФС", "Выберите раздел в таблице."); return; }
        const auto it = (*partsStore)[row];
        const int mode = fsCombo->currentIndex();
        const bool lossless = (mode == 0);
        const QString fs = (mode <= 1) ? "NTFS" : (mode == 2 ? "exFAT" : "FAT32");
        const QString warn = lossless
            ? QString("Конвертировать том %1: из FAT32 в NTFS без потери данных?").arg(it.driveLetter)
            : QString("ВНИМАНИЕ! Форматирование тома %1: в %2 УДАЛИТ ВСЕ ДАННЫЕ на этом томе! Продолжить?").arg(it.driveLetter, fs);
        if (QMessageBox::warning(page, "Конвертация ФС", warn, QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
        QPointer<QPlainTextEdit> logP(logEdit);
        std::thread([it, fs, lossless, logP, reloadParts]() {
            QString err;
            bool ok = StereoPartitionEngine::convertFileSystem(it.driveLetter, fs, lossless, [logP](const QString& l) {
                QMetaObject::invokeMethod(qApp, [logP, l]() { if (logP) logP->appendPlainText(l); }, Qt::QueuedConnection);
            }, &err);
            QMetaObject::invokeMethod(qApp, [logP, ok, err, reloadParts]() {
                if (logP) logP->appendPlainText(ok ? "✓ Конвертация ФС завершена!" : ("✕ Ошибка: " + err));
                if (ok) reloadParts();
            }, Qt::QueuedConnection);
        }).detach();
    });

    auto runMbrGpt = [page, tbl, partsStore, logEdit, reloadParts](bool validateOnly) {
        const int row = tbl->currentRow();
        if (row < 0 || row >= partsStore->size()) { QMessageBox::warning(page, "MBR→GPT", "Выберите раздел нужного диска."); return; }
        const int dNum = (*partsStore)[row].diskNumber;
        if (!validateOnly && QMessageBox::warning(page, "Конвертация MBR → GPT",
                QString("Конвертировать Диск %1 из MBR в GPT? После конвертации переключите режим загрузки в BIOS на UEFI.").arg(dNum),
                QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
        QPointer<QPlainTextEdit> logP(logEdit);
        std::thread([dNum, validateOnly, logP, reloadParts]() {
            QString err;
            bool ok = StereoPartitionEngine::convertMbrToGpt(dNum, validateOnly, [logP](const QString& l) {
                QMetaObject::invokeMethod(qApp, [logP, l]() { if (logP) logP->appendPlainText(l); }, Qt::QueuedConnection);
            }, &err);
            QMetaObject::invokeMethod(qApp, [logP, ok, err, validateOnly, reloadParts]() {
                if (logP) logP->appendPlainText(ok ? (validateOnly ? "✓ Диск готов к конвертации MBR→GPT!" : "✓ Диск конвертирован в GPT!") : ("✕ " + err));
                if (ok && !validateOnly) reloadParts();
            }, Qt::QueuedConnection);
        }).detach();
    };
    connect(mbrValBtn, &QPushButton::clicked, page, [runMbrGpt]() { runMbrGpt(true); });
    connect(mbrConvBtn, &QPushButton::clicked, page, [runMbrGpt]() { runMbrGpt(false); });

    reloadParts();
    return page;
}

QWidget* StereoPartitionManagersWidget::createOsAndUsbTab() {
    auto* page = new QWidget();
    page->setStyleSheet("background:transparent;");
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(12);

    const QString cardStyle = "QFrame{background:rgba(255,255,255,0.045);border:1px solid rgba(96,205,255,0.22);border-radius:10px;}QLabel{border:none;background:transparent;}";
    const QString btnAccent = "QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:7px;padding:7px 14px;font-weight:700;font-size:12px;}QPushButton:hover{background:#8AE0FF;}";
    const QString btnSub = "QPushButton{background:rgba(255,255,255,0.08);color:#E2E8F0;border:1px solid rgba(255,255,255,0.16);border-radius:7px;padding:6px 12px;font-size:12px;}";

    // Карточка 1: Перенос ОС Windows на новый SSD / NVMe
    auto* osCard = new QFrame(page);
    osCard->setStyleSheet(cardStyle);
    auto* ol = new QVBoxLayout(osCard);
    ol->setContentsMargins(14, 12, 14, 12);
    ol->setSpacing(8);
    ol->addWidget(new QLabel("<b style='color:#60CDFF;font-size:13.5px;'>🚀 Перенос ОС Windows 11 на другой SSD / NVMe</b><br>"
                             "<span style='color:#94A3B8;font-size:11.5px;'>Создаёт GPT-разметку (EFI 260 МБ + MSR + NTFS), переносит систему C:\\ и прописывает загрузчик UEFI через bcdboot.</span>", osCard));
    auto* osRow = new QHBoxLayout();
    auto* osDiskCombo = new QComboBox(osCard);
    auto* osRefreshBtn = new QPushButton("↻ Обновить диски", osCard);
    osRefreshBtn->setStyleSheet(btnSub);
    auto* osStartBtn = new QPushButton("▶ Начать перенос ОС", osCard);
    osStartBtn->setStyleSheet("QPushButton{background:rgba(245,158,11,0.22);color:#FCD34D;border:1px solid rgba(245,158,11,0.48);border-radius:7px;padding:7px 14px;font-weight:700;}");
    osRow->addWidget(new QLabel("Целевой диск (ВСЕ данные на нём будут очищены!):", osCard));
    osRow->addWidget(osDiskCombo, 1);
    osRow->addWidget(osRefreshBtn);
    osRow->addWidget(osStartBtn);
    ol->addLayout(osRow);
    root->addWidget(osCard);

    // Карточка 2: Создание загрузочной USB-флешки
    auto* usbCard = new QFrame(page);
    usbCard->setStyleSheet(cardStyle);
    auto* ul = new QVBoxLayout(usbCard);
    ul->setContentsMargins(14, 12, 14, 12);
    ul->setSpacing(8);
    ul->addWidget(new QLabel("<b style='color:#24D37F;font-size:13.5px;'>💿 Создание загрузочного носителя (USB из ISO-образа)</b><br>"
                             "<span style='color:#94A3B8;font-size:11.5px;'>Поддерживает Windows 11 / 10 и Linux ISO. Для UEFI FAT32 автоматически делит install.wim > 4 ГБ через DISM /Split-Image.</span>", usbCard));
    auto* isoRow = new QHBoxLayout();
    auto* isoEdit = new QLineEdit(usbCard);
    isoEdit->setPlaceholderText("Путь к ISO-образу (например, Win11_24H2_Russian_x64.iso)…");
    isoEdit->setStyleSheet("QLineEdit{background:rgba(10,16,28,0.85);color:#fff;border:1px solid rgba(96,205,255,0.32);border-radius:7px;padding:6px 10px;}");
    auto* isoPickBtn = new QPushButton("📂 Выбрать ISO…", usbCard);
    isoPickBtn->setStyleSheet(btnSub);
    isoRow->addWidget(isoEdit, 1);
    isoRow->addWidget(isoPickBtn);
    ul->addLayout(isoRow);

    auto* usbRow = new QHBoxLayout();
    auto* usbDiskCombo = new QComboBox(usbCard);
    auto* usbSchemeCombo = new QComboBox(usbCard);
    usbSchemeCombo->addItems({"GPT (UEFI — рекомендуется для Win 11)", "MBR (Legacy BIOS / CSM)"});
    auto* usbStartBtn = new QPushButton("🔥 Создать загрузочную USB", usbCard);
    usbStartBtn->setStyleSheet(btnAccent);
    usbRow->addWidget(new QLabel("USB-накопитель:", usbCard));
    usbRow->addWidget(usbDiskCombo, 1);
    usbRow->addWidget(usbSchemeCombo);
    usbRow->addWidget(usbStartBtn);
    ul->addLayout(usbRow);
    root->addWidget(usbCard);

    auto* logEdit = new QPlainTextEdit(page);
    logEdit->setReadOnly(true);
    logEdit->setPlaceholderText("Ход переноса ОС или записи загрузочной USB-флешки…");
    logEdit->setStyleSheet("QPlainTextEdit{background:rgba(8,12,22,0.85);color:#CBD5E1;border:1px solid rgba(255,255,255,0.10);border-radius:8px;font-size:11.5px;padding:8px;}");
    root->addWidget(logEdit, 1);

    auto reloadDisks = [osDiskCombo, usbDiskCombo]() {
        QPointer<QComboBox> c1(osDiskCombo), c2(usbDiskCombo);
        std::thread([c1, c2]() {
            auto disks = StereoPartitionEngine::scanPhysicalDisks();
            QMetaObject::invokeMethod(qApp, [c1, c2, disks]() {
                if (c1) c1->clear();
                if (c2) c2->clear();
                for (const auto& d : disks) {
                    const QString lbl = QString("Диск %1 — %2 (%3 ГБ, %4, %5)")
                        .arg(d.diskNumber).arg(d.friendlyName).arg(d.sizeGb, 0, 'f', 1).arg(d.busType, d.partitionStyle);
                    if (!d.isSystem && !d.isRemovable && c1) c1->addItem(lbl, d.diskNumber);
                    if (!d.isSystem && d.isRemovable && c2) c2->addItem("🔌 " + lbl, d.diskNumber);
                }
                if (c1 && c1->count() == 0) c1->addItem("Нет свободных несистемных SSD/HDD", -1);
                if (c2 && c2->count() == 0) c2->addItem("USB-флешка не обнаружена — вставьте и нажмите «Обновить»", -1);
            }, Qt::QueuedConnection);
        }).detach();
    };

    connect(osRefreshBtn, &QPushButton::clicked, page, reloadDisks);
    connect(isoPickBtn, &QPushButton::clicked, page, [page, isoEdit]() {
        const QString f = QFileDialog::getOpenFileName(page, "Выберите ISO-образ ОС", QString(), "ISO образы (*.iso)");
        if (!f.isEmpty()) isoEdit->setText(f);
    });

    connect(osStartBtn, &QPushButton::clicked, page, [page, osDiskCombo, logEdit]() {
        const int dNum = osDiskCombo->currentData().toInt();
        if (dNum < 0) { QMessageBox::warning(page, "Перенос ОС", "Выберите целевой несистемный диск."); return; }
        if (QMessageBox::warning(page, "ВНИМАНИЕ — Перенос ОС",
                QString("Все данные на Диске %1 будут ПОЛНОСТЬЮ УДАЛЕНЫ, после чего на него будет перенесена Windows 11.\nПродолжить?").arg(dNum),
                QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
        QPointer<QPlainTextEdit> logP(logEdit);
        std::thread([dNum, logP]() {
            QString err;
            bool ok = StereoPartitionEngine::migrateOsToDisk(dNum, [logP](const QString& l) {
                QMetaObject::invokeMethod(qApp, [logP, l]() { if (logP) logP->appendPlainText(l); }, Qt::QueuedConnection);
            }, &err);
            QMetaObject::invokeMethod(qApp, [logP, ok, err]() {
                if (logP) logP->appendPlainText(ok ? "✓ Перенос ОС успешно завершён!" : ("✕ Ошибка: " + err));
            }, Qt::QueuedConnection);
        }).detach();
    });

    connect(usbStartBtn, &QPushButton::clicked, page, [page, usbDiskCombo, isoEdit, usbSchemeCombo, logEdit]() {
        const int dNum = usbDiskCombo->currentData().toInt();
        const QString iso = isoEdit->text().trimmed();
        if (dNum < 0) { QMessageBox::warning(page, "Загрузочная USB", "Подключите USB-флешку и нажмите «Обновить диски»."); return; }
        if (iso.isEmpty() || !QFileInfo::exists(iso)) { QMessageBox::warning(page, "Загрузочная USB", "Выберите существующий ISO-файл."); return; }
        if (QMessageBox::warning(page, "Создание загрузочной USB",
                QString("Все данные на USB-диске %1 будут УДАЛЕНЫ и записан образ:\n%2\nПродолжить?").arg(dNum).arg(iso),
                QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) return;
        const bool uefi = (usbSchemeCombo->currentIndex() == 0);
        QPointer<QPlainTextEdit> logP(logEdit);
        std::thread([dNum, iso, uefi, logP]() {
            QString err;
            bool ok = StereoPartitionEngine::createBootableUsb(dNum, iso, uefi, [logP](const QString& l) {
                QMetaObject::invokeMethod(qApp, [logP, l]() { if (logP) logP->appendPlainText(l); }, Qt::QueuedConnection);
            }, &err);
            QMetaObject::invokeMethod(qApp, [logP, ok, err]() {
                if (logP) logP->appendPlainText(ok ? "✓ Загрузочная флешка готова!" : ("✕ Ошибка: " + err));
            }, Qt::QueuedConnection);
        }).detach();
    });

    reloadDisks();
    return page;
}

QWidget* StereoPartitionManagersWidget::createDuplicatesAiTab() {
    auto* page = new QWidget();
    page->setStyleSheet("background:transparent;");
    auto* root = new QVBoxLayout(page);
    root->setContentsMargins(6, 6, 6, 6);
    root->setSpacing(9);

    const QString btnAccent = "QPushButton{background:#60CDFF;color:#001F2A;border:none;border-radius:7px;padding:6px 14px;font-weight:700;font-size:12px;}QPushButton:hover{background:#8AE0FF;}";
    const QString btnAi = "QPushButton{background:rgba(180,160,255,0.22);color:#E0D4FF;border:1px solid rgba(180,160,255,0.50);border-radius:7px;padding:6px 14px;font-weight:700;font-size:12px;}QPushButton:hover{background:rgba(180,160,255,0.36);color:#fff;}";
    const QString btnSub = "QPushButton{background:rgba(255,255,255,0.08);color:#E2E8F0;border:1px solid rgba(255,255,255,0.16);border-radius:7px;padding:6px 11px;font-size:12px;}";

    // Верхняя панель настроек поиска дублей
    auto* topRow = new QHBoxLayout();
    auto* dirEdit = new QLineEdit(QDir::homePath(), page);
    dirEdit->setStyleSheet("QLineEdit{background:rgba(10,16,28,0.85);color:#fff;border:1px solid rgba(96,205,255,0.32);border-radius:7px;padding:5px 10px;}");
    auto* pickBtn = new QPushButton("📂 Папка / Диск…", page);
    pickBtn->setStyleSheet(btnSub);
    auto* typeCombo = new QComboBox(page);
    typeCombo->addItems({"Все файлы", "Фото", "Видео", "Документы", "Архивы / ISO", "Музыка", "Установщики"});
    auto* minSzCombo = new QComboBox(page);
    minSzCombo->addItem("от 100 КБ", 102400ULL);
    minSzCombo->addItem("от 1 МБ", 1048576ULL);
    minSzCombo->addItem("от 10 МБ", 10485760ULL);
    minSzCombo->addItem("от 50 МБ", 52428800ULL);
    minSzCombo->setCurrentIndex(1);
    auto* nameCopiesChk = new QCheckBox("Искать похожие копии (1)", page);
    nameCopiesChk->setChecked(true);
    nameCopiesChk->setStyleSheet("color:#E2E8F0;font-size:11.5px;");
    auto* scanBtn = new QPushButton("🔍 Найти дубли", page);
    scanBtn->setStyleSheet(btnAccent);

    topRow->addWidget(dirEdit, 1);
    topRow->addWidget(pickBtn);
    topRow->addWidget(typeCombo);
    topRow->addWidget(minSzCombo);
    topRow->addWidget(nameCopiesChk);
    topRow->addWidget(scanBtn);
    root->addLayout(topRow);

    // Панель ИИ-анализа (локальный + облачный) и удаления
    auto* aiRow = new QHBoxLayout();
    auto* aiModeCombo = new QComboBox(page);
    aiModeCombo->addItem("ИИ: Гибрид (Локальный + Облако)", 2);
    aiModeCombo->addItem("ИИ: Только локальная LLM (Ollama/LM Studio)", 1);
    aiModeCombo->addItem("ИИ: Облачный / Бесплатный API", 0);
    auto* aiBtn = new QPushButton("✨ Проанализировать дубли через ИИ", page);
    aiBtn->setStyleSheet(btnAi);
    auto* autoMarkBtn = new QPushButton("☑ Отметить дубли (оставить 1 оригинал)", page);
    autoMarkBtn->setStyleSheet(btnSub);
    auto* delBtn = new QPushButton("🗑 Удалить отмеченные в Корзину", page);
    delBtn->setStyleSheet("QPushButton{background:rgba(255,110,125,0.20);color:#FF99A4;border:1px solid rgba(255,110,125,0.45);border-radius:7px;padding:6px 12px;font-weight:700;font-size:12px;}");
    aiRow->addWidget(aiModeCombo);
    aiRow->addWidget(aiBtn);
    aiRow->addWidget(autoMarkBtn);
    aiRow->addStretch();
    aiRow->addWidget(delBtn);
    root->addLayout(aiRow);

    auto* statusLbl = new QLabel("Выберите папку или диск и нажмите «Найти дубли» (SHA-256 + умный поиск копий + анализ ИИ).", page);
    statusLbl->setStyleSheet("color:#94A3B8;font-size:11.5px;");
    root->addWidget(statusLbl);

    auto* tree = new QTreeWidget(page);
    tree->setColumnCount(4);
    tree->setHeaderLabels({"Группа / Файл (отметьте лишние)", "Тип совпадения", "Размер", "Путь"});
    tree->setColumnWidth(0, 260);
    tree->setColumnWidth(1, 135);
    tree->setColumnWidth(2, 90);
    tree->header()->setStretchLastSection(true);
    tree->setStyleSheet("QTreeWidget{background:rgba(12,18,30,0.82);color:#F1F5F9;border:1px solid rgba(255,255,255,0.12);border-radius:8px;font-size:12px;}");
    root->addWidget(tree, 2);

    auto* aiOut = new QPlainTextEdit(page);
    aiOut->setReadOnly(true);
    aiOut->setMaximumHeight(120);
    aiOut->setPlaceholderText("Здесь появятся рекомендации ИИ (локальной LLM или облачного API) по безопасному удалению найденных дубликатов…");
    aiOut->setStyleSheet("QPlainTextEdit{background:rgba(16,14,32,0.85);color:#E9D5FF;border:1px solid rgba(180,160,255,0.32);border-radius:8px;font-size:12px;padding:8px;}");
    root->addWidget(aiOut, 1);

    auto groupsStore = std::make_shared<QVector<DuplicateGroup>>();
    auto cancelFlag = std::make_shared<std::atomic_bool>(false);

    connect(pickBtn, &QPushButton::clicked, page, [page, dirEdit]() {
        const QString d = QFileDialog::getExistingDirectory(page, "Выберите папку или диск для поиска дублей", dirEdit->text());
        if (!d.isEmpty()) dirEdit->setText(QDir::toNativeSeparators(d));
    });

    connect(scanBtn, &QPushButton::clicked, page, [dirEdit, typeCombo, minSzCombo, nameCopiesChk, scanBtn, statusLbl, tree, groupsStore, cancelFlag]() {
        const QString dir = dirEdit->text().trimmed();
        if (dir.isEmpty() || !QDir(dir).exists()) return;
        scanBtn->setEnabled(false);
        cancelFlag->store(false);
        const int fIdx = typeCombo->currentIndex();
        const quint64 minB = minSzCombo->currentData().toULongLong();
        const bool incCopy = nameCopiesChk->isChecked();
        QPointer<QTreeWidget> trP(tree);
        QPointer<QLabel> stP(statusLbl);
        QPointer<QPushButton> btnP(scanBtn);

        std::thread([dir, fIdx, minB, incCopy, trP, stP, btnP, groupsStore, cancelFlag]() {
            auto res = StereoPartitionEngine::scanDuplicates(dir, fIdx, minB, incCopy, *cancelFlag, [stP](const QString& m) {
                QMetaObject::invokeMethod(qApp, [stP, m]() { if (stP) stP->setText("⏳ " + m); }, Qt::QueuedConnection);
            });
            QMetaObject::invokeMethod(qApp, [trP, stP, btnP, groupsStore, res]() {
                if (btnP) btnP->setEnabled(true);
                if (!trP) return;
                *groupsStore = res;
                trP->clear();
                quint64 wastedBytes = 0;
                for (int i = 0; i < res.size(); ++i) {
                    const auto& g = res[i];
                    wastedBytes += g.sizeBytes * quint64(qMax(0, g.files.size() - 1));
                    auto* gIt = new QTreeWidgetItem(trP);
                    gIt->setText(0, QString("📦 Группа #%1 (%2 файла)").arg(i + 1).arg(g.files.size()));
                    gIt->setText(1, g.matchKind);
                    gIt->setText(2, fmtSize(g.sizeBytes));
                    gIt->setForeground(0, QColor("#60CDFF"));
                    for (int k = 0; k < g.files.size(); ++k) {
                        const auto& f = g.files[k];
                        auto* fIt = new QTreeWidgetItem(gIt);
                        fIt->setFlags(fIt->flags() | Qt::ItemIsUserCheckable);
                        fIt->setCheckState(0, f.suggestedDelete ? Qt::Checked : Qt::Unchecked);
                        fIt->setText(0, (k == 0 ? "★ Оригинал: " : "Дубль: ") + f.name);
                        fIt->setText(1, QDateTime::fromMSecsSinceEpoch(f.modifiedMs).toString("dd.MM.yyyy"));
                        fIt->setText(2, fmtSize(f.sizeBytes));
                        fIt->setText(3, f.path);
                        fIt->setData(0, Qt::UserRole, f.path);
                    }
                    gIt->setExpanded(i < 15);
                }
                if (stP) stP->setText(QString("✓ Найдено групп: %1 • Можно освободить: %2").arg(res.size()).arg(fmtSize(wastedBytes)));
            }, Qt::QueuedConnection);
        }).detach();
    });

    connect(autoMarkBtn, &QPushButton::clicked, page, [tree]() {
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            auto* g = tree->topLevelItem(i);
            for (int k = 0; k < g->childCount(); ++k) {
                g->child(k)->setCheckState(0, k == 0 ? Qt::Unchecked : Qt::Checked);
            }
        }
    });

    connect(aiBtn, &QPushButton::clicked, page, [aiBtn, aiModeCombo, aiOut, groupsStore]() {
        if (groupsStore->isEmpty()) { aiOut->setPlainText("Сначала выполните поиск дубликатов."); return; }
        aiBtn->setEnabled(false);
        aiOut->setPlainText("⏳ ИИ анализирует найденные дубликаты…");
        const int mode = aiModeCombo->currentData().toInt();
        QPointer<QPlainTextEdit> outP(aiOut);
        QPointer<QPushButton> btnP(aiBtn);
        std::thread([mode, outP, btnP, groupsStore]() {
            QString prov;
            QString ans = StereoPartitionEngine::analyzeDuplicatesWithAi(*groupsStore, mode, &prov);
            QMetaObject::invokeMethod(qApp, [outP, btnP, ans, prov]() {
                if (btnP) btnP->setEnabled(true);
                if (outP) outP->setPlainText((prov.isEmpty() ? "" : ("[" + prov + "]\n")) + ans);
            }, Qt::QueuedConnection);
        }).detach();
    });

    connect(delBtn, &QPushButton::clicked, page, [page, tree, statusLbl]() {
        QStringList toDel;
        QVector<QTreeWidgetItem*> items;
        for (int i = 0; i < tree->topLevelItemCount(); ++i) {
            auto* g = tree->topLevelItem(i);
            for (int k = 0; k < g->childCount(); ++k) {
                auto* ch = g->child(k);
                if (ch->checkState(0) == Qt::Checked) {
                    toDel << ch->data(0, Qt::UserRole).toString();
                    items.append(ch);
                }
            }
        }
        if (toDel.isEmpty()) { QMessageBox::information(page, "Удаление", "Отметьте галочкой дубликаты для удаления."); return; }
        if (QMessageBox::question(page, "Удалить дубликаты в Корзину",
                QString("Переместить отмеченные дубликаты (%1 шт.) в Корзину?").arg(toDel.size())) != QMessageBox::Yes) return;
        int okCnt = 0;
        for (int i = 0; i < toDel.size(); ++i) {
            if (sendToTrash(toDel[i])) {
                ++okCnt;
                delete items[i];
            }
        }
        statusLbl->setText(QString("🗑 Перемещено в Корзину: %1 из %2 файлов.").arg(okCnt).arg(toDel.size()));
    });

    return page;
}
