import 'package:flutter/material.dart';
import 'models/provider_config.dart';
import 'services/ai_service.dart';
import 'services/ble_bridge_service.dart';
import 'services/secure_key_store.dart';

void main() {
  WidgetsFlutterBinding.ensureInitialized();
  runApp(const FliperAiCompanionApp());
}

class FliperAiCompanionApp extends StatelessWidget {
  const FliperAiCompanionApp({super.key});

  @override
  Widget build(BuildContext context) {
    return MaterialApp(
      title: 'FliperAi Mobile Bridge',
      debugShowCheckedModeBanner: false,
      theme: ThemeData.dark(useMaterial3: true).copyWith(
        scaffoldBackgroundColor: const Color(0xFF0A0D14),
        colorScheme: const ColorScheme.dark(
          primary: Color(0xFF4F8CFF),
          secondary: Color(0xFFFF8C2E),
          surface: Color(0xFF131926),
        ),
      ),
      home: const BridgeHomePage(),
    );
  }
}

class BridgeHomePage extends StatefulWidget {
  const BridgeHomePage({super.key});

  @override
  State<BridgeHomePage> createState() => _BridgeHomePageState();
}

class _BridgeHomePageState extends State<BridgeHomePage> {
  final _keyStore = SecureKeyStore();
  final _aiService = AiService();
  late final BleBridgeService _ble;

  final _apiKeyController = TextEditingController();
  final _modelController = TextEditingController();
  final _endpointController = TextEditingController();
  final _testQueryController = TextEditingController();

  ProviderConfig _config = ProviderConfig(
    kind: AiProviderKind.openai,
    model: AiProviderKind.openai.defaultModel,
    customEndpoint: AiProviderKind.custom.defaultEndpoint,
  );

  final List<String> _logs = [];
  bool _scanning = false;
  bool _testing = false;
  String? _lastTestReply;

  @override
  void initState() {
    super.initState();
    _modelController.text = _config.model;
    _endpointController.text = _config.customEndpoint;
    _ble = BleBridgeService(onLog: _addLog, onQuery: _handleQuery);
    _loadApiKey();
    _addLog('Готов. Ключи хранятся только на этом телефоне.');
  }

  @override
  void dispose() {
    _ble.disconnect();
    _apiKeyController.dispose();
    _modelController.dispose();
    _endpointController.dispose();
    _testQueryController.dispose();
    super.dispose();
  }

  void _addLog(String line) {
    final now = DateTime.now();
    final ts =
        '${now.hour.toString().padLeft(2, '0')}:${now.minute.toString().padLeft(2, '0')}:${now.second.toString().padLeft(2, '0')}';
    if (!mounted) return;
    setState(() {
      _logs.insert(0, '[$ts] $line');
      if (_logs.length > 40) _logs.removeLast();
    });
  }

  Future<void> _loadApiKey() async {
    final saved = await _keyStore.loadApiKey(_config.kind);
    if (!mounted) return;
    setState(() {
      _apiKeyController.text = saved ?? '';
    });
  }

  Future<void> _saveApiKey() async {
    await _keyStore.saveApiKey(_config.kind, _apiKeyController.text);
    _addLog('API-ключ для ${_config.kind.displayName} сохранён в защищённом хранилище.');
  }

  Future<String> _handleQuery(String query) async {
    final key = await _keyStore.loadApiKey(_config.kind);
    final activeConfig = _config.copyWith(
      model: _modelController.text.trim().isEmpty
          ? _config.kind.defaultModel
          : _modelController.text.trim(),
      customEndpoint: _endpointController.text.trim().isEmpty
          ? AiProviderKind.custom.defaultEndpoint
          : _endpointController.text.trim(),
    );
    return _aiService.ask(config: activeConfig, apiKey: key, query: query);
  }

  Future<void> _onProviderChanged(AiProviderKind kind) async {
    setState(() {
      _config = _config.copyWith(kind: kind, model: kind.defaultModel);
      _modelController.text = kind.defaultModel;
    });
    await _loadApiKey();
  }

  Future<void> _toggleConnection() async {
    if (_ble.connected) {
      await _ble.disconnect();
      setState(() {});
      _addLog('Отключено от Flipper Zero.');
      return;
    }
    setState(() => _scanning = true);
    try {
      await _ble.scanAndConnect();
    } catch (e) {
      _addLog('Ошибка BLE: $e');
    } finally {
      if (mounted) setState(() => _scanning = false);
    }
  }

  Future<void> _runTestQuery() async {
    final q = _testQueryController.text.trim();
    if (q.isEmpty) return;
    setState(() {
      _testing = true;
      _lastTestReply = null;
    });
    await _saveApiKey();
    try {
      final reply = await _handleQuery(q);
      if (!mounted) return;
      setState(() => _lastTestReply = reply);
      _addLog('Тест OK: $reply');
    } catch (e) {
      if (!mounted) return;
      setState(() => _lastTestReply = 'Ошибка: $e');
      _addLog('Тест ERR: $e');
    } finally {
      if (mounted) setState(() => _testing = false);
    }
  }

