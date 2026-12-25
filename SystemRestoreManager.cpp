#include "SystemRestoreManager.h"
#include "AppLogger.h"
#include <windows.h>
#include <shellapi.h>
#include <QProcess>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QDateTime>
#include <QSettings>
#include <algorithm>

namespace {
    QString runHiddenPowerShell(const QString& script, int timeoutMs, int* exitCodeOut = nullptr, QString* stderrOut = nullptr) {
        QProcess p;
        p.setProgram("powershell.exe");
        p.setArguments({"-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden", "-ExecutionPolicy", "Bypass", "-Command",
                        "[Console]::OutputEncoding=[System.Text.Encoding]::UTF8; " + script});
        p.start();
        if (!p.waitForFinished(timeoutMs)) {
            p.kill();
            if (exitCodeOut) *exitCodeOut = -1;
            if (stderrOut) *stderrOut = "Превышено время ожидания PowerShell.";
            return {};
        }
        if (exitCodeOut) *exitCodeOut = p.exitCode();
        if (stderrOut) *stderrOut = QString::fromUtf8(p.readAllStandardError()).trimmed();
        return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    }

    QString formatWmiDate(const QString& raw) {
        // Формат WMI DMTF: yyyyMMddHHmmss.ffffff+zzz
        if (raw.size() >= 14) {
            QDateTime dt = QDateTime::fromString(raw.left(14), "yyyyMMddHHmmss");
            if (dt.isValid()) return dt.toString("dd.MM.yyyy HH:mm");
        }
        return raw;
    }

    QString mapRestoreType(int code) {
        switch (code) {
        case 0: return "Установка программы";
        case 1: return "Удаление программы";
        case 10: return "Драйвер устройства";
        case 12: return "Изменение системы";
        case 13: return "Отмена";
        default: return "Системная точка";
        }
    }
}

bool SystemRestoreManager::isRunningAsAdmin() {
    BOOL isAdmin = FALSE;
    SID_IDENTIFIER_AUTHORITY ntAuth = SECURITY_NT_AUTHORITY;
    PSID adminGroup = nullptr;
    if (AllocateAndInitializeSid(&ntAuth, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &adminGroup)) {
        CheckTokenMembership(nullptr, adminGroup, &isAdmin);
        FreeSid(adminGroup);
    }
    return isAdmin == TRUE;
}

bool SystemRestoreManager::ensureProtectionEnabled(QString* errorOut) {
    if (!isRunningAsAdmin()) {
        if (errorOut) *errorOut = "Для управления точками восстановления требуются права администратора.";
        return false;
    }
    // Снимаем ограничение Windows «не чаще 1 точки раз в 24 часа»
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE,
                        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SystemRestore",
                        0, nullptr, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &hKey, nullptr) == ERROR_SUCCESS) {
        DWORD zero = 0;
        RegSetValueExW(hKey, L"SystemRestorePointCreationFrequency", 0, REG_DWORD,
                       reinterpret_cast<const BYTE*>(&zero), sizeof(zero));
        RegCloseKey(hKey);
    }

    int code = 0;
    QString err;
    runHiddenPowerShell("Enable-ComputerRestore -Drive ($env:SystemDrive + '\\') -ErrorAction Stop", 20000, &code, &err);
    if (code != 0) {
        if (errorOut) *errorOut = err.isEmpty() ? "Не удалось включить защиту системы на системном диске." : err;
        return false;
    }
    return true;
}

