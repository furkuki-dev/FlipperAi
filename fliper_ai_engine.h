#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include "font_ru.h"

#define FLIPER_AI_KB_PATH        "/ext/apps_data/fliper_ai/kb.tsv"
#define FLIPER_AI_MAX_KB_ENTRIES 64
#define FLIPER_AI_MAX_TOKENS     16
#define FLIPER_AI_MAX_TOKEN_LEN  20
#define FLIPER_AI_MAX_ANSWER     256

typedef struct {
    const char* keywords;
    const char* answer;
} FliperAiBuiltinEntry;

// Built-in fallback knowledge base (used if kb.tsv is missing on SD card)
static const FliperAiBuiltinEntry fliper_ai_builtin_kb[] = {
    {
        "инфо,информац,прошивк,верси,билд,сборк,about,обновлен,узнать",
        "Привет! Это место: Settings -> About"
    },
    {
        "subghz,субггц,радио,пульт,шлагбаум,ворота,частот,433,868",
        "Sub-GHz: меню -> Sub-GHz. Read читает сигнал, Read RAW пишет сырой, Frequency Analyzer ищет частоту."
    },
    {
        "nfc,нфс,карта,пропуск,mifare,мифейр,13.56",
        "NFC (13.56 MHz): меню -> NFC -> Read. После чтения можно сохранить и запустить Emulate."
    },
    {
        "rfid,рфид,домофон,125,ключ,em4100,hid",
        "125 kHz RFID: меню -> 125 kHz RFID -> Read. Для записи на болванку выбери Saved -> Write."
    },
    {
        "ir,ик,инфракрасн,телевизор,кондиционер,пульт",
        "IR: меню -> Infrared -> Universal Remotes для ТВ или Learn New Remote чтобы скопировать свой пульт."
    },
    {
        "badusb,бадюсб,скрипт,ducky,клавиатур,usb",
        "BadUSB: клади .txt скрипты в /ext/badusb/ и запускай из меню -> Bad USB (или Bad KB по Bluetooth)."
    },
    {
        "ibutton,айбаттон,таблетк,dallas,cyfral,metakom",
        "iButton: меню -> iButton -> Read. Приложи ключ к контакту внизу Flipper."
    },
    {
        "gpio,гпио,пин,uart,spi,i2c,esp32,плата,wifi",
        "GPIO: меню -> GPIO -> USB-UART Bridge для ESP32/плат. Распиновка подписана на корпусе."
    },
    {
        "батар,заряд,процент,аккум,питани,разряд",
        "Заряд: Settings -> Power -> Battery Info. При зависании зажми Left + Back на 5 сек."
    },
    {
        "сброс,перезагруз,завис,dfu,восстанов,ребут",
        "Перезагрузка: Left + Back. Режим DFU для прошивки: нажми OK + Back, затем отпусти Back."
    },
    {
        "флешк,sd,карт,памят,папк,qflipper",
        "SD-карта: Settings -> Storage. Файлы приложений лежат в /ext/apps/, данные в /ext/apps_data/."
    },
    {
        "блютуз,bluetooth,ble,телефон,приложен",
        "Bluetooth: Settings -> Bluetooth -> On, затем подключи телефон через Flipper Mobile App."
    },
    {
        "язык,русск,клавиатур,шрифт,fliperai",
        "Я FliperAi! Работаю 100% локально. Базу знаний можно дополнить в /ext/apps_data/fliper_ai/kb.tsv."
    },
};

static inline bool is_word_sep(uint32_t cp) {
    return (cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n' ||
            cp == ',' || cp == '.' || cp == '!' || cp == '?' ||
            cp == ':' || cp == ';' || cp == '-' || cp == '(' ||
            cp == ')' || cp == '"' || cp == '\'' || cp == '/');
}

