import 'dart:io';
import 'dart:async';
import 'dart:typed_data';
import 'package:flutter_blue_plus/flutter_blue_plus.dart';
import '../protocol/fpai_protocol.dart';

typedef BridgeLogCallback = void Function(String line);
typedef BridgeQueryHandler = Future<String> Function(String query);

class ScannedFlipper {
  final BluetoothDevice device;
  final String name;
  final int rssi;
  final bool hasFpaiService;
  final bool hasSerialService;

  const ScannedFlipper({
    required this.device,
    required this.name,
    required this.rssi,
    required this.hasFpaiService,
    required this.hasSerialService,
  });
}

enum BridgeConnectionResult {
  fpaiReady,
  connectedNoFpaiService,
  failed,
}

/// BLE GATT bridge between Flipper Zero and FliperAi Mobile Companion.
/// Matches UUIDs in phone_bridge_protocol.h.
class BleBridgeService {
  static const String flipperSerialServiceUuid =
      '8fe5b3d5-2e7f-4a98-2a48-7acc60fe0000';

  final BridgeLogCallback onLog;
  final BridgeQueryHandler onQuery;

  BluetoothDevice? _device;
  BluetoothCharacteristic? _rxChar;
  BluetoothCharacteristic? _txChar;
  StreamSubscription<List<int>>? _txSub;
  StreamSubscription<BluetoothConnectionState>? _connSub;

  final FpaiRequestAssembler _assembler = FpaiRequestAssembler();
  bool _busy = false;
  int _mtuChunk = 20;

  bool connected = false;
  bool fpaiReady = false;
  String? deviceName;

  BleBridgeService({required this.onLog, required this.onQuery});

  /// Wait for iOS/Android Bluetooth adapter to settle (fixes CBManagerStateUnknown).
  Future<bool> ensureAdapterReady({Duration timeout = const Duration(seconds: 6)}) async {
    try {
      final state = await FlutterBluePlus.adapterState
          .firstWhere((s) => s != BluetoothAdapterState.unknown)
          .timeout(timeout);
      if (state == BluetoothAdapterState.on) return true;
      if (state == BluetoothAdapterState.off) {
        onLog('Bluetooth выключен. Включи Bluetooth в настройках телефона.');
      } else if (state == BluetoothAdapterState.unauthorized) {
        onLog('Нет разрешения на Bluetooth. Разреши доступ в настройках iOS/Android.');
      } else {
        onLog('Bluetooth недоступен ($state).');
      }
      return false;
    } on TimeoutException {
      onLog('Bluetooth не успел включиться. Попробуй ещё раз.');
      return false;
    }
  }

  /// Start scanning and emit live sorted Flipper Zero candidates.
  Future<void> startDiscovery({
    required void Function(List<ScannedFlipper> devices) onDevices,
    Duration timeout = const Duration(seconds: 8),
  }) async {
    final ready = await ensureAdapterReady();
    if (!ready) return;

    final fpaiGuid = Guid(FpaiProtocol.serviceUuid);
    final serialGuid = Guid(flipperSerialServiceUuid);
    final map = <String, ScannedFlipper>{};

    await stopDiscovery();

    final sub = FlutterBluePlus.scanResults.listen((results) {
      for (final r in results) {
        final advName = r.advertisementData.advName;
        final platName = r.device.platformName;
        final name = platName.isNotEmpty ? platName : advName;
        final hasFpai = r.advertisementData.serviceUuids.contains(fpaiGuid);
        final hasSerial = r.advertisementData.serviceUuids.contains(serialGuid);
        final looksLikeFlipper = hasFpai ||
            hasSerial ||
            name.toLowerCase().contains('flipper');

        if (!looksLikeFlipper) continue;

        final id = r.device.remoteId.str;
        map[id] = ScannedFlipper(
          device: r.device,
          name: name.isNotEmpty ? name : 'Flipper Zero',
          rssi: r.rssi,
          hasFpaiService: hasFpai,
          hasSerialService: hasSerial,
        );
      }

      final sorted = map.values.toList()
        ..sort((a, b) {
          if (a.hasFpaiService != b.hasFpaiService) {
            return a.hasFpaiService ? -1 : 1;
          }
          return b.rssi.compareTo(a.rssi);
        });
      onDevices(sorted);
    });

    onLog('Поиск Flipper Zero рядом...');
    await FlutterBluePlus.startScan(timeout: timeout);
    await Future<void>.delayed(timeout);
    await sub.cancel();
    await stopDiscovery();
  }

  Future<void> stopDiscovery() async {
    try {
      await FlutterBluePlus.stopScan();
    } catch (_) {}
  }