bool SystemRestoreManager::createRestorePoint(const QString& description, QString* errorOut) {
    if (!isRunningAsAdmin()) {
        if (errorOut) *errorOut = "Для создания точки восстановления запустите StereoTweaker от имени администратора.";
        return false;
    }
    QString prepErr;
    ensureProtectionEnabled(&prepErr);

    QString safeDesc = description.trimmed();
    if (safeDesc.isEmpty()) {
        safeDesc = QString("StereoTweaker Win11 (%1)").arg(QDateTime::currentDateTime().toString("dd.MM.yyyy HH:mm"));
    }
    safeDesc.replace("'", "''");

    int code = 0;
    QString err;
    const QString script = QString(
        "Checkpoint-Computer -Description '%1' -RestorePointType 'MODIFY_SETTINGS' -ErrorAction Stop"
    ).arg(safeDesc);
    runHiddenPowerShell(script, 90000, &code, &err);
    if (code != 0) {
        AppLogger::log("SystemRestoreManager: createRestorePoint error: " + err);
        if (errorOut) *errorOut = err.isEmpty() ? "Не удалось создать точку восстановления Windows." : err;
        return false;
    }

    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("Restore/LastCreatedIso", QDateTime::currentDateTime().toString(Qt::ISODate));
    st.setValue("Restore/LastDescription", description.trimmed());
    st.sync();
    AppLogger::log("SystemRestoreManager: создана точка восстановления: " + description);
    return true;
}

QVector<RestorePointInfo> SystemRestoreManager::listRestorePoints(QString* errorOut) {
    QVector<RestorePointInfo> out;
    int code = 0;
    QString err;
    const QString script =
        "$pts = @(Get-ComputerRestorePoint -ErrorAction Stop | Select-Object SequenceNumber, Description, CreationTime, RestorePointType);"
        "if($pts.Count -eq 0){ '[]' } else { $pts | ConvertTo-Json -Compress }";
    const QString jsonStr = runHiddenPowerShell(script, 25000, &code, &err);
    if (code != 0) {
        if (errorOut) {
            *errorOut = isRunningAsAdmin()
                ? (err.isEmpty() ? "Не удалось получить список точек восстановления." : err)
                : "Для просмотра точек восстановления запустите программу от имени администратора.";
        }
        return out;
    }
    if (jsonStr.isEmpty() || jsonStr == "[]") return out;

    QJsonDocument doc = QJsonDocument::fromJson(jsonStr.toUtf8());
    QJsonArray arr;
    if (doc.isArray()) arr = doc.array();
    else if (doc.isObject()) arr.append(doc.object());

    for (const QJsonValue& v : arr) {
        QJsonObject o = v.toObject();
        RestorePointInfo info;
        info.sequenceNumber = o["SequenceNumber"].toInt();
        info.description = o["Description"].toString();
        info.creationTime = formatWmiDate(o["CreationTime"].toString());
        info.restoreType = mapRestoreType(o["RestorePointType"].toInt(12));
        out.append(info);
    }
    std::sort(out.begin(), out.end(), [](const RestorePointInfo& a, const RestorePointInfo& b) {
        return a.sequenceNumber > b.sequenceNumber;
    });
    return out;
}

bool SystemRestoreManager::restoreToPoint(int sequenceNumber, QString* errorOut) {
    if (!isRunningAsAdmin()) {
        if (errorOut) *errorOut = "Для восстановления системы требуются права администратора.";
        return false;
    }
    if (sequenceNumber <= 0) {
        if (errorOut) *errorOut = "Некорректный номер точки восстановления.";
        return false;
    }
    int code = 0;
    QString err;
    const QString script = QString("Restore-Computer -RestorePoint %1 -Confirm:$false -ErrorAction Stop").arg(sequenceNumber);
    runHiddenPowerShell(script, 30000, &code, &err);
    if (code != 0) {
        if (errorOut) *errorOut = err.isEmpty() ? "Не удалось запустить восстановление системы." : err;
        return false;
    }
    return true;
}

void SystemRestoreManager::openWindowsRestoreWizard() {
    ShellExecuteW(nullptr, L"runas", L"rstrui.exe", nullptr, nullptr, SW_SHOWNORMAL);
}

QString SystemRestoreManager::lastCreatedSummary() {
    QSettings st("StereoTipLab", "StereoTweaker");
    const QString iso = st.value("Restore/LastCreatedIso").toString();
    const QString desc = st.value("Restore/LastDescription").toString();
    if (iso.isEmpty()) return "Точка восстановления через StereoTweaker ещё не создавалась.";
    QDateTime dt = QDateTime::fromString(iso, Qt::ISODate);
    return QString("Последняя точка: %1 (%2)")
        .arg(desc.isEmpty() ? "StereoTweaker" : desc,
             dt.isValid() ? dt.toString("dd.MM.yyyy HH:mm") : iso);
}