// Extract lowercase UTF-8 word tokens into uint32_t codepoint arrays.
static inline size_t ai_tokenize(
    const char* text,
    uint32_t tokens[FLIPER_AI_MAX_TOKENS][FLIPER_AI_MAX_TOKEN_LEN],
    size_t lens[FLIPER_AI_MAX_TOKENS]) {
    const char* p = text;
    size_t count = 0;

    while(*p && count < FLIPER_AI_MAX_TOKENS) {
        uint32_t cp = cp_to_lower(utf8_next_cp(&p));
        while(is_word_sep(cp) && *p) {
            cp = cp_to_lower(utf8_next_cp(&p));
        }
        if(is_word_sep(cp) || cp == 0) break;

        size_t len = 0;
        while(cp != 0 && !is_word_sep(cp)) {
            if(len < FLIPER_AI_MAX_TOKEN_LEN - 1) {
                tokens[count][len++] = cp;
            }
            if(!*p) break;
            cp = cp_to_lower(utf8_next_cp(&p));
        }
        if(len > 0) {
            tokens[count][len] = 0;
            lens[count] = len;
            count++;
        }
    }
    return count;
}

// Lightweight Russian suffix trimmer (codepoint-safe).
static inline size_t ai_stem_len(const uint32_t* tok, size_t len) {
    if(len <= 3) return len;
    // Strip common 2-char Russian endings when word is long enough
    if(len >= 6) {
        uint32_t a = tok[len - 2];
        uint32_t b = tok[len - 1];
        if((a == 0x043E && b == 0x0439) || // ой
           (a == 0x0438 && b == 0x0439) || // ий
           (a == 0x044B && b == 0x0439) || // ый
           (a == 0x0430 && b == 0x044F) || // ая
           (a == 0x044F && b == 0x044F) || // яя
           (a == 0x044B && b == 0x0435) || // ые
           (a == 0x0438 && b == 0x0435) || // ие
           (a == 0x043E && b == 0x0432) || // ов
           (a == 0x0435 && b == 0x0432) || // ев
           (a == 0x0430 && b == 0x0445) || // ах
           (a == 0x044F && b == 0x0445) || // ях
           (a == 0x0438 && b == 0x0438) || // ии
           (a == 0x0442 && b == 0x044C)) { // ть
            return len - 2;
        }
    }
    // Strip common 1-char Russian endings
    if(len >= 5) {
        uint32_t last = tok[len - 1];
        if(last == 0x0430 || last == 0x044F || last == 0x0435 ||
           last == 0x0438 || last == 0x044B || last == 0x0443 ||
           last == 0x044E || last == 0x043E || last == 0x044C) {
            return len - 1;
        }
    }
    return len;
}

static inline bool cp_eq(const uint32_t* a, size_t alen, const uint32_t* b, size_t blen) {
    if(alen != blen) return false;
    for(size_t i = 0; i < alen; i++) {
        if(a[i] != b[i]) return false;
    }
    return true;
}

static inline bool cp_starts_with(const uint32_t* str, size_t slen, const uint32_t* pre, size_t plen) {
    if(plen > slen) return false;
    for(size_t i = 0; i < plen; i++) {
        if(str[i] != pre[i]) return false;
    }
    return true;
}

static inline bool cp_contains(const uint32_t* hay, size_t hlen, const uint32_t* needle, size_t nlen) {
    if(nlen == 0 || nlen > hlen) return false;
    for(size_t i = 0; i + nlen <= hlen; i++) {
        bool ok = true;
        for(size_t j = 0; j < nlen; j++) {
            if(hay[i + j] != needle[j]) {
                ok = false;
                break;
            }
        }
        if(ok) return true;
    }
    return false;
}

static inline int ai_keyword_match_score(
    const uint32_t* query,
    size_t query_len,
    const uint32_t* keyword,
    size_t keyword_len) {
    size_t query_stem = ai_stem_len(query, query_len);
    size_t keyword_stem = ai_stem_len(keyword, keyword_len);

    if(cp_eq(query, query_len, keyword, keyword_len)) return 5;
    if(query_stem >= 3 && keyword_stem >= 3 &&
       cp_eq(query, query_stem, keyword, keyword_stem)) return 4;

    if(keyword_len >= 3 && query_len >= 3 &&
       (cp_starts_with(query, query_len, keyword, keyword_len) ||
        cp_starts_with(keyword, keyword_len, query, query_len))) return 2;

    if(keyword_len >= 4 && query_len >= 4 &&
       (cp_contains(query, query_len, keyword, keyword_len) ||
        cp_contains(keyword, keyword_len, query, query_len))) return 1;

    return 0;
}

