---
name: stereotweaker-release
description: >-
  Локальная сборка, версионирование MAJOR.MINOR.PATCH, ведение журнала
  UNRELEASED_CHANGES.md, упаковка (установщик + Portable), очистка build/
  и публикация релиза StereoTweaker Win11 на GitHub Releases строго по команде пользователя.
  Использовать при каждой пересборке программы или выпуске новой версии.
---

# StereoTweaker Win11 — Сборка, учёт изменений и релиз на GitHub

## Схема версионирования `MAJOR.MINOR.PATCH` (пример: `1.2.36`)
- **`MAJOR` (`1`)** — стабильная веха программы. Повышается **ТОЛЬКО по прямой команде пользователя**.
- **`MINOR` (`2`)** — номер обновления, публикуемого на GitHub. Повышается **ТОЛЬКО при выгрузке новой версии на GitHub по команде пользователя** (`X.Y.Z` → `X.(Y+1).(Z+1)`).
- **`PATCH` (`36`)** — сквозной счётчик каждого изменения. Повышается **всегда (`+1`)** после каждого локального изменения и при релизе на GitHub (никогда не сбрасывается в `0`, например: `1.2.36` → `1.2.37` → `1.2.38` → релиз `1.3.39` → `1.3.40`).

> **Критическое правило:** **НИКОГДА** не делать `git push` и не публиковать релиз в GitHub (`gh release create`) автоматически после локальных правок! Выгрузка на GitHub выполняется **строго по явной команде пользователя**.

---

## Режим 1. Локальная сборка после каждого изменения (по умолчанию)

### Шаг 1. Поднять `PATCH` (`X.Y.Z` → `X.Y.(Z+1)`) во всех 8 файлах
Обновить версию во всех 8 местах (от корня проекта `E:\Мои приложения\StereoTweakerWIN11`):
1. `main.cpp` (`app.setApplicationVersion(...)`)
2. `MainWindow.cpp` (`versionLbl`)
3. `CMakeLists.txt` (`FileVersion`, `ProductVersion`)
4. `installer\StereoTweakerSetup.cpp` (бренд-плашка и проверка обновлений)
5. `installer\StereoSetupSfx.cpp` (папки распаковки `StereoSetup_v...`)
6. `README.md`
7. `docs\index.html` (все ссылки скачивания и `version`)
8. `C:\Users\self_mknwypx\.gemini\antigravity\brain\453155e8-378c-437d-84ad-1974d3d18685\scratch\build_stereosetup.py`

### Шаг 2. Компиляция Qt6 / MinGW64
```powershell
$env:PATH = "C:\Qt\Tools\mingw1310_64\bin;C:\Qt\6.11.2\mingw_64\bin;" + $env:PATH
cmake --build "E:\Мои приложения\StereoTweakerWIN11\build" --target Win11Tweaker StereoTweakerSetup -j4
```
Если линковка падает из-за блокировки запущенного `.exe`, **не убивать процесс** — попросить пользователя закрыть программу (включая иконку в трее).

### Шаг 3. Упаковка Installer + Portable и чистка дублей в `build/`
```powershell
$env:PATH = "C:\Qt\Tools\mingw1310_64\bin;C:\Qt\6.11.2\mingw_64\bin;" + $env:PATH
python "C:\Users\self_mknwypx\.gemini\antigravity\brain\453155e8-378c-437d-84ad-1974d3d18685\scratch\build_stereosetup.py"
if ($LASTEXITCODE -eq 0) {
  Copy-Item "E:\Мои приложения\StereoTweakerWIN11\build\StereoTweakerWin11.exe" "E:\Мои приложения\StereoTweakerWIN11\build\StereoTweakerWin11-Portable.exe" -Force
  Remove-Item "E:\Мои приложения\StereoTweakerWIN11\build\StereoTweakerWin11.exe","E:\Мои приложения\StereoTweakerWIN11\build\StereoTweakerSetup.exe" -Force -ErrorAction SilentlyContinue
  Get-ChildItem "E:\Мои приложения\StereoTweakerWIN11\build\*.exe" | Select-Object Name,Length,LastWriteTime
}
```
Проверка: в `build/` ровно **2 файла** — `StereoTweakerWin11Installer.exe` и `StereoTweakerWin11-Portable.exe`.

### Шаг 4. Записать изменения в `UNRELEASED_CHANGES.md` (БЕЗ выгрузки в GitHub)
Дописать в файл `UNRELEASED_CHANGES.md` в корне проекта новую секцию с датой, локальной версией `vX.Y.(Z+1)` и списком всех внесённых правок:
```markdown
## vX.Y.(Z+1) — YYYY-MM-DD
- <краткое описание изменения 1>
- <краткое описание изменения 2>
```
На этом локальный цикл завершается. В GitHub **ничего не отправлять** до команды пользователя.

---

## Режим 2. Выгрузка на GitHub (ТОЛЬКО по команде пользователя)

Когда пользователь говорит «выгрузи в GitHub», «залей релиз», «опубликуй обновление» и т.п.:

1. **Прочитать `UNRELEASED_CHANGES.md`** и собрать все накопленные изменения с момента последнего GitHub-релиза в единый структурированный список для `--notes`.
2. **Поднять номер обновления (`MINOR`) и сквозной `PATCH`:**
   - По умолчанию: `X.Y.Z` → `X.(Y+1).(Z+1)` (например, `1.2.39` → `1.3.40`).
   - Если пользователь явно сказал повысить стабильную веху (`MAJOR`): `X.Y.Z` → `(X+1).0.(Z+1)` (третья цифра продолжает расти сквозным счётом).
   - Обновить эту финальную версию во всех 8 файлах из Шага 1.
3. **Пересобрать и переупаковать** `StereoTweakerWin11Installer.exe` и `StereoTweakerWin11-Portable.exe` (Шаги 2–3), проверив, что в `build/` строго 2 `.exe` файла.
4. **Очистить `UNRELEASED_CHANGES.md`** (оставить только шапку-шаблон для следующего цикла).
5. **Проверить `git status`**, убедившись, что в коммит **не попали** `admin/index.html` и сырые PNG из `Скриншоты/`.
6. **Закоммитить, запушить в `origin main` и создать GitHub Release** со всеми накопленными изменениями:
```powershell
gh release create vX.(Y+1).(Z+1) `
  "E:\Мои приложения\StereoTweakerWIN11\build\StereoTweakerWin11Installer.exe" `
  "E:\Мои приложения\StereoTweakerWIN11\build\StereoTweakerWin11-Portable.exe" `
  --repo minimallbass-sudo/StereoTweakerWIN11 `
  --title "StereoTweaker Win11 vX.(Y+1).(Z+1) — <краткое название>" `
  --notes "<сводный список всех изменений из UNRELEASED_CHANGES.md>"
```
