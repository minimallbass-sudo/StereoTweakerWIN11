# StereoTweaker Win11 — Правила проекта (`AGENTS.md`)

- **Язык ответов:** только русский, кратко, строго по фактам выполненных проверок, с кликабельными `file:///` ссылками (прямые слэши).
- **Стек:** C++20 / Qt 6.11.2 Widgets / Win32 / MinGW64 (`CMakeLists.txt`), автономный SFX-установщик (`installer/`), сайт GitHub Pages (`docs/index.html`).
- **Репозиторий и сайт:** `https://github.com/minimallbass-sudo/StereoTweakerWIN11` • `https://minimallbass-sudo.github.io/StereoTweakerWIN11/`
- **Брендинг:** сохранять линейку `StereoTweaker Win11`, `Stereo Optimaizer`, `Stereo Context`, `Stereo Mod`, `Stereo Agent`, `Stereo Clean`, `Stereo Диспетчер`, `StereoTalk`, `@StereoTipLab`, CloudTips `https://pay.cloudtips.ru/p/4d5ce92c`.

## Обязательные ограничения
1. **Версионирование:** при каждой новой сборке обязательно инкрементировать версию во всех 8 файлах проекта (см. скилл `stereotweaker-release`).
2. **Чистота `build/`:** после упаковки в `e:\StereoTweakerWIN11\build\` должны оставаться **только 2 `.exe` файла**: `StereoTweakerWin11Installer.exe` и `StereoTweakerWin11-Portable.exe` (промежуточные `StereoTweakerWin11.exe` и `StereoTweakerSetup.exe` удалять).
3. **Запрет публикации приватного:** **никогда** не публиковать `admin/index.html` в `/docs` или GitHub Pages и **никогда** не коммитить сырые PNG из `Скриншоты/`.
4. **Безопасность и процессы:**
   - **Никогда** не запускать Hermes Agent с правами администратора.
   - **Никогда** не убивать запущенный `StereoTweakerWin11*.exe` принудительно без согласия пользователя — если файл заблокирован при сборке, сообщить пользователю.
   - **Никогда** не добавлять исключения антивируса скрытно — только явно и с согласия пользователя.
5. **Две цели в `CMakeLists.txt`:** `SystemRestoreManager` зависит от `AppLogger` и подключается только в `Win11Tweaker` (не в `StereoTweakerSetup`); `SystemCleaner` используется в обеих целях.
6. **Проактивные скиллы:** при появлении нового повторяющегося многошагового процесса кратко (1 предложением) предлагай оформить локальный скилл в `.agents/skills/`, но создавай только после согласия пользователя.

## Быстрые команды
- Сборка: `$env:PATH = "C:\Qt\Tools\mingw1310_64\bin;C:\Qt\6.11.2\mingw_64\bin;" + $env:PATH; cmake --build e:\StereoTweakerWIN11\build --target Win11Tweaker StereoTweakerSetup -j4`
- Локальные скиллы: `stereotweaker-release`, `stereotweaker-ui-win32`, `stereotweaker-site`.
