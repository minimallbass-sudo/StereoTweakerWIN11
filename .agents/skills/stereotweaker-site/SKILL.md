---
name: stereotweaker-site
description: >-
  Обновление официального сайта StereoTweaker Win11 (docs/index.html) на GitHub
  Pages: версии, ссылки скачивания, скриншоты, разделы и проверка приватности.
  Использовать при правках лендинга, добавлении скриншотов или обновлении сайта.
---

# StereoTweaker Win11 — Официальный сайт (`docs/index.html`)

## Структура и публикация
- Живой сайт: `e:\StereoTweakerWIN11\docs\index.html` → публикуется через GitHub Pages (`main` / `/docs`) по адресу `https://minimallbass-sudo.github.io/StereoTweakerWIN11/`.
- Изображения для сайта класть в оптимизированном виде (WebP/сжатые) внутрь `docs/assets/` (не ссылаться на папку `Скриншоты/`).

## Жёсткие запреты
1. **Никогда** не копировать и не публиковать `admin/index.html` в `/docs`.
2. **Никогда** не коммитить тяжёлые сырые PNG из `Скриншоты/` или `Скриншоты презентация/`.
3. Не создавать дубликаты HTML-файлов сайта в корне репозитория (единственный живой файл — `docs/index.html`).

## Чек-лист обновления сайта
1. При обновлении версии синхронизировать `vX.Y.Z` во всех `data-version`, `DIRECT_EXE_URL`, `siteLinks.version` и кнопках скачивания `StereoTweakerWin11Installer.exe`.
2. Сохранять фирменный тёмный стиль, брендинг **StereoTipLab**, ссылки на GitHub Releases и CloudTips (`https://pay.cloudtips.ru/p/4d5ce92c`).
3. После правок проверить `git status`, чтобы в коммит попали только файлы внутри `docs/`.
