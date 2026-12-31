// Автономный однофайловый установщик StereoSetup.exe (StereoTweaker Win2027)
// Не требует внешних DLL: распаковывает встроенный ZIP-архив (RCDATA #101)
// во временную папку через системный tar.exe (Windows 10/11) и запускает StereoTweakerSetup.exe.
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <string>

static std::wstring getTempExtractDir() {
    wchar_t localApp[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH) > 0) {
        std::wstring base = std::wstring(localApp) + L"\\StereoTipLab";
        CreateDirectoryW(base.c_str(), nullptr);
        std::wstring dir = base + L"\\StereoSetup_v1.5.48";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir;
    }
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"StereoTipLab_StereoSetup_v1.5.48";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

static bool writeAllBytes(const std::wstring& path, const void* data, DWORD size) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BYTE* ptr = static_cast<const BYTE*>(data);
    DWORD left = size;
    bool ok = true;
    while (left > 0) {
        DWORD chunk = (left > 4 * 1024 * 1024) ? (4 * 1024 * 1024) : left;
        if (!WriteFile(h, ptr, chunk, &written, nullptr) || written == 0) {
            ok = false;
            break;
        }
        ptr += written;
        left -= written;
    }
    CloseHandle(h);
    return ok;
}

static bool runProcessSync(const std::wstring& cmdLine, const std::wstring& workDir, bool hideWindow) {
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    if (hideWindow) {
        si.dwFlags = STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
    }
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmdLine;
    DWORD flags = hideWindow ? CREATE_NO_WINDOW : 0;
    if (!CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE, flags, nullptr,
                        workDir.empty() ? nullptr : workDir.c_str(), &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return exitCode == 0;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR lpCmdLine, int) {
    HRSRC hRes = FindResourceW(hInst, MAKEINTRESOURCEW(101), RT_RCDATA);
    if (!hRes) {
        MessageBoxW(nullptr, L"Внутренний архив установки не найден в StereoSetup.exe.", L"StereoSetup", MB_ICONERROR);
        return 1;
    }
    HGLOBAL hMem = LoadResource(hInst, hRes);
    DWORD sz = SizeofResource(hInst, hRes);
    const void* data = LockResource(hMem);
    if (!data || sz < 1024) {
        MessageBoxW(nullptr, L"Повреждён встроенный архив установки.", L"StereoSetup", MB_ICONERROR);
        return 2;
    }

    const std::wstring dir = getTempExtractDir();
    const std::wstring zipPath = dir + L"\\payload.zip";
    if (!writeAllBytes(zipPath, data, sz)) {
        MessageBoxW(nullptr, L"Не удалось записать временные файлы установки.", L"StereoSetup", MB_ICONERROR);
        return 3;
    }

    // Быстрая нативная распаковка через встроенный tar.exe (Windows 10/11)
    std::wstring tarCmd = L"tar.exe -xf \"" + zipPath + L"\" -C \"" + dir + L"\"";
    bool extracted = runProcessSync(tarCmd, dir, true);
    if (!extracted) {
        // Резервная распаковка через PowerShell Expand-Archive
        std::wstring psCmd = L"powershell.exe -NoProfile -NonInteractive -WindowStyle Hidden -Command \"Expand-Archive -Force -Path '" + zipPath + L"' -DestinationPath '" + dir + L"'\"";
        extracted = runProcessSync(psCmd, dir, true);
    }
    DeleteFileW(zipPath.c_str());

    const std::wstring setupExe = dir + L"\\StereoTweakerSetup.exe";
    if (!extracted || GetFileAttributesW(setupExe.c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(nullptr, L"Не удалось распаковать файлы установщика StereoTweaker Win2027.", L"StereoSetup", MB_ICONERROR);
        return 4;
    }

    // Запускаем графический установщик StereoTweakerSetup.exe (передаём флаги, например --silent-update)
    std::wstring launchCmd = L"\"" + setupExe + L"\"";
    if (lpCmdLine && lpCmdLine[0] != L'\0') {
        launchCmd += L" ";
        launchCmd += lpCmdLine;
    }
    const bool isSilent = (lpCmdLine && wcsstr(lpCmdLine, L"--silent-update") != nullptr);
    runProcessSync(launchCmd, dir, isSilent);
    return 0;
}
