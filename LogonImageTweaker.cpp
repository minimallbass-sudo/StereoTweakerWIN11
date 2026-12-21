// LogonImageTweaker.cpp
#include "LogonImageTweaker.h"
#include <windows.h>
#include <QDir>
#include <QFileInfo>

namespace {
    constexpr wchar_t kCspPath[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\PersonalizationCSP";
}

QString LogonImageTweaker::currentLockScreenImage() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kCspPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return QString();
    }
    wchar_t buf[1024];
    DWORD sz = sizeof(buf);
    DWORD type = 0;
    QString out;
    if (RegQueryValueExW(hKey, L"LockScreenImagePath", nullptr, &type, reinterpret_cast<LPBYTE>(buf), &sz) == ERROR_SUCCESS &&
        type == REG_SZ) {
        out = QString::fromWCharArray(buf);
    }
    RegCloseKey(hKey);
    return out;
}

bool LogonImageTweaker::setLockScreenImage(const QString& imagePath, QString* errorOut) {
    QString nativePath = QDir::toNativeSeparators(imagePath.trimmed());
    if (!QFileInfo::exists(nativePath)) {
        if (errorOut) *errorOut = "Файл изображения не найден.";
        return false;
    }

    HKEY hKey = nullptr;
    LONG res = RegCreateKeyExW(HKEY_LOCAL_MACHINE, kCspPath, 0, nullptr,
                               REG_OPTION_NON_VOLATILE, KEY_WRITE, nullptr, &hKey, nullptr);
    if (res != ERROR_SUCCESS) {
        if (errorOut) *errorOut = QString("Нет прав администратора для PersonalizationCSP (код %1)").arg(res);
        return false;
    }

    DWORD status = 1;
    RegSetValueExW(hKey, L"LockScreenImageStatus", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&status), sizeof(status));

    std::wstring wPath = nativePath.toStdWString();
    DWORD bytes = static_cast<DWORD>((wPath.size() + 1) * sizeof(wchar_t));
    RegSetValueExW(hKey, L"LockScreenImagePath", 0, REG_SZ, reinterpret_cast<const BYTE*>(wPath.c_str()), bytes);
    RegSetValueExW(hKey, L"LockScreenImageUrl", 0, REG_SZ, reinterpret_cast<const BYTE*>(wPath.c_str()), bytes);
    RegCloseKey(hKey);
    return true;
}

bool LogonImageTweaker::resetLockScreenImage(QString* errorOut) {
    LONG res = RegDeleteTreeW(HKEY_LOCAL_MACHINE, kCspPath);
    if (res != ERROR_SUCCESS && res != ERROR_FILE_NOT_FOUND) {
        if (errorOut) *errorOut = QString("Не удалось сбросить картинку экрана входа (код %1)").arg(res);
        return false;
    }
    return true;
}