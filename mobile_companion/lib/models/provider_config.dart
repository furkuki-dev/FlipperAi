enum AiProviderKind {
  openai,
  gemini,
  anthropic,
  custom,
}

extension AiProviderKindX on AiProviderKind {
  String get id => name;

  String get displayName {
    switch (this) {
      case AiProviderKind.openai:
        return 'OpenAI';
      case AiProviderKind.gemini:
        return 'Google Gemini';
      case AiProviderKind.anthropic:
        return 'Anthropic Claude';
      case AiProviderKind.custom:
        return 'Custom / Ollama';
    }
  }

  String get defaultModel {
    switch (this) {
      case AiProviderKind.openai:
        return 'gpt-4o-mini';
      case AiProviderKind.gemini:
        return 'gemini-2.0-flash';
      case AiProviderKind.anthropic:
        return 'claude-3-5-haiku-latest';
      case AiProviderKind.custom:
        return 'qwen2.5:3b';
    }
  }

  String get defaultEndpoint {
    switch (this) {
      case AiProviderKind.openai:
        return 'https://api.openai.com/v1/chat/completions';
      case AiProviderKind.gemini:
        return 'https://generativelanguage.googleapis.com/v1beta';
      case AiProviderKind.anthropic:
        return 'https://api.anthropic.com/v1/messages';
      case AiProviderKind.custom:
        return 'http://192.168.1.100:11434/v1/chat/completions';
    }
  }
}

class ProviderConfig {
  final AiProviderKind kind;
  final String model;
  final String customEndpoint;
  final bool autoFallbackLocal;

  const ProviderConfig({
    required this.kind,
    required this.model,
    required this.customEndpoint,
    this.autoFallbackLocal = true,
  });

  ProviderConfig copyWith({
    AiProviderKind? kind,
    String? model,
    String? customEndpoint,
    bool? autoFallbackLocal,
  }) {
    return ProviderConfig(
      kind: kind ?? this.kind,
      model: model ?? this.model,
      customEndpoint: customEndpoint ?? this.customEndpoint,
      autoFallbackLocal: autoFallbackLocal ?? this.autoFallbackLocal,
    );
  }
}
