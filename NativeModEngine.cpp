#include "NativeModEngine.h"
#include <windows.h>
#include <tlhelp32.h>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace {
    DWORD findProcessIdByName(const QString& exeName) {
        if (exeName.compare("explorer.exe", Qt::CaseInsensitive) == 0) {
            HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
            if (tray) {
                DWORD shellPid = 0;
                GetWindowThreadProcessId(tray, &shellPid);
                if (shellPid != 0) return shellPid;
            }
        }
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return 0;

        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        DWORD foundPid = 0;

        if (Process32FirstW(snap, &pe)) {
            do {
                if (QString::fromWCharArray(pe.szExeFile).compare(exeName, Qt::CaseInsensitive) == 0) {
                    foundPid = pe.th32ProcessID;
                    break;
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
        return foundPid;
    }

    HMODULE findRemoteModuleHandle(DWORD pid, const QString& dllName) {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
        if (snap == INVALID_HANDLE_VALUE) return nullptr;

        MODULEENTRY32W me{};
        me.dwSize = sizeof(me);
        HMODULE found = nullptr;

        if (Module32FirstW(snap, &me)) {
            do {
                if (QString::fromWCharArray(me.szModule).compare(dllName, Qt::CaseInsensitive) == 0) {
                    found = me.hModule;
                    break;
                }
            } while (Module32NextW(snap, &me));
        }
        CloseHandle(snap);
        return found;
    }

    bool injectDllIntoProcess(DWORD pid, const QString& fullDllPath, QString* errorOut) {
        HANDLE hProc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                   PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                                   FALSE, pid);
        if (!hProc) {
            if (errorOut) *errorOut = QString("Не удалось открыть процесс (код %1). Запустите от имени администратора.").arg(GetLastError());
            return false;
        }

        std::wstring wPath = QDir::toNativeSeparators(fullDllPath).toStdWString();
        SIZE_T bytesSize = (wPath.size() + 1) * sizeof(wchar_t);

        LPVOID remoteMem = VirtualAllocEx(hProc, nullptr, bytesSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!remoteMem) {
            CloseHandle(hProc);
            if (errorOut) *errorOut = "Ошибка выделения памяти в целевом процессе.";
            return false;
        }

        if (!WriteProcessMemory(hProc, remoteMem, wPath.c_str(), bytesSize, nullptr)) {
            VirtualFreeEx(hProc, remoteMem, 0, MEM_RELEASE);
            CloseHandle(hProc);
            if (errorOut) *errorOut = "Ошибка записи пути DLL в память процесса.";
            return false;
        }

        HMODULE hKernel32 = GetModuleHandleW(L"kernel32.dll");
        auto pLoadLibraryW = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(hKernel32, "LoadLibraryW"));

        HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, pLoadLibraryW, remoteMem, 0, nullptr);
        if (!hThread) {
            VirtualFreeEx(hProc, remoteMem, 0, MEM_RELEASE);
            CloseHandle(hProc);
            if (errorOut) *errorOut = QString("Не удалось запустить поток загрузки модуля (код %1).").arg(GetLastError());
            return false;
        }

        DWORD waitRes = WaitForSingleObject(hThread, 5000);
        DWORD exitCode = 0;
        bool gotExit = (waitRes == WAIT_OBJECT_0) && GetExitCodeThread(hThread, &exitCode);
        CloseHandle(hThread);
        VirtualFreeEx(hProc, remoteMem, 0, MEM_RELEASE);
        CloseHandle(hProc);
        if (!gotExit || exitCode == 0) {
            if (errorOut) *errorOut = "LoadLibraryW не смог загрузить модуль в целевой процесс (проверьте архитектуру DLL и права).";
            return false;
        }
        return true;
    }

    bool ejectDllFromProcess(DWORD pid, HMODULE hRemoteMod, QString* errorOut) {
        HANDLE hProc = OpenProcess(PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                                   PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
                                   FALSE, pid);
        if (!hProc) {
            if (errorOut) *errorOut = "Нет доступа к процессу для выгрузки модуля.";
            return false;
        }

        HMODULE hKernel32 = GetModuleHandleW(L"kernel32.dll");
        auto pFreeLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(GetProcAddress(hKernel32, "FreeLibrary"));

        HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, pFreeLibrary, hRemoteMod, 0, nullptr);
        if (!hThread) {
            CloseHandle(hProc);
            if (errorOut) *errorOut = "Не удалось выгрузить модуль из процесса.";
            return false;
        }

        DWORD waitRes = WaitForSingleObject(hThread, 5000);
        DWORD exitCode = 0;
        bool gotExit = (waitRes == WAIT_OBJECT_0) && GetExitCodeThread(hThread, &exitCode);
        CloseHandle(hThread);
        CloseHandle(hProc);
        if (!gotExit || exitCode == 0) {
            if (errorOut) *errorOut = "FreeLibrary не смог выгрузить модуль из целевого процесса.";
            return false;
        }
        return true;
    }
}

