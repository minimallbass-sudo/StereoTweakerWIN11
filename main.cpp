#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <string>
#include <vector>
#include <QApplication>
#include <QFont>
#include <QIcon>
#include <QFileInfo>
#include "MainWindow.h"
#include "StereoAiWidget.h"
#include "AppLogger.h"
#include "AppI18n.h"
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

    std::wstring readWideTextFromClipboard() {
        std::wstring result;
        if (!OpenClipboard(nullptr)) return result;
        HANDLE hData = GetClipboardData(CF_UNICODETEXT);
        if (hData) {
            const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(hData));
            if (p) {
                result = p;
                GlobalUnlock(hData);
            }
        }
        CloseClipboard();
        return result;
    }

    void runHiddenProcess(const std::wstring& cmdLine) {
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION pi{};
        std::wstring mutableCmd = cmdLine;
        if (CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                           CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 15000);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
    }

    // Мгновенная бесшумная обработка ВСЕХ пунктов контекстного меню (без окна PowerShell/cmd!)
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
            } else if (flag == L"--quick-rename" && argcW >= 3) {
                std::wstring src = argvW[2];
                while (src.size() > 1 && (src.back() == L'\\' || src.back() == L'/')) src.pop_back();
                std::wstring clip = readWideTextFromClipboard();
                // Берём первую строку и очищаем запрещённые в Windows символы имени файла
                size_t nl = clip.find_first_of(L"\r\n");
                if (nl != std::wstring::npos) clip = clip.substr(0, nl);
                while (!clip.empty() && (clip.front() == L' ' || clip.front() == L'\t')) clip.erase(clip.begin());
                while (!clip.empty() && (clip.back() == L' ' || clip.back() == L'\t')) clip.pop_back();
                for (wchar_t& ch : clip) {
                    if (ch == L'\\' || ch == L'/' || ch == L':' || ch == L'*' || ch == L'?' || ch == L'"' || ch == L'<' || ch == L'>' || ch == L'|') ch = L'_';
                }
                if (!clip.empty()) {
                    DWORD attrs = GetFileAttributesW(src.c_str());
                    if (attrs != INVALID_FILE_ATTRIBUTES) {
                        size_t slash = src.find_last_of(L"\\/");
                        std::wstring dir = (slash == std::wstring::npos) ? L"" : src.substr(0, slash + 1);
                        std::wstring oldName = (slash == std::wstring::npos) ? src : src.substr(slash + 1);
                        if (!(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
                            size_t dot = oldName.find_last_of(L'.');
                            if (dot != std::wstring::npos && dot > 0) {
                                std::wstring ext = oldName.substr(dot);
                                if (clip.size() < ext.size() || _wcsicmp(clip.c_str() + clip.size() - ext.size(), ext.c_str()) != 0) {
                                    clip += ext;
                                }
                            }
                        }
                        std::wstring dst = dir + clip;
                        if (_wcsicmp(src.c_str(), dst.c_str()) != 0) {
                            MoveFileW(src.c_str(), dst.c_str());
                            SHChangeNotify(SHCNE_RENAMEITEM, SHCNF_PATHW, src.c_str(), dst.c_str());
                        }
                    }
                }
                handled = true;
            } else if (flag == L"--replace-from-clip" && argcW >= 3) {
                std::wstring clip = readWideTextFromClipboard();
                if (!clip.empty()) {
                    int ulen = WideCharToMultiByte(CP_UTF8, 0, clip.c_str(), static_cast<int>(clip.size()), nullptr, 0, nullptr, nullptr);
                    if (ulen > 0) {
                        std::string utf8(ulen, '\0');
                        WideCharToMultiByte(CP_UTF8, 0, clip.c_str(), static_cast<int>(clip.size()), utf8.data(), ulen, nullptr, nullptr);
                        HANDLE hFile = CreateFileW(argvW[2], GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                        if (hFile != INVALID_HANDLE_VALUE) {
                            DWORD written = 0;
                            WriteFile(hFile, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
                            CloseHandle(hFile);
                        }
                    }
                }
                handled = true;
            } else if (flag == L"--toggle-hidden") {
                HKEY hk = nullptr;
                if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                                  0, KEY_READ | KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
                    DWORD cur = 2, sz = sizeof(cur), type = 0;
                    RegQueryValueExW(hk, L"Hidden", nullptr, &type, reinterpret_cast<LPBYTE>(&cur), &sz);
                    DWORD next = (cur == 1) ? 2 : 1;
                    RegSetValueExW(hk, L"Hidden", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&next), sizeof(next));
                    RegCloseKey(hk);
                    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
                    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ShellState"), SMTO_ABORTIFHUNG, 500, nullptr);
                }
                handled = true;
            } else if (flag == L"--restart-explorer") {
                runHiddenProcess(L"taskkill.exe /f /im explorer.exe");
                ShellExecuteW(nullptr, L"open", L"explorer.exe", nullptr, nullptr, SW_SHOWNORMAL);
                handled = true;
            } else if (flag == L"--kill-hung") {
                runHiddenProcess(L"taskkill.exe /f /fi \"status eq not responding\"");
                handled = true;
            } else if ((flag == L"--copy-to" || flag == L"--move-to") && argcW >= 4) {
                std::wstring src(argvW[2]); src.push_back(L'\0'); src.push_back(L'\0');
                std::wstring dst(argvW[3]); dst.push_back(L'\0'); dst.push_back(L'\0');
                SHFILEOPSTRUCTW op{};
                op.wFunc = (flag == L"--move-to") ? FO_MOVE : FO_COPY;
                op.pFrom = src.c_str();
                op.pTo = dst.c_str();
                op.fFlags = FOF_NOCONFIRMMKDIR | FOF_ALLOWUNDO;
                SHFileOperationW(&op);
                handled = true;
            } else if (flag == L"--defender-excl" && argcW >= 3) {
                std::wstring p = argvW[2];
                std::wstring arg = L"-NoProfile -NonInteractive -WindowStyle Hidden -Command \"Add-MpPreference -ExclusionPath '" + p + L"'\"";
                ShellExecuteW(nullptr, L"runas", L"powershell.exe", arg.c_str(), nullptr, SW_HIDE);
                handled = true;
            } else if (flag == L"--fw-block" && argcW >= 3) {
                std::wstring p = argvW[2];
                std::wstring arg = L"advfirewall firewall add rule name=\"Block " + p + L"\" dir=out action=block program=\"" + p + L"\"";
                ShellExecuteW(nullptr, L"runas", L"netsh.exe", arg.c_str(), nullptr, SW_HIDE);
                handled = true;
            } else if (flag == L"--take-own" && argcW >= 3) {
                std::wstring p = argvW[2];
                std::wstring arg = L"/c takeown /f \"" + p + L"\" /r /d y && icacls \"" + p + L"\" /grant Administrators:F /t";
                ShellExecuteW(nullptr, L"runas", L"cmd.exe", arg.c_str(), nullptr, SW_HIDE);
                handled = true;
            } else if (flag == L"--admin-ps" && argcW >= 3) {
                std::wstring p = argvW[2];
                std::wstring arg = L"-NoExit -Command \"Set-Location -LiteralPath '" + p + L"'\"";
                ShellExecuteW(nullptr, L"runas", L"powershell.exe", arg.c_str(), p.c_str(), SW_SHOWNORMAL);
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
    app.setApplicationVersion("1.5.48");
    AppLogger::init();
    app.setFont(QFont("Segoe UI Variable", 10));
    app.setQuitOnLastWindowClosed(false);
    AppI18n::installOnApplication(&app);
    Win11Ui::installGlobalSmoothScroll(&app);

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
    const bool isWinAutostart = app.arguments().contains("--autostart");
    const bool minimizeOnAutostart = QSettings("StereoTipLab", "StereoTweaker")
        .value("App/StartMinimizedOnAutostart", false).toBool();
    const bool startMin = (isWinAutostart && minimizeOnAutostart && QSystemTrayIcon::isSystemTrayAvailable());
    if (!startMin) {
        window.show();
    }

    // Плавающий помощник Stereo Agent запускается сразу при старте программы
    StereoAiWidget::instance().showWidget();

    return app.exec();
}