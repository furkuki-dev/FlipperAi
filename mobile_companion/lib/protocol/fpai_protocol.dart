import 'dart:convert';
import 'dart:typed_data';

/// Exact constants matching phone_bridge_protocol.h
class FpaiProtocol {
  static const int version = 1;
  static const String serviceUuid = '8f2f0001-6f5a-4b2c-9d31-464c49504149';
  static const String rxUuid = '8f2f0002-6f5a-4b2c-9d31-464c49504149';
  static const String txUuid = '8f2f0003-6f5a-4b2c-9d31-464c49504149';

  static const int maxQueryBytes = 160;
  static const int maxResponseBytes = 256;
  static const Duration requestTimeout = Duration(seconds: 15);

  /// Error codes matching FliperPhoneError enum in phone_bridge_protocol.h
  static const int errNone = 0;
  static const int errNoInternet = 1;
  static const int errProvider = 2;
  static const int errBadRequest = 3;
  static const int errBusy = 4;

  static Uint8List formatOkResponse(int requestId, String answer) {
    final truncated = truncateUtf8(answer.trim(), maxResponseBytes);
    final payloadBytes = utf8.encode(truncated);
    final header = utf8.encode(
      'FPAI/1 RES $requestId OK ${payloadBytes.length}\n',
    );
    return Uint8List.fromList([...header, ...payloadBytes]);
  }

  static Uint8List formatErrResponse(int requestId, int errorCode) {
    return Uint8List.fromList(utf8.encode('FPAI/1 RES $requestId ERR $errorCode\n'));
  }

  /// Truncate string cleanly on a UTF-8 codepoint boundary so it never exceeds maxBytes.
  static String truncateUtf8(String input, int maxBytes) {
    final bytes = utf8.encode(input);
    if (bytes.length <= maxBytes) return input;
    var end = maxBytes;
    // Walk back while pointing to UTF-8 continuation byte (10xxxxxx)
    while (end > 0 && (bytes[end] & 0xC0) == 0x80) {
      end--;
    }
    return utf8.decode(bytes.sublist(0, end), allowMalformed: false);
  }
}

class FpaiRequest {
  final int id;
  final String query;
  const FpaiRequest({required this.id, required this.query});
}

/// Incremental reassembler for fragmented BLE notifications carrying FPAI/1 REQ frames.
class FpaiRequestAssembler {
  final List<int> _buffer = [];
  DateTime? _firstChunkAt;

  void reset() {
    _buffer.clear();
    _firstChunkAt = null;
  }

  /// Add incoming BLE bytes. Returns a parsed [FpaiRequest] once a complete frame arrives.
  FpaiRequest? addChunk(List<int> chunk) {
    final now = DateTime.now();
    if (_firstChunkAt != null &&
        now.difference(_firstChunkAt!) > FpaiProtocol.requestTimeout) {
      reset();
    }
    if (_firstChunkAt == null && chunk.isNotEmpty) {
      _firstChunkAt = now;
    }

    _buffer.addAll(chunk);
    // Hard safety cap: header (< 64) + maxQueryBytes
    if (_buffer.length > FpaiProtocol.maxQueryBytes + 96) {
      reset();
      throw const FormatException('FPAI/1 oversized request frame');
    }

    final nlIndex = _buffer.indexOf(0x0A); // '\n'
    if (nlIndex == -1) return null;

    final header = utf8.decode(_buffer.sublist(0, nlIndex), allowMalformed: false);
    final match = RegExp(r'^FPAI/1 REQ (\d+) (\d+)$').firstMatch(header);
    if (match == null) {
      reset();
      throw FormatException('Malformed FPAI/1 header: $header');
    }

    final reqId = int.parse(match.group(1)!);
    final byteCount = int.parse(match.group(2)!);
    if (byteCount > FpaiProtocol.maxQueryBytes) {
      reset();
      throw FormatException('Payload too large: $byteCount');
    }

    final needed = nlIndex + 1 + byteCount;
    if (_buffer.length < needed) return null;

    final payloadBytes = _buffer.sublist(nlIndex + 1, needed);
    _buffer.removeRange(0, needed);
    _firstChunkAt = _buffer.isEmpty ? null : now;

    final query = utf8.decode(payloadBytes, allowMalformed: false);
    return FpaiRequest(id: reqId, query: query);
  }
}
