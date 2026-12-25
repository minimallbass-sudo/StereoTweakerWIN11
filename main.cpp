#include <windows.h>
#include <shellapi.h>
#include <string>
#include <fstream>
#include <sstream>
#include <QApplication>
#include <QFont>
#include <QIcon>
#include <QFileInfo>
#include "MainWindow.h"
#include "AppLogger.h"
#include "NativeModEngine.h"
#include "StereoTalkEngine.h"
#include "ContextMenuPresets.h"
#include <QSystemTrayIcon>
#include <QSettings>

namespace {
    void copyWideTextToClipboard(const std::wstring& text) {
        if (!OpenClipboard(nullptr)) return;
        EmptyClipboard();
        const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hMem) {
            void* dst = GlobalLock(hMem);
            if (dst) {
                memcpy(dst, text.c_str(), bytes);
                GlobalUnlock(hMem);
                SetClipboardData(CF_UNICODETEXT, hMem);
            } else {
                GlobalFree(hMem);
            }
        }
        CloseClipboard();
    }

    // Мгновенная бесшумная обработка пунктов контекстного меню (без окна PowerShell/cmd!)
    bool handleSilentCliAction() {
        int argcW = 0;
        LPWSTR* argvW = CommandLineToArgvW(GetCommandLineW(), &argcW);
        if (!argvW) return false;
        bool handled = false;
        if (argcW >= 2) {
            std::wstring flag = argvW[1];
            if (flag == L"--copy-name" && argcW >= 3) {
                std::wstring path = argvW[2];
                while (path.size() > 1 && (path.back() == L'\\' || path.back() == L'/')) path.pop_back();
                size_t pos = path.find_last_of(L"\\/");
                std::wstring name = (pos == std::wstring::npos) ? path : path.substr(pos + 1);
                copyWideTextToClipboard(name);
                handled = true;
            } else if (flag == L"--copy-path" && argcW >= 3) {
                copyWideTextToClipboard(argvW[2]);
                handled = true;
            } else if (flag == L"--copy-content" && argcW >= 3) {
                HANDLE hFile = CreateFileW(argvW[2], GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (hFile != INVALID_HANDLE_VALUE) {
                    LARGE_INTEGER fsz{};
                    if (GetFileSizeEx(hFile, &fsz) && fsz.QuadPart > 0 && fsz.QuadPart <= 16LL * 1024 * 1024) {
                        std::string raw(static_cast<size_t>(fsz.QuadPart), '\0');
                        DWORD rd = 0;
                        if (ReadFile(hFile, raw.data(), static_cast<DWORD>(raw.size()), &rd, nullptr)) {
                            raw.resize(rd);
                            // Strip UTF-8 BOM if present
                            if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) {
                                raw.erase(0, 3);
                            }
                            int wlen = MultiByteToWideChar(CP_UTF8, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
                            if (wlen > 0) {
                                std::wstring wtext(wlen, L'\0');
                                MultiByteToWideChar(CP_UTF8, 0, raw.data(), static_cast<int>(raw.size()), wtext.data(), wlen);
                                copyWideTextToClipboard(wtext);
                            }
                        }
                    }
                    CloseHandle(hFile);
                }
                handled = true;
            } else if (flag == L"--clear-clipboard") {
                if (OpenClipboard(nullptr)) {
                    EmptyClipboard();
                    CloseClipboard();
                }
                handled = true;
            }
        }
        LocalFree(argvW);
        return handled;
    }
}

int main(int argc, char* argv[]) {
    if (handleSilentCliAction()) {
        return 0;
    }

    QApplication app(argc, argv);
    app.setApplicationName("StereoTweaker");
    app.setOrganizationName("StereoTipLab");
    app.setApplicationVersion("1.2.10");
    AppLogger::init();
    app.setFont(QFont("Segoe UI Variable", 10));
    app.setQuitOnLastWindowClosed(false);

    const QString appDir = QCoreApplication::applicationDirPath();
    if (QFileInfo::exists(appDir + "/assets/app.ico")) {
        app.setWindowIcon(QIcon(appDir + "/assets/app.ico"));
    } else if (QFileInfo::exists(appDir + "/assets/app.png")) {
        app.setWindowIcon(QIcon(appDir + "/assets/app.png"));
    }

    // Автоматически переводим ранее установленные пункты «Копировать имя/путь/код» на бесшумный режим без окна PowerShell
    ContextMenuPresets::migrateSilentCopyPresets();

    // Автоматически применяем сохранённые встроенные модули (если включены)
    NativeModEngine::applySavedModsOnStartup();

    MainWindow window;
    const bool argMin = app.arguments().contains("--minimized");
    const bool appMin = QSettings("StereoTipLab", "StereoTweaker").value("App/StartMinimized", false).toBool();
    const bool startMin = argMin || appMin || StereoTalkEngine::loadSettings().startMinimized;
    if (!startMin || !QSystemTrayIcon::isSystemTrayAvailable()) {
        window.show();
    }

    return app.exec();
}