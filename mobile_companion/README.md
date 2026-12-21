# FliperAi Mobile Bridge (iOS + Android)

Кроссплатформенное приложение-компаньон на **Flutter** (одна кодовая база сразу под **iOS** и **Android**) для моста `Flipper Zero ⇄ BLE GATT ⇄ Phone ⇄ AI provider`.

## Возможности
- Подключение к Flipper Zero по BLE GATT (UUID из `../phone_bridge_protocol.h`)
- Выбор провайдера: **OpenAI**, **Google Gemini**, **Anthropic Claude**, **Custom / Ollama**
- Протокол **FPAI/1** с фрагментацией (по 20 байт MTU), сборкой и UTF-8 обрезкой до 256 байт
- Безопасное хранение API-ключей **только на телефоне** (`flutter_secure_storage`: Keychain / EncryptedSharedPreferences)
- Автоматический переход Flipper на Local AI при потере связи (в режиме `AUTO`)
- Встроенный тест-бокс для проверки провайдера до подключения Flipper Zero

## Как запустить / собрать
```bash
cd mobile_companion
flutter create . --platforms=ios,android   # создаст стандартные нативные обёртки
flutter pub get
flutter run                                # запуск на подключённом iPhone/Android
```
Сборка релизов:
```bash
flutter build apk --release                # Android APK
flutter build ios --release                # iOS (на macOS с Xcode)
```

## Важно про Flipper Zero
На стоковых и большинстве кастомных прошивок внешнее приложение `.fap` не может зарегистрировать собственный BLE GATT-сервис без правки BT-стека самой прошивки. Поэтому сейчас:
- приложение на телефоне и протокол `FPAI/1` полностью готовы;
- на Flipper Zero `AUTO` безопасно переключается на локальный движок (`SD`/`LOCAL`), пока кастомный GATT-сервис не привязан.
