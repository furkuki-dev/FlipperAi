import 'package:flutter_secure_storage/flutter_secure_storage.dart';
import '../models/provider_config.dart';

/// Stores provider API keys exclusively on the phone using OS secure storage
/// (iOS Keychain / Android EncryptedSharedPreferences). Never sent to Flipper Zero.
class SecureKeyStore {
  static const _storage = FlutterSecureStorage(
    aOptions: AndroidOptions(encryptedSharedPreferences: true),
  );

  String _keyName(AiProviderKind kind) => 'fliper_ai_api_key_${kind.id}';

  Future<void> saveApiKey(AiProviderKind kind, String apiKey) async {
    final trimmed = apiKey.trim();
    if (trimmed.isEmpty) {
      await _storage.delete(key: _keyName(kind));
      return;
    }
    await _storage.write(key: _keyName(kind), value: trimmed);
  }

  Future<String?> loadApiKey(AiProviderKind kind) {
    return _storage.read(key: _keyName(kind));
  }

  Future<void> clearApiKey(AiProviderKind kind) {
    return _storage.delete(key: _keyName(kind));
  }
}