  Future<BridgeConnectionResult> connectToDevice(BluetoothDevice device) async {
    await stopDiscovery();
    await disconnect();

    _device = device;
    deviceName =
        device.platformName.isNotEmpty ? device.platformName : 'Flipper Zero';
    onLog('Подключение к $deviceName...');

    try {
      await device.connect(timeout: const Duration(seconds: 15));
    } catch (e) {
      onLog('Не удалось подключиться: $e');
      connected = false;
      fpaiReady = false;
      return BridgeConnectionResult.failed;
    }

    // Small settle delay so iOS finishes BLE pairing/encryption before GATT discovery.
    await Future<void>.delayed(const Duration(milliseconds: 500));

    if (Platform.isAndroid) {
      try {
        final mtu = await device
            .requestMtu(247)
            .timeout(const Duration(seconds: 3));
        _mtuChunk = (mtu - 3).clamp(20, 244);
      } catch (_) {
        _mtuChunk = 20;
      }
    } else {
      // On iOS CoreBluetooth negotiates MTU automatically.
      final cur = device.mtuNow;
      _mtuChunk = cur > 23 ? (cur - 3).clamp(20, 244) : 20;
    }

    _connSub = device.connectionState.listen((state) {
      final isUp = state == BluetoothConnectionState.connected;
      connected = isUp;
      if (!isUp) {
        fpaiReady = false;
        onLog('Связь потеряна — Flipper перейдёт на LOCAL (в режиме AUTO).');
      }
    });

    List<BluetoothService> services = const [];
    try {
      services = await device
          .discoverServices()
          .timeout(const Duration(seconds: 8));
    } catch (e) {
      connected = true;
      fpaiReady = false;
      onLog('Подключено к $deviceName, но не удалось прочитать GATT-сервисы: $e');
      return BridgeConnectionResult.connectedNoFpaiService;
    }

    final serviceGuid = Guid(FpaiProtocol.serviceUuid);
    final rxGuid = Guid(FpaiProtocol.rxUuid);
    final txGuid = Guid(FpaiProtocol.txUuid);

    for (final s in services) {
      if (s.uuid == serviceGuid) {
        for (final c in s.characteristics) {
          if (c.uuid == rxGuid) _rxChar = c;
          if (c.uuid == txGuid) _txChar = c;
        }
      }
    }

    connected = true;

    if (_rxChar == null || _txChar == null) {
      fpaiReady = false;
      onLog(
        'Подключено к $deviceName, но сервис FPAI/1 не найден в прошивке. '
        'Для живого обмена нужна BLE GATT интеграция в BT-стеке Flipper.',
      );
      return BridgeConnectionResult.connectedNoFpaiService;
    }

    try {
      await _txChar!.setNotifyValue(true).timeout(const Duration(seconds: 5));
    } catch (e) {
      fpaiReady = false;
      onLog('Подключено к $deviceName, но ошибка подписки FPAI/1 TX: $e');
      return BridgeConnectionResult.connectedNoFpaiService;
    }
    _txSub = _txChar!.onValueReceived.listen(_onIncomingChunk);
    fpaiReady = true;
    onLog('Подключено к $deviceName! Мост FPAI/1 активен.');
    return BridgeConnectionResult.fpaiReady;
  }

  Future<void> _onIncomingChunk(List<int> chunk) async {
    FpaiRequest? req;
    try {
      req = _assembler.addChunk(chunk);
    } on FormatException catch (e) {
      onLog('Ошибка фрейма: ${e.message}');
      return;
    }
    if (req == null) return;

    if (_busy) {
      await _writeFramed(
        FpaiProtocol.formatErrResponse(req.id, FpaiProtocol.errBusy),
      );
      return;
    }

    _busy = true;
    onLog('← Flipper #${req.id}: ${req.query}');
    try {
      final answer = await onQuery(req.query);
      final frame = FpaiProtocol.formatOkResponse(req.id, answer);
      await _writeFramed(frame);
      onLog('→ Flipper #${req.id} OK (${answer.length} симв.)');
    } catch (e) {
      await _writeFramed(
        FpaiProtocol.formatErrResponse(req.id, FpaiProtocol.errProvider),
      );
      onLog('→ Flipper #${req.id} ERR: $e');
    } finally {
      _busy = false;
    }
  }

  Future<void> _writeFramed(Uint8List bytes) async {
    if (_rxChar == null) return;
    for (var offset = 0; offset < bytes.length; offset += _mtuChunk) {
      final end =
          (offset + _mtuChunk < bytes.length) ? offset + _mtuChunk : bytes.length;
      await _rxChar!.write(bytes.sublist(offset, end), withoutResponse: false);
    }
  }

  Future<void> disconnect() async {
    await _txSub?.cancel();
    await _connSub?.cancel();
    _txSub = null;
    _connSub = null;
    _assembler.reset();
    if (_device != null) {
      try {
        await _device!.disconnect();
      } catch (_) {}
    }
    _device = null;
    _rxChar = null;
    _txChar = null;
    connected = false;
    fpaiReady = false;
    deviceName = null;
  }
}
