# FliperAi v2.1 + Mobile Bridge (iOS & Android)

Полная реализация локального русского ассистента **FliperAi** для Flipper Zero и кроссплатформенного приложения-компаньона **FliperAi Mobile Bridge** (iOS + Android на Flutter) по протоколу **FPAI/1**.

## Структура проекта
- **`application.fam`**, **`fliper_ai.c`**, **`font_ru.h`**, **`fliper_ai_engine.h`** — приложение для Flipper Zero (русская/английская клава, экран «Думаю..» с 8-точечной крутилкой, фоновый поток `FuriThread`, буферное чтение `kb.tsv`)
- **`ai_provider.h`**, **`phone_bridge_protocol.h`**, **`phone_bridge_framing.h`** — маршрутизатор `AUTO`/`LOC`/`CLD`, UUID и строгий парсер/форматтер `FPAI/1`
- **`kb.tsv`** — база знаний для `/ext/apps_data/fliper_ai/kb.tsv`
- **`mobile_companion/`** — приложение-компаньон на Flutter (**iOS + Android**): BLE GATT мост, выбор провайдера (OpenAI / Gemini / Anthropic / Custom/Ollama), безопасное хранение API-ключей на телефоне (`flutter_secure_storage`), авто-фолбэк на Local AI
- **`tools/bridge_tester.py`** — тест фрейминга `FPAI/1` на Python
- **`.github/workflows/build.yml`** — автосборка `fliper_ai.fap` в GitHub Actions

## Управление на Flipper Zero
- **Стрелки** — выбор буквы / кнопки
- **OK (коротко)** — ввод символа / кнопка (`ПРОБ`, `DEL`, `EN/RU`, `OK`)
- **OK (долго)** — отправить вопрос
- **Left (долго)** — переключить режим **`AUTO` → `LOC` → `CLD`**
- **Back (коротко/долго)** — удалить символ / выход
- В ответе отображается источник: `[PHONE]`, `[SD]`, `[LOCAL]` или `[OFFLINE]`.