// Score each query token only once. This prevents a keyword list containing
// many synonyms from artificially inflating one answer's score.
static inline int ai_score_keywords(
    const uint32_t qtoks[FLIPER_AI_MAX_TOKENS][FLIPER_AI_MAX_TOKEN_LEN],
    const size_t qlens[FLIPER_AI_MAX_TOKENS],
    size_t qcount,
    const char* keywords_csv) {
    int score = 0;

    for(size_t qi = 0; qi < qcount; qi++) {
        const char* p = keywords_csv;
        int best_for_token = 0;

        while(*p) {
            while(*p == ',' || *p == ' ' || *p == '\t') p++;
            if(!*p) break;

            uint32_t kw[FLIPER_AI_MAX_TOKEN_LEN];
            size_t kwlen = 0;
            while(*p && *p != ',' && *p != '\r' && *p != '\n' && *p != '\t') {
                uint32_t cp = cp_to_lower(utf8_next_cp(&p));
                if(kwlen < FLIPER_AI_MAX_TOKEN_LEN - 1) kw[kwlen++] = cp;
            }

            if(kwlen > 0) {
                int match = ai_keyword_match_score(qtoks[qi], qlens[qi], kw, kwlen);
                if(match > best_for_token) best_for_token = match;
                if(best_for_token == 5) break;
            }
        }

        score += best_for_token;
    }

    return score;
}

static inline bool ai_has_greeting(
    const uint32_t qtoks[FLIPER_AI_MAX_TOKENS][FLIPER_AI_MAX_TOKEN_LEN],
    const size_t qlens[FLIPER_AI_MAX_TOKENS],
    size_t qcount) {
    return ai_score_keywords(qtoks, qlens, qcount, "привет,хай,здравствуй,дарова,hello,hi") > 0;
}

static inline bool ai_starts_with_privet(const char* ans) {
    const char* p = ans;
    uint32_t first = cp_to_lower(utf8_next_cp(&p));
    // 'п' = 0x043F
    return first == 0x043F || first == 'h';
}

static inline void ai_format_reply(
    char* out,
    size_t out_size,
    bool greeted,
    const char* best_answer) {
    if(greeted && !ai_starts_with_privet(best_answer)) {
        const char* prefix = "Привет! ";
        size_t plen = strlen(prefix);
        if(plen < out_size - 1) {
            memcpy(out, prefix, plen);
            size_t avail = out_size - 1 - plen;
            size_t alen = strlen(best_answer);
            if(alen > avail) alen = avail;
            memcpy(out + plen, best_answer, alen);
            out[plen + alen] = '\0';
            return;
        }
    }
    size_t alen = strlen(best_answer);
    if(alen >= out_size) alen = out_size - 1;
    memcpy(out, best_answer, alen);
    out[alen] = '\0';
}

// Query built-in KB (always available even without SD card kb.tsv).
static inline int ai_query_builtin(
    const uint32_t qtoks[FLIPER_AI_MAX_TOKENS][FLIPER_AI_MAX_TOKEN_LEN],
    const size_t qlens[FLIPER_AI_MAX_TOKENS],
    size_t qcount,
    const char** out_answer) {
    int best_score = 0;
    const char* best_ans = NULL;
    size_t n = sizeof(fliper_ai_builtin_kb) / sizeof(fliper_ai_builtin_kb[0]);

    for(size_t i = 0; i < n; i++) {
        int s = ai_score_keywords(qtoks, qlens, qcount, fliper_ai_builtin_kb[i].keywords);
        if(s > best_score) {
            best_score = s;
            best_ans = fliper_ai_builtin_kb[i].answer;
        }
    }
    *out_answer = best_ans;
    return best_score;
}