  @override
  Widget build(BuildContext context) {
    final cs = Theme.of(context).colorScheme;
    return Scaffold(
      appBar: AppBar(
        backgroundColor: const Color(0xFF0A0D14),
        title: const Text('FliperAi Mobile Bridge'),
        actions: [
          Padding(
            padding: const EdgeInsets.only(right: 12),
            child: Chip(
              avatar: Icon(
                Icons.bluetooth,
                size: 16,
                color: _ble.connected ? Colors.greenAccent : Colors.grey,
              ),
              label: Text(_ble.connected ? 'BLE ON' : 'OFFLINE'),
              backgroundColor: const Color(0xFF131926),
            ),
          ),
        ],
      ),
      body: ListView(
        padding: const EdgeInsets.all(16),
        children: [
          // 1. Flipper Zero BLE Card
          Card(
            color: cs.surface,
            child: Padding(
              padding: const EdgeInsets.all(16),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  const Text(
                    'Flipper Zero (BLE GATT)',
                    style: TextStyle(fontSize: 16, fontWeight: FontWeight.bold),
                  ),
                  const SizedBox(height: 6),
                  Text(
                    _ble.connected
                        ? 'Подключено: ${_ble.deviceName}'
                        : 'Нет связи — Flipper работает на Local AI (в режиме AUTO).',
                    style: const TextStyle(color: Colors.white70, fontSize: 13),
                  ),
                  const SizedBox(height: 12),
                  SizedBox(
                    width: double.infinity,
                    child: FilledButton.icon(
                      onPressed: _scanning ? null : _toggleConnection,
                      icon: Icon(_ble.connected ? Icons.link_off : Icons.bluetooth_searching),
                      label: Text(
                        _scanning
                            ? 'Поиск Flipper...'
                            : (_ble.connected ? 'Отключить' : 'Подключиться к Flipper'),
                      ),
                    ),
                  ),
                ],
              ),
            ),
          ),
          const SizedBox(height: 12),

          // 2. Provider & Secure Key Card
          Card(
            color: cs.surface,
            child: Padding(
              padding: const EdgeInsets.all(16),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  const Text(
                    'AI-провайдер',
                    style: TextStyle(fontSize: 16, fontWeight: FontWeight.bold),
                  ),
                  const SizedBox(height: 10),
                  DropdownButtonFormField<AiProviderKind>(
                    value: _config.kind,
                    decoration: const InputDecoration(
                      border: OutlineInputBorder(),
                      labelText: 'Провайдер',
                    ),
                    items: AiProviderKind.values
                        .map((k) => DropdownMenuItem(value: k, child: Text(k.displayName)))
                        .toList(),
                    onChanged: (k) {
                      if (k != null) _onProviderChanged(k);
                    },
                  ),
                  const SizedBox(height: 10),
                  TextField(
                    controller: _modelController,
                    decoration: const InputDecoration(
                      border: OutlineInputBorder(),
                      labelText: 'Модель',
                    ),
                  ),
                  if (_config.kind == AiProviderKind.custom) ...[
                    const SizedBox(height: 10),
                    TextField(
                      controller: _endpointController,
                      decoration: const InputDecoration(
                        border: OutlineInputBorder(),
                        labelText: 'URL (OpenAI-compatible / Ollama)',
                      ),
                    ),
                  ],
                  const SizedBox(height: 10),
                  TextField(
                    controller: _apiKeyController,
                    obscureText: true,
                    decoration: const InputDecoration(
                      border: OutlineInputBorder(),
                      labelText: 'API-ключ (хранится только на телефоне)',
                    ),
                  ),
                  const SizedBox(height: 10),
                  SwitchListTile(
                    contentPadding: EdgeInsets.zero,
                    title: const Text('Авто-переход на Local AI'),
                    subtitle: const Text('Если связь пропала, Flipper отвечает сам'),
                    value: _config.autoFallbackLocal,
                    onChanged: (v) =>
                        setState(() => _config = _config.copyWith(autoFallbackLocal: v)),
                  ),
                  SizedBox(
                    width: double.infinity,
                    child: OutlinedButton.icon(
                      onPressed: _saveApiKey,
                      icon: const Icon(Icons.lock_outline),
                      label: const Text('Сохранить ключ безопасно'),
                    ),
                  ),
                ],
              ),
            ),
          ),
          const SizedBox(height: 12),

          // 3. Test Query Card
          Card(
            color: cs.surface,
            child: Padding(
              padding: const EdgeInsets.all(16),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  const Text(
                    'Проверка провайдера (до 256 байт)',
                    style: TextStyle(fontSize: 16, fontWeight: FontWeight.bold),
                  ),
                  const SizedBox(height: 10),
                  TextField(
                    controller: _testQueryController,
                    decoration: const InputDecoration(
                      border: OutlineInputBorder(),
                      hintText: 'Например: что такое Sub-GHz?',
                    ),
                  ),
                  const SizedBox(height: 10),
                  SizedBox(
                    width: double.infinity,
                    child: FilledButton(
                      onPressed: _testing ? null : _runTestQuery,
                      child: Text(_testing ? 'Думаю...' : 'Отправить тест'),
                    ),
                  ),
                  if (_lastTestReply != null) ...[
                    const SizedBox(height: 10),
                    Container(
                      width: double.infinity,
                      padding: const EdgeInsets.all(12),
                      decoration: BoxDecoration(
                        color: const Color(0xFF0A0D14),
                        borderRadius: BorderRadius.circular(8),
                      ),
                      child: Text(_lastTestReply!),
                    ),
                  ],
                ],
              ),
            ),
          ),
          const SizedBox(height: 12),

          // 4. Live Log Card
          Card(
            color: cs.surface,
            child: Padding(
              padding: const EdgeInsets.all(16),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  const Text(
                    'Лог моста FPAI/1',
                    style: TextStyle(fontSize: 16, fontWeight: FontWeight.bold),
                  ),
                  const SizedBox(height: 8),
                  for (final line in _logs.take(10))
                    Padding(
                      padding: const EdgeInsets.only(bottom: 4),
                      child: Text(
                        line,
                        style: const TextStyle(fontFamily: 'monospace', fontSize: 12, color: Colors.white70),
                      ),
                    ),
                ],
              ),
            ),
          ),
        ],
      ),
    );
  }
}
