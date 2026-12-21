@echo off
chcp 65001 >nul
cd /d "%~dp0"
rmdir /s /q build 2>nul

set "QT_DIR=C:\Qt\6.11.2\mingw_64"
set "QT_BIN=%QT_DIR%\bin"
set "MINGW_BIN=C:\Qt\Tools\mingw1310_64\bin"

set "CMAKE_BIN="
for /d %%d in ("C:\Qt\Tools\CMake*") do (
    if exist "%%~fd\bin\cmake.exe" set "CMAKE_BIN=%%~fd\bin"
)

set "PATH=%QT_BIN%;%MINGW_BIN%;%CMAKE_BIN%;%PATH%"

echo === 1. Konfiguraciya CMake ===
cmake -B build -G "MinGW Makefiles" -DCMAKE_PREFIX_PATH="%QT_DIR%" -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 (
    echo [OSHIBKA] Sboy konfiguracii CMake.
    pause
    exit /b 1
)

echo === 2. Kompilyaciya ===
cmake --build build -j4
if errorlevel 1 (
    echo [OSHIBKA] Sboy kompilacii.
    pause
    exit /b 1
)

echo === 3. Kopirovanie DLL i zapusk ===
"%QT_BIN%\windeployqt.exe" "build\Win11Tweaker.exe"
start "" "build\Win11Tweaker.exe"
pause