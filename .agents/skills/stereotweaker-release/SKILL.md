---
name: stereotweaker-release
description: >-
  Полный цикл сборки, версионирования, упаковки (установщик + Portable),
  очистки build/ и публикации релиза StereoTweaker Win11 на GitHub Releases.
  Использовать при каждой пересборке программы или выпуске новой версии.
---

# StereoTweaker Win11 — Сборка и релиз

## Шаг 1. Инкремент версии во всех 8 файлах
Перед компиляцией поднять версию `X.Y.Z` → `X.Y.(Z+1)` во всех 8 местах:
1. `e:\StereoTweakerWIN11\main.cpp` (`app.setApplicationVersion(...)`)
2. `e:\StereoTweakerWIN11\MainWindow.cpp` (`versionLbl`)
3. `e:\StereoTweakerWIN11\CMakeLists.txt` (`FileVersion`, `ProductVersion`)
4. `e:\StereoTweakerWIN11\installer\StereoTweakerSetup.cpp` (бренд-плашка и проверка обновлений)
5. `e:\StereoTweakerWIN11\installer\StereoSetupSfx.cpp` (папки распаковки `StereoSetup_v...`)
6. `e:\StereoTweakerWIN11\README.md`
7. `e:\StereoTweakerWIN11\docs\index.html` (все ссылки скачивания и `version`)
8. `C:\Users\self_mknwypx\.gemini\antigravity\brain\453155e8-378c-437d-84ad-1974d3d18685\scratch\build_stereosetup.py`

## Шаг 2. Компиляция Qt6 / MinGW64
```powershell
$env:PATH = "C:\Qt\Tools\mingw1310_64\bin;C:\Qt\6.11.2\mingw_64\bin;" + $env:PATH
cmake --build e:\StereoTweakerWIN11\build --target Win11Tweaker StereoTweakerSetup -j4
```
Если линковка падает из-за блокировки запущенного `.exe`, **не убивать процесс** — попросить пользователя закрыть программу (включая иконку в трее).

## Шаг 3. Упаковка Installer + Portable и чистка дублей в `build/`
```powershell
$env:PATH = "C:\Qt\Tools\mingw1310_64\bin;C:\Qt\6.11.2\mingw_64\bin;" + $env:PATH
python "C:\Users\self_mknwypx\.gemini\antigravity\brain\453155e8-378c-437d-84ad-1974d3d18685\scratch\build_stereosetup.py"
if ($LASTEXITCODE -eq 0) {
  Copy-Item "e:\StereoTweakerWIN11\build\StereoTweakerWin11.exe" "e:\StereoTweakerWIN11\build\StereoTweakerWin11-Portable.exe" -Force
  Remove-Item "e:\StereoTweakerWIN11\build\StereoTweakerWin11.exe","e:\StereoTweakerWIN11\build\StereoTweakerSetup.exe" -Force -ErrorAction SilentlyContinue
  Get-ChildItem e:\StereoTweakerWIN11\build\*.exe | Select-Object Name,Length,LastWriteTime
}
```
Проверка: в `build/` ровно **2 файла** — `StereoTweakerWin11Installer.exe` и `StereoTweakerWin11-Portable.exe`.

## Шаг 4. Коммит, push и GitHub Release
1. Убедиться через `git status`, что в коммит не попали `admin/index.html` и сырые PNG из `Скриншоты/`.
2. Закоммитить изменённые исходники и запушить в `origin main`.
3. Опубликовать релиз с обоими бинарниками:
```powershell
gh release create vX.Y.Z `
  "e:\StereoTweakerWIN11\build\StereoTweakerWin11Installer.exe" `
  "e:\StereoTweakerWIN11\build\StereoTweakerWin11-Portable.exe" `
  --title "StereoTweaker Win11 vX.Y.Z — <краткое название>" `
  --notes "<список изменений>"
```
