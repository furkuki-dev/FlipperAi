import 'dart:convert';
import 'dart:io';
import 'package:http/http.dart' as http;
import '../models/provider_config.dart';
import '../protocol/fpai_protocol.dart';

class AiServiceException implements Exception {
  final int protocolErrorCode;
  final String message;
  const AiServiceException(this.protocolErrorCode, this.message);

  @override
  String toString() => message;
}

class AiService {
  static const _systemPrompt =
      'Ты FliperAi — краткий помощник для Flipper Zero. '
      'Отвечай строго на русском языке, очень коротко (до 200 байт UTF-8, 1-2 предложения), '
      'без markdown и списков, чтобы текст влез на маленький экран 128x64.';

  Future<String> ask({
    required ProviderConfig config,
    required String? apiKey,
    required String query,
  }) async {
    final q = query.trim();
    if (q.isEmpty) {
      throw const AiServiceException(
        FpaiProtocol.errBadRequest,
        'Пустой запрос',
      );
    }

    if (config.kind != AiProviderKind.custom &&
        (apiKey == null || apiKey.trim().isEmpty)) {
      throw const AiServiceException(
        FpaiProtocol.errProvider,
        'Не задан API-ключ на телефоне',
      );
    }

    try {
      String reply;
      switch (config.kind) {
        case AiProviderKind.openai:
          reply = await _askOpenAiCompatible(
            url: config.kind.defaultEndpoint,
            model: config.model,
            apiKey: apiKey!,
            query: q,
          );
          break;
        case AiProviderKind.custom:
          reply = await _askOpenAiCompatible(
            url: config.customEndpoint,
            model: config.model,
            apiKey: apiKey ?? '',
            query: q,
          );
          break;
        case AiProviderKind.gemini:
          reply = await _askGemini(
            model: config.model,
            apiKey: apiKey!,
            query: q,
          );
          break;
        case AiProviderKind.anthropic:
          reply = await _askAnthropic(
            model: config.model,
            apiKey: apiKey!,
            query: q,
          );
          break;
      }
      return FpaiProtocol.truncateUtf8(reply.trim(), FpaiProtocol.maxResponseBytes);
    } on SocketException {
      throw const AiServiceException(
        FpaiProtocol.errNoInternet,
        'Нет интернета или недоступен сервер',
      );
    } on AiServiceException {
      rethrow;
    } catch (e) {
      throw AiServiceException(FpaiProtocol.errProvider, 'Ошибка провайдера: $e');
    }
  }

  Future<String> _askOpenAiCompatible({
    required String url,
    required String model,
    required String apiKey,
    required String query,
  }) async {
    final headers = <String, String>{'Content-Type': 'application/json'};
    if (apiKey.trim().isNotEmpty) {
      headers['Authorization'] = 'Bearer ${apiKey.trim()}';
    }
    final res = await http
        .post(
          Uri.parse(url),
          headers: headers,
          body: jsonEncode({
            'model': model,
            'max_tokens': 120,
            'messages': [
              {'role': 'system', 'content': _systemPrompt},
              {'role': 'user', 'content': query},
            ],
          }),
        )
        .timeout(FpaiProtocol.requestTimeout);

    if (res.statusCode < 200 || res.statusCode >= 300) {
      throw AiServiceException(
        FpaiProtocol.errProvider,
        'HTTP ${res.statusCode}',
      );
    }
    final data = jsonDecode(utf8.decode(res.bodyBytes)) as Map<String, dynamic>;
    final choices = data['choices'] as List<dynamic>;
    final msg = (choices.first as Map<String, dynamic>)['message'] as Map<String, dynamic>;
    return (msg['content'] as String?) ?? '';
  }

  Future<String> _askGemini({
    required String model,
    required String apiKey,
    required String query,
  }) async {
    final uri = Uri.parse(
      '${AiProviderKind.gemini.defaultEndpoint}/models/$model:generateContent?key=${Uri.encodeQueryComponent(apiKey.trim())}',
    );
    final res = await http
        .post(
          uri,
          headers: {'Content-Type': 'application/json'},
          body: jsonEncode({
            'systemInstruction': {
              'parts': [
                {'text': _systemPrompt}
              ]
            },
            'contents': [
              {
                'parts': [
                  {'text': query}
                ]
              }
            ],
            'generationConfig': {'maxOutputTokens': 120},
          }),
        )
        .timeout(FpaiProtocol.requestTimeout);

    if (res.statusCode < 200 || res.statusCode >= 300) {
      throw AiServiceException(
        FpaiProtocol.errProvider,
        'Gemini HTTP ${res.statusCode}',
      );
    }
    final data = jsonDecode(utf8.decode(res.bodyBytes)) as Map<String, dynamic>;
    final candidates = data['candidates'] as List<dynamic>;
    final content = (candidates.first as Map<String, dynamic>)['content'] as Map<String, dynamic>;
    final parts = content['parts'] as List<dynamic>;
    return ((parts.first as Map<String, dynamic>)['text'] as String?) ?? '';
  }

  Future<String> _askAnthropic({
    required String model,
    required String apiKey,
    required String query,
  }) async {
    final res = await http
        .post(
          Uri.parse(AiProviderKind.anthropic.defaultEndpoint),
          headers: {
            'Content-Type': 'application/json',
            'x-api-key': apiKey.trim(),
            'anthropic-version': '2023-06-01',
          },
          body: jsonEncode({
            'model': model,
            'max_tokens': 120,
            'system': _systemPrompt,
            'messages': [
              {'role': 'user', 'content': query},
            ],
          }),
        )
        .timeout(FpaiProtocol.requestTimeout);

    if (res.statusCode < 200 || res.statusCode >= 300) {
      throw AiServiceException(
        FpaiProtocol.errProvider,
        'Claude HTTP ${res.statusCode}',
      );
    }
    final data = jsonDecode(utf8.decode(res.bodyBytes)) as Map<String, dynamic>;
    final content = data['content'] as List<dynamic>;
    return ((content.first as Map<String, dynamic>)['text'] as String?) ?? '';
  }
}
