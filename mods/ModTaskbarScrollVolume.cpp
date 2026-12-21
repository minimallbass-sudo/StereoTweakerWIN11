#include <windows.h>

namespace {
    HHOOK g_mouseHook = nullptr;
    HANDLE g_workerThread = nullptr;
    DWORD g_workerThreadId = 0;

    bool isCursorOverTaskbar(POINT pt) {
        HWND hwnd = WindowFromPoint(pt);
        if (!hwnd) return false;

        HWND root = GetAncestor(hwnd, GA_ROOT);
        wchar_t className[128]{};
        if (GetClassNameW(root ? root : hwnd, className, 128) > 0) {
            if (wcscmp(className, L"Shell_TrayWnd") == 0 ||
                wcscmp(className, L"Shell_SecondaryTrayWnd") == 0) {
                return true;
            }
        }
        return false;
    }

    void sendVolumeKey(WORD vk) {
        INPUT inputs[2]{};
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wVk = vk;
        inputs[1].type = INPUT_KEYBOARD;
        inputs[1].ki.wVk = vk;
        inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, inputs, sizeof(INPUT));
    }

    LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
        if (nCode == HC_ACTION && wParam == WM_MOUSEWHEEL) {
            auto* ms = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
            if (ms && isCursorOverTaskbar(ms->pt)) {
                short delta = static_cast<short>(HIWORD(ms->mouseData));
                if (delta > 0) {
                    sendVolumeKey(VK_VOLUME_UP);
                } else if (delta < 0) {
                    sendVolumeKey(VK_VOLUME_DOWN);
                }
                return 1;
            }
        }
        return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
    }

    DWORD WINAPI HookThreadProc(LPVOID param) {
        HINSTANCE hInst = reinterpret_cast<HINSTANCE>(param);
        g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, hInst, 0);

        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        if (g_mouseHook) {
            UnhookWindowsHookEx(g_mouseHook);
            g_mouseHook = nullptr;
        }
        return 0;
    }
}

extern "C" __declspec(dllexport) BOOL StartTaskbarScrollHook(HINSTANCE hinst) {
    if (g_workerThread) return TRUE;
    g_workerThread = CreateThread(nullptr, 0, HookThreadProc, hinst, 0, &g_workerThreadId);
    return g_workerThread != nullptr;
}

extern "C" __declspec(dllexport) void StopTaskbarScrollHook() {
    if (g_workerThreadId != 0) {
        PostThreadMessageW(g_workerThreadId, WM_QUIT, 0, 0);
        g_workerThreadId = 0;
    }
    if (g_workerThread) {
        WaitForSingleObject(g_workerThread, 1500);
        CloseHandle(g_workerThread);
        g_workerThread = nullptr;
    }
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
    }
    return TRUE;
}