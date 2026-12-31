#include "WinVersionInfo.h"
#include <windows.h>

namespace {
    QString readHkLmStr(const wchar_t* subKey, const wchar_t* valName) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subKey, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
            return QString();
        }
        wchar_t buf[512]{};
        DWORD sz = sizeof(buf) - sizeof(wchar_t);
        DWORD type = 0;
        QString out;
        if (RegQueryValueExW(hKey, valName, nullptr, &type, reinterpret_cast<LPBYTE>(buf), &sz) == ERROR_SUCCESS &&
            (type == REG_SZ || type == REG_EXPAND_SZ)) {
            out = QString::fromWCharArray(buf).trimmed();
        }
        RegCloseKey(hKey);
        return out;
    }

    DWORD readHkLmDword(const wchar_t* subKey, const wchar_t* valName, DWORD fallback = 0) {
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subKey, 0, KEY_READ | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS) {
            return fallback;
        }
        DWORD val = fallback;
        DWORD sz = sizeof(val);
        DWORD type = 0;
        if (RegQueryValueExW(hKey, valName, nullptr, &type, reinterpret_cast<LPBYTE>(&val), &sz) != ERROR_SUCCESS ||
            type != REG_DWORD) {
            val = fallback;
        }
        RegCloseKey(hKey);
        return val;
    }

    QString inferDisplayVersion(int build) {
        if (build >= 26300) return "26H2";
        if (build >= 26200) return "25H2";
        if (build >= 26100) return "24H2";
        if (build >= 22631) return "23H2";
        if (build >= 22621) return "22H2";
        if (build >= 22000) return "21H2";
        // Windows 10 builds
        if (build >= 19045) return "22H2";
        if (build >= 19044) return "21H2";
        if (build >= 19043) return "21H1";
        if (build >= 19042) return "20H2";
        if (build >= 19041) return "2004";
        if (build >= 18363) return "1909";
        if (build >= 18362) return "1903";
        if (build >= 17763) return "1809";
        return QString();
    }
}

QString WinOsDetails::shortBadge() const {
    QString ver = displayVersion.isEmpty() ? inferDisplayVersion(buildNumber) : displayVersion;
    if (isWin11()) {
        return QString("Win 11 %1 • %2.%3").arg(ver.isEmpty() ? QString("?") : ver).arg(buildNumber).arg(ubr);
    }
    if (isWin10()) {
        return QString("Win 10 %1 • %2.%3").arg(ver.isEmpty() ? QString("?") : ver).arg(buildNumber).arg(ubr);
    }
    return QString("Win %1 • %2.%3").arg(ver.isEmpty() ? QString("?") : ver).arg(buildNumber).arg(ubr);
}

QString WinOsDetails::fullSummary() const {
    QString ver = displayVersion.isEmpty() ? inferDisplayVersion(buildNumber) : displayVersion;
    QString s = QString("%1 %2 (сборка %3.%4)").arg(edition, ver).arg(buildNumber).arg(ubr);
    if (!experiencePack.isEmpty()) {
        s += QString(", Experience Pack %1").arg(experiencePack);
    }
    return s;
}

WinOsDetails WinVersionInfo::current() {
    static WinOsDetails cached;
    static bool loaded = false;
    if (loaded) return cached;

    constexpr wchar_t kCv[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    cached.buildNumber = readHkLmStr(kCv, L"CurrentBuildNumber").toInt();
    cached.ubr = static_cast<int>(readHkLmDword(kCv, L"UBR", 0));
    cached.displayVersion = readHkLmStr(kCv, L"DisplayVersion");
    if (cached.displayVersion.isEmpty()) {
        cached.displayVersion = readHkLmStr(kCv, L"ReleaseId");
    }
    if (cached.displayVersion.isEmpty()) {
        cached.displayVersion = inferDisplayVersion(cached.buildNumber);
    }

    QString prod = readHkLmStr(kCv, L"ProductName");
    if (cached.buildNumber >= 22000 && prod.contains("Windows 10")) {
        // Microsoft оставляет "Windows 10" в реестре ProductName даже на Win11 21H2–26H2
        prod.replace("Windows 10", "Windows 11");
    }
    cached.edition = prod.isEmpty() ? (cached.buildNumber >= 22000 ? "Windows 11" : "Windows 10") : prod;

    // Попытка прочитать версию Feature Experience Pack (Windows 11 21H2–26H2)
    QString exp = readHkLmStr(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\UX\\Settings", L"FeatureExperiencePackVersion");
    cached.experiencePack = exp;

    loaded = true;
    return cached;
}
