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

  Future<void> _openFlipperPicker() async {
    if (_ble.connected) {
      await _ble.disconnect();
      if (mounted) setState(() {});
      _addLog('Отключено от Flipper Zero.');
      return;
    }

    await showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      backgroundColor: const Color(0xFF131926),
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(20)),
      ),
      builder: (sheetCtx) {
        return _FlipperPickerSheet(
          ble: _ble,
          onConnected: (result) {
            if (mounted) setState(() {});
            Navigator.of(sheetCtx).pop();
            if (result == BridgeConnectionResult.connectedNoFpaiService) {
              ScaffoldMessenger.of(context).showSnackBar(
                const SnackBar(
                  content: Text(
                    'Flipper подключён, но сервис FPAI/1 пока не добавлен в прошивку.',
                  ),
                ),
              );
            }
          },
        );
      },
    );
    if (mounted) setState(() {});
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
    final pillLabel = _ble.fpaiReady
        ? 'BLE ON'
        : (_ble.connected ? 'BT (NO FPAI)' : 'OFFLINE');
    final pillColor = _ble.fpaiReady
        ? Colors.greenAccent
        : (_ble.connected ? Colors.orangeAccent : Colors.grey);

    return Scaffold(
      appBar: AppBar(
        backgroundColor: const Color(0xFF0A0D14),
        title: const Text('FliperAi Mobile Bridge'),
        actions: [
          Padding(
            padding: const EdgeInsets.only(right: 12),
            child: Chip(
              avatar: Icon(Icons.bluetooth, size: 16, color: pillColor),
              label: Text(pillLabel, style: const TextStyle(fontSize: 12)),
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
                    _ble.fpaiReady
                        ? 'Мост FPAI/1 активен: ${_ble.deviceName}'
                        : (_ble.connected
                            ? 'Подключено: ${_ble.deviceName} (в прошивке ещё нет сервиса FPAI/1)'
                            : 'Нет связи — Flipper работает на Local AI (в режиме AUTO).'),
                    style: const TextStyle(color: Colors.white70, fontSize: 13),
                  ),
                  const SizedBox(height: 12),
                  SizedBox(
                    width: double.infinity,
                    child: FilledButton.icon(
                      onPressed: _openFlipperPicker,
                      icon: Icon(_ble.connected ? Icons.link_off : Icons.bluetooth_searching),
                      label: Text(
                        _ble.connected ? 'Отключить' : 'Подключиться к Flipper',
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
                        style: const TextStyle(
                          fontFamily: 'monospace',
                          fontSize: 12,
                          color: Colors.white70,
                        ),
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

class _FlipperPickerSheet extends StatefulWidget {
  final BleBridgeService ble;
  final void Function(BridgeConnectionResult result) onConnected;

  const _FlipperPickerSheet({
    required this.ble,
    required this.onConnected,
  });

  @override
  State<_FlipperPickerSheet> createState() => _FlipperPickerSheetState();
}

class _FlipperPickerSheetState extends State<_FlipperPickerSheet> {
  List<ScannedFlipper> _devices = [];
  bool _scanning = false;
  String? _connectingId;
  String? _errorText;

  @override
  void initState() {
    super.initState();
    _scan();
  }

  @override
  void dispose() {
    widget.ble.stopDiscovery();
    super.dispose();
  }

  Future<void> _scan() async {
    if (!mounted) return;
    setState(() {
      _scanning = true;
      _devices = [];
    });
    try {
      await widget.ble.startDiscovery(
        onDevices: (list) {
          if (mounted) setState(() => _devices = list);
        },
      );
    } finally {
      if (mounted) setState(() => _scanning = false);
    }
  }

  Future<void> _connect(ScannedFlipper item) async {
    setState(() {
      _connectingId = item.device.remoteId.str;
      _errorText = null;
    });
    BridgeConnectionResult res = BridgeConnectionResult.failed;
    try {
      res = await widget.ble.connectToDevice(item.device);
    } catch (e) {
      if (mounted) {
        setState(() => _errorText = 'Ошибка подключения: $e');
      }
    } finally {
      if (mounted) {
        setState(() => _connectingId = null);
      }
    }
    if (!mounted) return;
    if (res != BridgeConnectionResult.failed) {
      widget.onConnected(res);
    } else if (_errorText == null) {
      setState(() => _errorText = 'Не удалось подключиться. Попробуй снова.');
    }
  }

  @override
  Widget build(BuildContext context) {
    return SafeArea(
      child: Padding(
        padding: const EdgeInsets.fromLTRB(16, 12, 16, 20),
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Center(
              child: Container(
                width: 36,
                height: 4,
                margin: const EdgeInsets.only(bottom: 14),
                decoration: BoxDecoration(
                  color: Colors.white24,
                  borderRadius: BorderRadius.circular(2),
                ),
              ),
            ),
            Row(
              children: [
                const Icon(Icons.bluetooth_searching, color: Color(0xFFFF8C2E)),
                const SizedBox(width: 10),
                const Expanded(
                  child: Text(
                    'Выбор Flipper Zero',
                    style: TextStyle(fontSize: 18, fontWeight: FontWeight.bold),
                  ),
                ),
                TextButton.icon(
                  onPressed: _scanning ? null : _scan,
                  icon: const Icon(Icons.refresh, size: 18),
                  label: const Text('Обновить'),
                ),
              ],
            ),
            const SizedBox(height: 6),
            Text(
              _scanning
                  ? 'Ищу устройства Flipper рядом...'
                  : (_devices.isEmpty
                      ? 'Устройства не найдены. Убедись, что Bluetooth на Flipper включён.'
                      : 'Нажми на свой Flipper, чтобы подключиться:'),
              style: const TextStyle(color: Colors.white70, fontSize: 13),
            ),
            if (_errorText != null) ...[
              const SizedBox(height: 8),
              Text(
                _errorText!,
                style: const TextStyle(color: Colors.redAccent, fontSize: 12),
              ),
            ],
            const SizedBox(height: 12),
            if (_scanning && _devices.isEmpty)
              const Padding(
                padding: EdgeInsets.symmetric(vertical: 28),
                child: Center(child: CircularProgressIndicator()),
              )
            else
              ConstrainedBox(
                constraints: const BoxConstraints(maxHeight: 280),
                child: ListView.separated(
                  shrinkWrap: true,
                  itemCount: _devices.length,
                  separatorBuilder: (_, __) => const SizedBox(height: 8),
                  itemBuilder: (_, i) {
                    final item = _devices[i];
                    final isConnecting =
                        _connectingId == item.device.remoteId.str;
                    return Container(
                      decoration: BoxDecoration(
                        color: const Color(0xFF0A0D14),
                        borderRadius: BorderRadius.circular(12),
                        border: Border.all(
                          color: item.hasFpaiService
                              ? Colors.greenAccent.withValues(alpha: 0.5)
                              : Colors.white12,
                        ),
                      ),
                      child: ListTile(
                        leading: CircleAvatar(
                          backgroundColor: const Color(0xFFFF8C2E).withValues(alpha: 0.2),
                          child: const Icon(Icons.memory, color: Color(0xFFFF8C2E)),
                        ),
                        title: Text(
                          item.name,
                          style: const TextStyle(fontWeight: FontWeight.w600),
                        ),
                        subtitle: Text(
                          '${item.hasFpaiService ? "FPAI/1 готов" : "Flipper BT"} • ${item.rssi} dBm',
                          style: TextStyle(
                            color: item.hasFpaiService
                                ? Colors.greenAccent
                                : Colors.white60,
                            fontSize: 12,
                          ),
                        ),
                        trailing: isConnecting
                            ? const SizedBox(
                                width: 22,
                                height: 22,
                                child: CircularProgressIndicator(strokeWidth: 2),
                              )
                            : FilledButton(
                                onPressed: _connectingId == null
                                    ? () => _connect(item)
                                    : null,
                                child: const Text('Подкл.'),
                              ),
                      ),
                    );
                  },
                ),
              ),
          ],
        ),
      ),
    );
  }
}
