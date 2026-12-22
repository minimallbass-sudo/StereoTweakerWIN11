# StereoTweaker Win11

**StereoTweaker Win11** (StereoTipLab) — комплексная утилита для настройки, очистки и оптимизации Windows 11 (C++20 / Qt6 Widgets / Win32).

## Возможности
- **Stereo Context** — настройка контекстного меню Windows 11
- **Stereo Mod** — каталог и управление модами Windhawk с предпросмотром
- **Stereo Clean** и **Stereo Clean Program** — глубокая очистка системы, ОЗУ и умное удаление программ
- **Stereo Диспетчер** — мониторинг CPU / RAM / GPU, автозапуск и службы
- **StereoTalk** — локальный голосовой ввод
- **Stereo Agent** — плавающий 3D ИИ-помощник с поддержкой локальных LLM, скиллов, команд, 3D-управления музыкой и автообнаружением Mimvox API
- **Журнал логов** — просмотр, копирование и отправка отчётов
- **StereoTweakerSetup** — собственный установщик с проверкой обновлений

## Сборка
Требуются CMake 3.21+, Qt 6 Widgets и MinGW-w64 (64-bit).

```powershell
cmake -B build -G "MinGW Makefiles"
cmake --build build --target Win11Tweaker StereoTweakerSetup -j4
```

## Текущая версия
`v1.1.7`
