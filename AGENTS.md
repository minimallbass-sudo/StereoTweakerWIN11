# StereoTweaker Win11 — Правила проекта (`AGENTS.md`)

- **Язык ответов:** только русский, кратко, строго по фактам выполненных проверок, с кликабельными `file:///` ссылками (прямые слэши).
- **Стек:** C++20 / Qt 6.11.2 Widgets / Win32 / MinGW64 (`CMakeLists.txt`), автономный SFX-установщик (`installer/`), сайт GitHub Pages (`docs/index.html`).
- **Репозиторий и сайт:** `https://github.com/minimallbass-sudo/StereoTweakerWIN11` • `https://minimallbass-sudo.github.io/StereoTweakerWIN11/`
- **Брендинг:** сохранять линейку `StereoTweaker Win11`, `Stereo Optimaizer`, `Stereo Context`, `Stereo Mod`, `Stereo Agent`, `Stereo Clean`, `Stereo Диспетчер`, `StereoTalk`, `@StereoTipLab`, CloudTips `https://pay.cloudtips.ru/p/4d5ce92c`.

## Обязательные ограничения
1. **Версионирование и выгрузка на GitHub:**
   - Формат `MAJOR.MINOR.PATCH` (пример `1.2.36`): `MAJOR` — стабильная веха (только по команде пользователя), `MINOR` — номер релиза на GitHub (повышается при выгрузке на GitHub: `X.(Y+1).(Z+1)`), `PATCH` — сквозной счётчик изменений (растёт `+1` всегда, не сбрасывается в `0`).
   - **НЕ выгружать** новые версии в GitHub автоматически после правок — записывать изменения в `UNRELEASED_CHANGES.md` и публиковать релиз в GitHub **строго по команде пользователя** (см. скилл `stereotweaker-release`).
2. **Чистота `build/`:** после упаковки в `build\` должны оставаться **только 2 `.exe` файла**: `StereoTweakerWin11Installer.exe` и `StereoTweakerWin11-Portable.exe` (промежуточные `StereoTweakerWin11.exe` и `StereoTweakerSetup.exe` удалять).
3. **Запрет публикации приватного:** **никогда** не публиковать `admin/index.html` в `/docs` или GitHub Pages и **никогда** не коммитить сырые PNG из `Скриншоты/`.
4. **Безопасность и процессы:**
   - **Никогда** не запускать Hermes Agent с правами администратора.
   - **Никогда** не убивать запущенный `StereoTweakerWin11*.exe` принудительно без согласия пользователя — если файл заблокирован при сборке, сообщить пользователю.
   - **Никогда** не добавлять исключения антивируса скрытно — только явно и с согласия пользователя.
5. **Две цели в `CMakeLists.txt`:** `SystemRestoreManager` зависит от `AppLogger` и подключается только в `Win11Tweaker` (не в `StereoTweakerSetup`); `SystemCleaner` используется в обеих целях.
6. **Проактивные скиллы:** при появлении нового повторяющегося многошагового процесса кратко (1 предложением) предлагай оформить локальный скилл в `.agents/skills/`, но создавай только после согласия пользователя.

## Быстрые команды
- Сборка: `$env:PATH = "C:\Qt\Tools\mingw1310_64\bin;C:\Qt\6.11.2\mingw_64\bin;" + $env:PATH; cmake --build "E:\Мои приложения\StereoTweakerWIN11\build" --target Win11Tweaker StereoTweakerSetup -j4`
- Локальные скиллы: `stereotweaker-release`, `stereotweaker-ui-win32`, `stereotweaker-site`.
