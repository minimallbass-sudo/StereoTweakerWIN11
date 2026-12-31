#pragma once
#include <QString>

struct WinOsDetails {
    QString edition;          // e.g. "Windows 11 Pro"
    QString displayVersion;   // e.g. "21H2", "22H2", "23H2", "24H2", "25H2", "26H2"
    int buildNumber = 0;      // e.g. 22000, 22621, 22631, 26100, 26200, 26300
    int ubr = 0;              // e.g. 9974
    QString experiencePack;   // e.g. "1000.26100.385.0"

    bool isWin11() const { return buildNumber >= 22000; }
    bool isWin10() const { return buildNumber >= 10240 && buildNumber < 22000; }
    bool is22H2OrNewer() const { return buildNumber >= 22621; }
    bool is23H2OrNewer() const { return buildNumber >= 22631; }
    bool is24H2OrNewer() const { return buildNumber >= 26100; }
    bool is25H2OrNewer() const { return buildNumber >= 26200; }
    bool is26H2OrNewer() const { return buildNumber >= 26300; }

    // Флаги совместимости для всех версий Windows 11 (21H2 – 26H2+)
    bool supportsMica() const { return buildNumber >= 22000; }
    bool supportsSystemBackdropType() const { return buildNumber >= 22621; } // 21H2 использует DWMWA_MICA_EFFECT (1029)
    bool hasWordPadFeature() const { return buildNumber < 26100; }           // WordPad удалён начиная с 24H2
    bool usesModernOverlayCache() const { return buildNumber >= 26100; }     // 24H2–26H2 требуют blank.ico в C:\Windows + очистку кэша
    bool hasModernStartLayout() const { return buildNumber >= 26100; }

    QString shortBadge() const;
    QString fullSummary() const;
};

class WinVersionInfo {
public:
    static WinOsDetails current();
};
