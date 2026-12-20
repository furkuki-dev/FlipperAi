# FliperAi 2.0 — гибридный русский ассистент для Flipper Zero

Локальное приложение (`.fap`) с автономным режимом и подготовленной основой для подключения внешних AI-провайдеров. Текущий релиз отвечает локально по встроенной базе и `kb.tsv`; сетевой провайдер пока не подключён. В приложении есть **собственный кириллический шрифт 5×7**, **русская/английская клавиатура**, **анимированный экран «Думаю..» с крутилкой** и **база знаний на 185 записей** (обычные слова + сленг + сокращения + описания всех инструментов).

## Состав файлов
- `application.fam` — манифест сборки Flipper Zero
- `fliper_ai.c` — UI, русская/английская клавиатура, экран «Думаю..» (8-точечная крутилка), фоновый поток `FuriThread`, буферизованное чтение SD-карты
- `font_ru.h` — растровый шрифт 5×7 (ASCII + `А–Я`, `Ё`, `–`, `—`, `→`, `«»`) и UTF-8 декодер
- `fliper_ai_engine.h` — движок нечёткого сопоставления с русским стеммингом + встроенная база
- `kb.tsv` — полная база знаний (185 записей, все строки ≤ 248 байт UTF-8)
- `.github/workflows/build.yml` — автосборка в GitHub Actions с публикацией чистого `fliper_ai.fap` в **Releases**

## Что улучшено в версии 2.0
- Оценка совпадений теперь считает вклад каждого слова запроса только один раз: длинные списки синонимов больше не раздувают рейтинг ответа.
- Точные совпадения имеют больший вес, чем стемминг и частичные совпадения.
- Слабые совпадения ниже минимального порога не выдаются как уверенный ответ.
- Метка `[SD]` показывается только тогда, когда выбранный ответ действительно взят из `kb.tsv`, а не просто потому, что файл удалось открыть.
- Добавлены проверки ошибок выделения памяти и запуска рабочего потока.
- Состояние завершения рабочего потока синхронизируется через mutex.
- GitHub Actions сохраняет `.fap` как отдельный artifact и публикует его в Release.

## Hybrid-архитектура
Flipper Zero не имеет встроенного Wi-Fi. Для будущего Cloud AI потребуется внешний сетевой транспорт (например, совместимая Wi-Fi-плата/Devboard) и серверный endpoint. До реализации и проверки такого транспорта приложение остаётся полностью работоспособным в Local режиме; никаких фиктивных сетевых переключателей в интерфейсе нет.

## Сборка в GitHub
1. Залей содержимое этой папки в **корень** репозитория (включая `.github/workflows/build.yml`).
2. Включи права **Settings → Actions → General → Read and write permissions**.
3. После пуша зайди в **Releases → FliperAi (latest)** и скачай готовый `fliper_ai.fap` без `.zip`.

## Установка на Flipper Zero
- Приложение: скопируй `fliper_ai.fap` в `/ext/apps/Misc/`.
- Полная база знаний: скопируй `kb.tsv` в `/ext/apps_data/fliper_ai/kb.tsv`.
  *(Без `kb.tsv` приложение работает на встроенной базе. Метка `[SD]` появляется только если выбранный ответ действительно найден во внешнем файле.)*

## Управление
- **Стрелки** — выбор буквы или кнопки
- **OK (коротко)** — ввод символа / нажатие `ПРОБ`, `DEL`, `EN/RU`, `OK`
- **OK (долго)** — сразу отправить вопрос
- **Back (коротко)** — удалить символ (или выйти, если строка пустая)
- **Back (долго)** — выйти из приложения
- В окне ответа: **Up/Down** — прокрутка, **OK** — новый вопрос, **Back** — вернуться к редактированию

## Hybrid AI Providers (Phase 2 foundation)

- `ai_provider.h` defines Local / Phone provider contracts and `AUTO`, `LOCAL`,
  and `CLOUD` routing modes.
- `phone_bridge_protocol.h` defines v1 BLE GATT identifiers, payload limits,
  timeout and logical framing.
- `PHONE_BRIDGE.md` documents the phone-companion topology, protocol and privacy.
- AUTO falls back to local if the phone provider is absent or fails; CLOUD
  reports unavailability instead of pretending a cloud answer was received.

**Status:** provider architecture foundation only. A custom BLE GATT transport
and Android/iOS companion app still need to be implemented and tested against
 the exact Flipper firmware target. The current app continues to answer locally.
