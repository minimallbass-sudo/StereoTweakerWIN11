# StereoTweaker Win2027 (`v1.6.50`)

<p align="center">
  <strong>Комплексная бесплатная утилита для настройки, очистки, ускорения и ИИ-автоматизации Windows 11 от <a href="https://t.me/StereoTipLab">StereoTipLab</a></strong>
</p>

<p align="center">
  <a href="https://github.com/minimallbass-sudo/StereoTweakerWIN11/releases/download/v1.6.50/StereoTweakerWin2027Installer.exe">
    <strong>⬇ Скачать StereoTweakerWin2027Installer.exe (v1.6.50)</strong>
  </a>
  &nbsp;•&nbsp;
  <a href="https://minimallbass-sudo.github.io/StereoTweakerWIN11/">🌐 Официальный сайт</a>
  &nbsp;•&nbsp;
  <a href="https://t.me/StereoTipLab">📢 Telegram @StereoTipLab</a>
  &nbsp;•&nbsp;
  <a href="https://github.com/minimallbass-sudo/StereoTweakerWIN11/releases">📦 Все релизы</a>
</p>

---

## ✨ Главные возможности

- **🎨 Stereo Mod (Liquid Glass & Windhawk)** — готовые визуальные наборы, полная синхронизация модов Windhawk, предпросмотр, перевод настроек `А⇄Я`, обновление и удаление модов в 1 клик.
- **🤖 Stereo Agent + ⚡ Hermes Agent (Nous Research, MIT)** — плавающий 3D ИИ-помощник (`Alt + Space`), работающий **без VPN** (облачные API или локальные Ollama / LM Studio), клонирование голоса Mimvox, быстрые капсулы по ПКМ, Помодоро-таймер и **автономный агент Hermes** с установкой в 1 клик и запуском строго **без прав администратора**.
- **🎙 StereoTalk + Переводчик `А⇄Я`** — офлайн-диктовка текста с автоматической пунктуацией и мгновенный всплывающий переводчик выделенного текста поверх любых окон.
- **🧹 Stereo Clean & Корзина** — радиальный центр глубокой очистки системы и ОЗУ, умное удаление программ и менеджер корзины.
- **📊 Stereo Диспетчер** — живой мониторинг CPU / RAM / GPU, управление автозапуском (с игровым режимом по таймеру) и безопасное отключение служб Windows 11.
- **🖱 Stereo Context** — редактор и интерактивная песочница контекстного меню Windows 11.

---

## 📸 Скриншоты интерфейса

| Stereo Clean (Орбитальная очистка) | Stereo Mod (Liquid Glass / Windhawk) |
| :---: | :---: |
| ![Stereo Clean](docs/screenshots/clean.jpg) | ![Stereo Mod](docs/screenshots/mod.jpg) |

| Stereo Agent + Hermes (ИИ без VPN) | Stereo Диспетчер (CPU / RAM / GPU) |
| :---: | :---: |
| ![Stereo Agent](docs/screenshots/agent.jpg) | ![Stereo Диспетчер](docs/screenshots/manager.jpg) |

| Редактор контекстного меню | Голосовой ввод StereoTalk |
| :---: | :---: |
| ![Stereo Context](docs/screenshots/context.jpg) | ![StereoTalk](docs/screenshots/talk.jpg) |

---

## 🛡 Безопасность и проверка

- Исходный код открыт в этом репозитории.
- **Hermes Agent** всегда запускается с пониженными правами обычного пользователя (через токен `explorer.exe`), даже если сам StereoTweaker запущен от Администратора.
- **Отчёт VirusTotal (`StereoTweakerWin2027Installer.exe` v1.6.50):** _[добавьте ссылку после загрузки нового релиза на virustotal.com]_

> Примечание: из-за отсутствия платной EV-подписи Windows SmartScreen может показать стандартное предупреждение для нового `.exe`. Вы можете проверить исходный код и собрать программу самостоятельно по инструкции ниже.

---

## 🛠 Сборка из исходников

Требуются **CMake 3.21+**, **Qt 6 Widgets** и **MinGW-w64 (64-bit, C++20)**.

```powershell
cmake -B build -G "MinGW Makefiles"
cmake --build build --target Win11Tweaker StereoTweakerSetup -j4
```

---

## 💬 Сообщество и поддержка

- Telegram-канал с обновлениями и сборками: **[@StereoTipLab](https://t.me/StereoTipLab)**
- Официальный сайт: **[minimallbass-sudo.github.io/StereoTweakerWIN11](https://minimallbass-sudo.github.io/StereoTweakerWIN11/)**
- Поддержать разработку: **[CloudTips](https://pay.cloudtips.ru/p/4d5ce92c)**
