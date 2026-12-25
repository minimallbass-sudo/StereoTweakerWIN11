#include "ContextMenuPresets.h"
#include <windows.h>
#include <shlobj.h>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QCoreApplication>

namespace {
    QString currentExeNative() {
        return QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    }
    QString shellBaseForTarget(ContextTarget target) {
        switch (target) {
        case ContextTarget::DesktopBackground: return "Software\\Classes\\DesktopBackground\\Shell";
        case ContextTarget::FolderBackground:  return "Software\\Classes\\Directory\\Background\\shell";
        case ContextTarget::Folders:           return "Software\\Classes\\Directory\\shell";
        case ContextTarget::AllFiles:          return "Software\\Classes\\*\\shell";
        case ContextTarget::FileExtension:     return "Software\\Classes\\*\\shell";
        }
        return "Software\\Classes\\DesktopBackground\\Shell";
    }

    bool regKeyExists(HKEY root, const QString& path) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(root, path.toStdWString().c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
            return false;
        }
        RegCloseKey(hKey);
        return true;
    }

    bool writeRegStr(HKEY hKey, const wchar_t* name, const QString& val) {
        std::wstring w = val.toStdWString();
        return RegSetValueExW(hKey, name, 0, REG_SZ,
                              reinterpret_cast<const BYTE*>(w.c_str()),
                              static_cast<DWORD>((w.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    }

    bool writeShellEntry(const QString& keyPath,
                         const QString& title,
                         const QString& command,
                         const QString& icon,
                         bool runAsAdmin,
                         QString* errorOut) {
        HKEY hItem = nullptr;
        LONG res = RegCreateKeyExW(HKEY_CURRENT_USER, keyPath.toStdWString().c_str(),
                                   0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hItem, nullptr);
        if (res != ERROR_SUCCESS) {
            if (errorOut) *errorOut = QString("Ошибка создания ключа %1 (код %2)").arg(keyPath).arg(res);
            return false;
        }

        writeRegStr(hItem, nullptr, title);
        writeRegStr(hItem, L"MUIVerb", title);
        if (!icon.isEmpty()) writeRegStr(hItem, L"Icon", icon);
        if (runAsAdmin) writeRegStr(hItem, L"HasLUAShield", "");

        HKEY hCmd = nullptr;
        QString cmdPath = keyPath + "\\command";
        if (RegCreateKeyExW(HKEY_CURRENT_USER, cmdPath.toStdWString().c_str(),
                            0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &hCmd, nullptr) == ERROR_SUCCESS) {
            writeRegStr(hCmd, nullptr, command);
            RegCloseKey(hCmd);
        }

        RegCloseKey(hItem);
        return true;
    }

    bool writeCascadingMenu(const QString& baseShellPath,
                            const QString& rootKeyName,
                            const QString& menuTitle,
                            const QString& icon,
                            const QStringList& folders,
                            bool isMove,
                            QString* errorOut) {
        QString rootPath = baseShellPath + "\\" + rootKeyName;
        RegDeleteTreeW(HKEY_CURRENT_USER, rootPath.toStdWString().c_str());

        if (folders.isEmpty()) return true;

        HKEY hRoot = nullptr;
        LONG res = RegCreateKeyExW(HKEY_CURRENT_USER, rootPath.toStdWString().c_str(),
                                   0, nullptr, REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hRoot, nullptr);
        if (res != ERROR_SUCCESS) {
            if (errorOut) *errorOut = QString("Ошибка создания каскадного меню %1 (код %2)").arg(menuTitle).arg(res);
            return false;
        }

        writeRegStr(hRoot, L"MUIVerb", menuTitle);
        writeRegStr(hRoot, L"SubCommands", "");
        if (!icon.isEmpty()) writeRegStr(hRoot, L"Icon", icon);
        RegCloseKey(hRoot);

        for (int i = 0; i < folders.size(); ++i) {
            QString nativeDest = QDir::toNativeSeparators(folders[i]);
            QFileInfo fi(nativeDest);
            QString label = fi.fileName().isEmpty() ? nativeDest : QString("%1  (%2)").arg(fi.fileName(), nativeDest);

            QString safeDest = nativeDest;
            safeDest.replace("'", "''");

            QString psAction = isMove ? "Move-Item" : "Copy-Item -Recurse";
            QString cmd = QString("powershell.exe -NoProfile -WindowStyle Hidden -Command \"%1 -LiteralPath '%2' -Destination '%3' -Force\"")
                              .arg(psAction, "%1", safeDest);

            QString subKeyPath = QString("%1\\shell\\dest_%2").arg(rootPath).arg(i, 2, 10, QChar('0'));
            writeShellEntry(subKeyPath, label, cmd, "shell32.dll,4", false, errorOut);
        }

        return true;
    }
}

QVector<ContextPresetItem> ContextMenuPresets::loadPresets() {
    QVector<ContextPresetItem> list;

    list.append({
        "StereoPreset_QuickRenameClip",
        "Быстро переименовать (из буфера обмена)",
        "Переименовывает файл или папку в последний текст из буфера обмена (расширение сохраняется)",
        {ContextTarget::AllFiles, ContextTarget::Folders},
        "powershell.exe -NoProfile -WindowStyle Hidden -Command \"$n=(Get-Clipboard -Raw); if($n){ $n=($n -split '\\r?\\n')[0].Trim() -replace '[\\\\/:*?\\\"<>|]','_'; if($n){ $f=Get-Item -LiteralPath '%1'; if(-not $f.PSIsContainer -and $f.Extension -and -not $n.EndsWith($f.Extension,[System.StringComparison]::OrdinalIgnoreCase)){ $n+=$f.Extension }; Rename-Item -LiteralPath '%1' -NewName $n } }\"",
        "imageres.dll,-5306",
        false,
        false
    });

    list.append({
        "StereoPreset_ReplaceCodeFromClip",
        "Вставить с полной заменой кода (из буфера)",
        "Полностью заменяет содержимое текстового файла или кода текстом из буфера обмена (UTF-8) в 1 клик",
        {ContextTarget::AllFiles},
        "powershell.exe -NoProfile -WindowStyle Hidden -Command \"$c=Get-Clipboard -Raw; if($null -ne $c){ [System.IO.File]::WriteAllText('%1', $c, [System.Text.UTF8Encoding]::new($false)) }\"",
        "imageres.dll,-102",
        false,
        false
    });

    const QString exePath = currentExeNative();

    list.append({
        "StereoPreset_CopyFileCode",
        "Копировать код / содержимое файла",
        "Копирует весь текст или код внутри файла напрямую в буфер обмена без открытия Блокнота и без окна PowerShell",
        {ContextTarget::AllFiles},
        QString("\"%1\" --copy-content \"%2\"").arg(exePath, "%1"),
        "shell32.dll,-16763",
        false,
        false
    });

    list.append({
        "StereoPreset_CopyName",
        "Копировать имя (файл / папка)",
        "Одним кликом мгновенно копирует только имя выбранного файла или папки без полного пути и без окна PowerShell",
        {ContextTarget::AllFiles, ContextTarget::Folders},
        QString("\"%1\" --copy-name \"%2\"").arg(exePath, "%1"),
        "shell32.dll,-16763",
        false,
        false
    });

    list.append({
        "StereoPreset_DefenderExclusion",
        "Добавить в исключения Защитника Windows",
        "Добавляет выбранный файл или папку в исключения Microsoft Defender",
        {ContextTarget::AllFiles, ContextTarget::Folders},
        "powershell.exe -NoProfile -WindowStyle Hidden -Command \"Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile -Command Add-MpPreference -ExclusionPath ''%1'''\"",
        "imageres.dll,-102",
        true,
        false
    });

    list.append({
        "StereoPreset_Sha256",
        "Вычислить SHA-256 файла",
        "Показывает хеш-сумму SHA-256 файла и копирует её в буфер обмена",
        {ContextTarget::AllFiles},
        "powershell.exe -NoProfile -NoExit -Command \"$h=(Get-FileHash -LiteralPath '%1' -Algorithm SHA256).Hash; $h | Set-Clipboard; Write-Host 'SHA-256 (скопировано):' $h -ForegroundColor Cyan\"",
        "imageres.dll,-109",
        false,
        false
    });

    list.append({
        "StereoPreset_BlockFirewall",
        "Заблокировать в Брандмауэре Windows",
        "Создаёт исходящее правило блокировки доступа в интернет для выбранного файла",
        {ContextTarget::AllFiles},
        "powershell.exe -NoProfile -WindowStyle Hidden -Command \"Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile -Command New-NetFirewallRule -DisplayName ''Block %1'' -Direction Outbound -Program ''%1'' -Action Block'\"",
        "imageres.dll,-105",
        true,
        false
    });

    list.append({
        "StereoPreset_ToggleHidden",
        "Показать / скрыть скрытые файлы",
        "Переключает отображение скрытых файлов и папок в Проводнике",
        {ContextTarget::DesktopBackground, ContextTarget::FolderBackground},
        "powershell.exe -NoProfile -WindowStyle Hidden -Command \"$p='HKCU:\\Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced'; $v=(Get-ItemProperty $p Hidden).Hidden; Set-ItemProperty $p Hidden $(if($v -eq 1){2}else{1}); (New-Object -ComObject Shell.Application).Windows() | ForEach-Object {$_.Refresh()}\"",
        "shell32.dll,-16748",
        false,
        false
    });

    list.append({
        "StereoPreset_TakeOwnership",
        "Стать владельцем (Take Ownership)",
        "Выдаёт полные права администратора на выбранный файл или папку",
        {ContextTarget::AllFiles, ContextTarget::Folders},
        "powershell.exe -NoProfile -WindowStyle Hidden -Command \"Start-Process cmd -Verb RunAs -ArgumentList '/c takeown /f \\\"%1\\\" /r /d y && icacls \\\"%1\\\" /grant Administrators:F /t'\"",
        "imageres.dll,-78",
        true,
        false
    });

    list.append({
        "StereoPreset_AdminPS",
        "PowerShell (Администратор) здесь",
        "Открывает PowerShell с правами администратора прямо в текущей папке",
        {ContextTarget::DesktopBackground, ContextTarget::FolderBackground},
        "powershell.exe -NoProfile -WindowStyle Hidden -Command \"Start-Process powershell -Verb RunAs -ArgumentList '-NoExit -Command Set-Location ''%V'''\"",
        "powershell.exe,0",
        true,
        false
    });

    list.append({
        "StereoPreset_RestartExplorer",
        "Перезапустить Проводник",
        "Мгновенно перезапускает explorer.exe при зависании панели задач",
        {ContextTarget::DesktopBackground},
        "cmd.exe /c taskkill /f /im explorer.exe & start explorer.exe",
        "explorer.exe,0",
        false,
        false
    });

    list.append({
        "StereoPreset_KillHung",
        "Завершить зависшие программы",
        "Принудительно закрывает все процессы со статусом «Не отвечает»",
        {ContextTarget::DesktopBackground},
        "taskkill.exe /f /fi \"status eq not responding\"",
        "taskmgr.exe,0",
        false,
        false
    });

    list.append({
        "StereoPreset_CopyCleanPath",
        "Копировать путь без кавычек",
        "Копирует полный путь к файлу или папке в буфер обмена без кавычек и без окна PowerShell",
        {ContextTarget::AllFiles, ContextTarget::Folders},
        QString("\"%1\" --copy-path \"%2\"").arg(exePath, "%1"),
        "shell32.dll,-16763",
        false,
        false
    });

    list.append({
        "StereoPreset_ClearClipboard",
        "Очистить буфер обмена",
        "Мгновенно очищает буфер обмена Windows без мелькания консоли",
        {ContextTarget::DesktopBackground},
        QString("\"%1\" --clear-clipboard").arg(exePath),
        "shell32.dll,-16762",
        false,
        false
    });

    for (auto& item : list) {
        if (!item.targets.isEmpty()) {
            QString keyPath = shellBaseForTarget(item.targets.first()) + "\\" + item.id;
            item.isEnabled = regKeyExists(HKEY_CURRENT_USER, keyPath);
        }
    }

    return list;
}

bool ContextMenuPresets::setPresetEnabled(ContextPresetItem& preset, bool enable, QString* errorOut) {
    bool allOk = true;
    for (ContextTarget tgt : preset.targets) {
        QString keyPath = shellBaseForTarget(tgt) + "\\" + preset.id;
        if (enable) {
            if (!writeShellEntry(keyPath, preset.title, preset.command, preset.icon, preset.runAsAdmin, errorOut)) {
                allOk = false;
            }
        } else {
            LONG res = RegDeleteTreeW(HKEY_CURRENT_USER, keyPath.toStdWString().c_str());
            if (res != ERROR_SUCCESS && res != ERROR_FILE_NOT_FOUND) {
                if (errorOut) *errorOut = QString("Ошибка удаления пресета (код %1)").arg(res);
                allOk = false;
            }
        }
    }

    if (allOk) {
        preset.isEnabled = enable;
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    }
    return allOk;
}

bool ContextMenuPresets::addQuickCommand(ContextTarget target,
                                         const QString& title,
                                         const QString& rawCommand,
                                         bool runAsAdmin,
                                         QString* errorOut) {
    QString cleanTitle = title.trimmed();
    QString cleanCmd = rawCommand.trimmed();
    if (cleanTitle.isEmpty() || cleanCmd.isEmpty()) {
        if (errorOut) *errorOut = "Укажите название и команду.";
        return false;
    }

    QString finalCmd = cleanCmd;
    if (runAsAdmin) {
        QString escaped = cleanCmd;
        escaped.replace("'", "''");
        finalCmd = QString("powershell.exe -NoProfile -WindowStyle Hidden -Command "
                           "\"Start-Process cmd -Verb RunAs -ArgumentList '/k %1'\"").arg(escaped);
    }

    QString keyName = QString("StereoQuick_%1").arg(QDateTime::currentMSecsSinceEpoch());
    QString keyPath = shellBaseForTarget(target) + "\\" + keyName;

    bool ok = writeShellEntry(keyPath, cleanTitle, finalCmd, "cmd.exe,0", runAsAdmin, errorOut);
    if (ok) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}

bool ContextMenuPresets::setEntrySeparator(const ScannedMenuEntry& entry, bool sepBefore, bool sepAfter, QString* errorOut) {
    if (entry.hiveName == "SYS" || entry.isHandler || entry.regKeyPath.isEmpty()) {
        if (errorOut) *errorOut = "Сепаратор в реестре поддерживается для обычных shell-пунктов меню.";
        return false;
    }

    HKEY root = (entry.hiveName == "HKLM") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    HKEY hKey = nullptr;
    LONG openRes = RegOpenKeyExW(root, entry.regKeyPath.toStdWString().c_str(),
                                 0, KEY_READ | KEY_SET_VALUE | KEY_WOW64_64KEY, &hKey);
    if (openRes != ERROR_SUCCESS && root == HKEY_LOCAL_MACHINE) {
        // Создаём пользовательское перекрытие в HKCU, чтобы разделитель применился даже без прав записи в HKLM
        openRes = RegCreateKeyExW(HKEY_CURRENT_USER, entry.regKeyPath.toStdWString().c_str(),
                                  0, nullptr, REG_OPTION_NON_VOLATILE,
                                  KEY_READ | KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &hKey, nullptr);
    }
    if (openRes != ERROR_SUCCESS) {
        if (errorOut) *errorOut = QString("Нет прав для изменения разделителя у этого пункта (код %1). Перезапустите от имени администратора.").arg(openRes);
        return false;
    }

    // Сохраняем остальные биты CommandFlags и переключаем 0x20 / 0x40
    DWORD flags = 0;
    DWORD type = 0, sz = sizeof(DWORD);
    if (RegQueryValueExW(hKey, L"CommandFlags", nullptr, &type, reinterpret_cast<LPBYTE>(&flags), &sz) != ERROR_SUCCESS || type != REG_DWORD) {
        flags = 0;
    }
    flags &= ~(0x20u | 0x40u);
    if (sepBefore) flags |= 0x20u; // ECF_SEPARATORBEFORE
    if (sepAfter)  flags |= 0x40u; // ECF_SEPARATORAFTER

    LONG res = ERROR_SUCCESS;
    if (flags == 0) {
        res = RegDeleteValueW(hKey, L"CommandFlags");
        if (res == ERROR_FILE_NOT_FOUND) res = ERROR_SUCCESS;
    } else {
        res = RegSetValueExW(hKey, L"CommandFlags", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&flags), sizeof(flags));
    }

    // Обязательно пишем/удаляем строковые SeparatorBefore и SeparatorAfter (именно их читает классический Explorer!)
    const wchar_t emptyStr[] = L"";
    if (sepBefore) RegSetValueExW(hKey, L"SeparatorBefore", 0, REG_SZ, reinterpret_cast<const BYTE*>(emptyStr), sizeof(emptyStr));
    else RegDeleteValueW(hKey, L"SeparatorBefore");

    if (sepAfter) RegSetValueExW(hKey, L"SeparatorAfter", 0, REG_SZ, reinterpret_cast<const BYTE*>(emptyStr), sizeof(emptyStr));
    else RegDeleteValueW(hKey, L"SeparatorAfter");

    RegCloseKey(hKey);
    if (res != ERROR_SUCCESS) {
        if (errorOut) *errorOut = QString("Ошибка записи разделителя (код %1).").arg(res);
        return false;
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

bool ContextMenuPresets::setEntryPosition(const ScannedMenuEntry& entry, const QString& position, QString* errorOut) {
    if (entry.hiveName == "SYS" || entry.isHandler || entry.regKeyPath.isEmpty()) {
        if (errorOut) *errorOut = "Позицию (Вверх / Вниз) можно задать только для обычных shell-пунктов.";
        return false;
    }

    HKEY root = (entry.hiveName == "HKLM") ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    HKEY hKey = nullptr;
    LONG openRes = RegOpenKeyExW(root, entry.regKeyPath.toStdWString().c_str(), 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &hKey);
    if (openRes != ERROR_SUCCESS) {
        if (errorOut) *errorOut = QString("Нет прав для изменения позиции пункта (код %1). Запустите от имени администратора.").arg(openRes);
        return false;
    }

    bool ok = true;
    if (position.isEmpty() || position == "Default") {
        LONG r = RegDeleteValueW(hKey, L"Position");
        ok = (r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND);
    } else {
        ok = writeRegStr(hKey, L"Position", position); // "Top" или "Bottom"
    }

    RegCloseKey(hKey);
    if (!ok) {
        if (errorOut) *errorOut = "Ошибка записи Position в реестр.";
        return false;
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

QStringList ContextMenuPresets::loadQuickFolders() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("ContextMenu/QuickTargetFolders").toStringList();
}

bool ContextMenuPresets::addQuickFolder(const QString& folderPath, QString* errorOut) {
    QString clean = QDir::toNativeSeparators(folderPath.trimmed());
    if (clean.isEmpty() || !QDir(clean).exists()) {
        if (errorOut) *errorOut = "Указанная папка не существует.";
        return false;
    }

    QStringList folders = loadQuickFolders();
    if (!folders.contains(clean, Qt::CaseInsensitive)) {
        folders.append(clean);
        QSettings st("StereoTipLab", "StereoTweaker");
        st.setValue("ContextMenu/QuickTargetFolders", folders);
    }
    return syncMoveCopyMenus(errorOut);
}

bool ContextMenuPresets::removeQuickFolder(const QString& folderPath, QString* errorOut) {
    QString clean = QDir::toNativeSeparators(folderPath.trimmed());
    QStringList folders = loadQuickFolders();
    folders.removeAll(clean);

    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("ContextMenu/QuickTargetFolders", folders);
    return syncMoveCopyMenus(errorOut);
}

bool ContextMenuPresets::syncMoveCopyMenus(QString* errorOut) {
    QStringList folders = loadQuickFolders();
    bool ok = true;

    const QVector<ContextTarget> targets = {ContextTarget::AllFiles, ContextTarget::Folders};
    for (ContextTarget tgt : targets) {
        QString base = shellBaseForTarget(tgt);
        if (!writeCascadingMenu(base, "StereoMoveTo", "Переместить в...", "imageres.dll,-5303", folders, true, errorOut)) {
            ok = false;
        }
        if (!writeCascadingMenu(base, "StereoCopyTo", "Копировать в...", "imageres.dll,-5302", folders, false, errorOut)) {
            ok = false;
        }
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return ok;
}

bool ContextMenuPresets::isTopBarLabelsEnabled() {
    QSettings st("StereoTipLab", "StereoTweaker");
    return st.value("ContextMenu/TopBarLabels", true).toBool();
}

bool ContextMenuPresets::setTopBarLabelsEnabled(bool enabled, QString* infoOut) {
    QSettings st("StereoTipLab", "StereoTweaker");
    st.setValue("ContextMenu/TopBarLabels", enabled);

    if (infoOut) {
        *infoOut = enabled
            ? "Подписи верхних кнопок включены (в конфиге)."
            : "Подписи верхних кнопок выключены в конфиге. В Windows 11 24H2+ скрытие в системе требует XAML-мода.";
    }
    return true;
}

void ContextMenuPresets::migrateSilentCopyPresets() {
    static const QSet<QString> kSilentIds = {
        "StereoPreset_CopyName",
        "StereoPreset_CopyCleanPath",
        "StereoPreset_CopyFileCode",
        "StereoPreset_ClearClipboard"
    };
    auto presets = loadPresets();
    for (auto& p : presets) {
        if (!kSilentIds.contains(p.id) || !p.isEnabled) continue;
        // Перезаписываем команду в реестре на актуальный бесшумный путь exe (без PowerShell/cmd)
        setPresetEnabled(p, true, nullptr);
    }
}