QString NativeModEngine::modsDirectory() {
    return QCoreApplication::applicationDirPath() + "/mods";
}

QVector<BuiltinHookMod> NativeModEngine::scanBuiltinMods() {
    QVector<BuiltinHookMod> mods;

    mods.append({
        "ModTaskbarScrollVolume",
        "Громкость колесом мыши на панели задач",
        "Позволяет менять громкость звука прокруткой колеса мыши при наведении курсора на панель задач Windows 11.",
        "explorer.exe",
        "ModTaskbarScrollVolume.dll",
        false,
        false
    });

    QString dir = modsDirectory();
    for (auto& m : mods) {
        QString fullPath = dir + "/" + m.dllFileName;
        m.dllExists = QFileInfo::exists(fullPath);

        DWORD pid = findProcessIdByName(m.targetProcess);
        if (pid != 0) {
            m.isLoaded = (findRemoteModuleHandle(pid, m.dllFileName) != nullptr);
        }
    }

    return mods;
}

bool NativeModEngine::setModActive(BuiltinHookMod& mod, bool active, QString* errorOut) {
    QString fullPath = modsDirectory() + "/" + mod.dllFileName;
    if (!QFileInfo::exists(fullPath)) {
        if (errorOut) *errorOut = QString("Файл модуля не найден: %1").arg(fullPath);
        return false;
    }

    DWORD pid = findProcessIdByName(mod.targetProcess);
    if (pid == 0) {
        if (errorOut) *errorOut = QString("Целевой процесс %1 не запущен.").arg(mod.targetProcess);
        return false;
    }

    HMODULE existing = findRemoteModuleHandle(pid, mod.dllFileName);
    bool ok = true;

    if (active) {
        if (!existing) {
            ok = injectDllIntoProcess(pid, fullPath, errorOut);
        }
    } else {
        if (existing) {
            ok = ejectDllFromProcess(pid, existing, errorOut);
        }
    }

    if (ok) {
        mod.isLoaded = active;
        QSettings st("StereoTipLab", "StereoTweaker");
        QStringList enabledList = st.value("EnabledBuiltinHookMods").toStringList();
        if (active) {
            if (!enabledList.contains(mod.id)) enabledList.append(mod.id);
        } else {
            enabledList.removeAll(mod.id);
        }
        st.setValue("EnabledBuiltinHookMods", enabledList);
    }

    return ok;
}

void NativeModEngine::applySavedModsOnStartup() {
    QSettings st("StereoTipLab", "StereoTweaker");
    QStringList enabledList = st.value("EnabledBuiltinHookMods").toStringList();
    if (enabledList.isEmpty()) return;

    QVector<BuiltinHookMod> mods = scanBuiltinMods();
    for (auto& m : mods) {
        if (enabledList.contains(m.id) && m.dllExists && !m.isLoaded) {
            setModActive(m, true, nullptr);
        }
    }
}