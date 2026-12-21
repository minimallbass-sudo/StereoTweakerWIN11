#pragma once
#include <QWidget>
#include <windows.h>
#include <dwmapi.h>
#include "WinVersionInfo.h"

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif

#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

#ifndef DWMWA_MICA_EFFECT
#define DWMWA_MICA_EFFECT 1029
#endif

enum Win11CornerPreference {
    DWMWCP_DEFAULT_VAL = 0,
    DWMWCP_DONOTROUND_VAL = 1,
    DWMWCP_ROUND_VAL = 2,
    DWMWCP_ROUNDSMALL_VAL = 3
};

enum Win11BackdropType {
    DWMSBT_AUTO_VAL = 0,
    DWMSBT_NONE_VAL = 1,
    DWMSBT_MAINWINDOW_VAL = 2,      // Mica
    DWMSBT_TRANSIENTWINDOW_VAL = 3, // Acrylic
    DWMSBT_TABBEDWINDOW_VAL = 4     // Mica Alt
};

class Win11Backdrop {
public:
    enum class Material {
        None,
        Mica,
        Acrylic,
        Tabbed
    };

    static void applyToWidget(QWidget* widget, Material material = Material::Mica, bool darkMode = true) {
        if (!widget) return;

        HWND hwnd = reinterpret_cast<HWND>(widget->winId());
        if (!hwnd || !IsWindow(hwnd)) return;

        const WinOsDetails os = WinVersionInfo::current();

        BOOL dark = darkMode ? TRUE : FALSE;
        DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));

        if (os.isWin11()) {
            DWORD corner = DWMWCP_ROUND_VAL;
            DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
        }

        if (os.supportsSystemBackdropType()) {
            // Windows 11 22H2 / 23H2 / 24H2 / 25H2 / 26H2+ (build 22621+)
            DWORD backdrop = DWMSBT_MAINWINDOW_VAL;
            switch (material) {
            case Material::None:    backdrop = DWMSBT_NONE_VAL; break;
            case Material::Mica:    backdrop = DWMSBT_MAINWINDOW_VAL; break;
            case Material::Acrylic: backdrop = DWMSBT_TRANSIENTWINDOW_VAL; break;
            case Material::Tabbed:  backdrop = DWMSBT_TABBEDWINDOW_VAL; break;
            }
            DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));
        } else if (os.supportsMica()) {
            // Windows 11 21H2 (build 22000): DWMWA_SYSTEMBACKDROP_TYPE ещё не было, используем DWMWA_MICA_EFFECT
            BOOL enableMica = (material != Material::None) ? TRUE : FALSE;
            DwmSetWindowAttribute(hwnd, DWMWA_MICA_EFFECT, &enableMica, sizeof(enableMica));
        }
    }
};
