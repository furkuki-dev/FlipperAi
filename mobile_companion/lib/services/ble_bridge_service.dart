import 'dart:async';
import 'dart:typed_data';
import 'package:flutter_blue_plus/flutter_blue_plus.dart';
import '../protocol/fpai_protocol.dart';

typedef BridgeLogCallback = void Function(String line);
typedef BridgeQueryHandler = Future<String> Function(String query);

/// BLE GATT bridge between Flipper Zero and FliperAi Mobile Companion.
/// Matches UUIDs in phone_bridge_protocol.h.
class BleBridgeService {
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
  String? deviceName;

  BleBridgeService({required this.onLog, required this.onQuery});

  Future<void> scanAndConnect() async {
    onLog('Поиск Flipper Zero (FPAI/1)...');
    final serviceGuid = Guid(FpaiProtocol.serviceUuid);

    BluetoothDevice? found;
    final sub = FlutterBluePlus.scanResults.listen((results) {
      for (final r in results) {
        final hasService = r.advertisementData.serviceUuids.contains(serviceGuid);
        final name = r.device.platformName.isNotEmpty ? r.device.platformName : r.advertisementData.advName;
        if (hasService || name.toLowerCase().contains('flipper')) {
          found = r.device;
          break;
        }
      }
    });

    await FlutterBluePlus.startScan(timeout: const Duration(seconds: 6));
    await Future<void>.delayed(const Duration(seconds: 6));
    await FlutterBluePlus.stopScan();
    await sub.cancel();

    if (found == null) {
      onLog('Flipper Zero с сервисом FPAI/1 не найден.');
      return;
    }

    await connectToDevice(found!);
  }

  Future<void> connectToDevice(BluetoothDevice device) async {
    await disconnect();
    _device = device;
    deviceName = device.platformName.isNotEmpty ? device.platformName : 'Flipper Zero';
    onLog('Подключение к $deviceName...');

    await device.connect(timeout: const Duration(seconds: 10));
    try {
      final mtu = await device.requestMtu(247);
      _mtuChunk = (mtu - 3).clamp(20, 244);
    } catch (_) {
      _mtuChunk = 20;
    }
    _connSub = device.connectionState.listen((state) {
      connected = state == BluetoothConnectionState.connected;
      if (!connected) {
        onLog('Связь потеряна — Flipper перейдёт на LOCAL (в режиме AUTO).');
      }
    });

    final services = await device.discoverServices();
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

    if (_rxChar == null || _txChar == null) {
      onLog('Сервис FPAI/1 не найден на устройстве (нужна BLE GATT интеграция в прошивке).');
      connected = false;
      return;
    }

    await _txChar!.setNotifyValue(true);
    _txSub = _txChar!.onValueReceived.listen(_onIncomingChunk);
    connected = true;
    onLog('Подключено к $deviceName! Мост FPAI/1 активен.');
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
      await _writeFramed(FpaiProtocol.formatErrResponse(req.id, FpaiProtocol.errBusy));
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
      final end = (offset + _mtuChunk < bytes.length) ? offset + _mtuChunk : bytes.length;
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
    deviceName = null;
  }
}
