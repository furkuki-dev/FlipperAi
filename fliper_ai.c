#include <furi.h>
#include <gui/gui.h>
#include <gui/view_port.h>
#include <input/input.h>
#include <storage/storage.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#include "font_ru.h"
#include "fliper_ai_engine.h"
#include "ai_provider.h"
#include "phone_bridge_protocol.h"
#include "phone_bridge_framing.h"

#define QUERY_BUF_SIZE   FLIPER_PHONE_MAX_QUERY
#define ANSWER_BUF_SIZE  FLIPER_PHONE_MAX_RESPONSE
#define LINE_BUF_SIZE    256
#define SD_READ_BUF_SIZE 512
#define MAX_ANSWER_LINES 16
#define CHARS_PER_LINE   21 // 128px / 6px per char

#define KB_ROWS 4
#define KB_COLS 11

#define THINK_MIN_MS   750
#define THINK_FRAME_MS 80

typedef enum {
    ViewModeInput = 0,
    ViewModeThinking = 1,
    ViewModeAnswer = 2,
} ViewMode;

typedef struct {
    char buf[SD_READ_BUF_SIZE];
    size_t pos;
    size_t len;
    File* file;
} BufferedReader;

typedef struct {
    bool connected;
    uint32_t next_request_id;
    char last_error[64];
} PhoneBridgeState;

typedef struct {
    Gui* gui;
    ViewPort* view_port;
    FuriMessageQueue* event_queue;
    FuriMutex* mutex;
    FuriThread* worker;

    ViewMode mode;
    bool running;
    bool lang_ru; // true = RU, false = EN

    bool worker_done;
    uint32_t think_start_tick;
    uint8_t anim_frame;

    int cursor_row;
    int cursor_col;

    AiProviderRouter router;
    PhoneBridgeState phone_bridge;

    char query[QUERY_BUF_SIZE];
    char answer[ANSWER_BUF_SIZE];
    char answer_lines[MAX_ANSWER_LINES][64];
    int answer_line_count;
    int scroll_line;
    bool loaded_from_sd;
} FliperAiApp;

// 3 character rows + 1 control row (4 special keys)
static const char* kb_ru[3][KB_COLS] = {
    {"й", "ц", "у", "к", "е", "н", "г", "ш", "щ", "з", "х"},
    {"ф", "ы", "в", "а", "п", "р", "о", "л", "д", "ж", "э"},
    {"я", "ч", "с", "м", "и", "т", "ь", "б", "ю", "ъ", "ё"},
};

static const char* kb_en[3][KB_COLS] = {
    {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "-"},
    {"a", "s", "d", "f", "g", "h", "j", "k", "l", ".", "?"},
    {"z", "x", "c", "v", "b", "n", "m", "0", "1", "2", "3"},
};

// 8 positions around a circle (radius ~10px) for the spinner
static const int8_t spinner_dx[8] = {0, 7, 10, 7, 0, -7, -10, -7};
static const int8_t spinner_dy[8] = {-10, -7, 0, 7, 10, 7, 0, -7};

// Word-wrap UTF-8 Russian/ASCII text into fixed-width lines for 128x64 OLED.
static void wrap_text_lines(FliperAiApp* app, const char* text) {
    app->answer_line_count = 0;
    app->scroll_line = 0;

    const char* p = text;
    while(*p && app->answer_line_count < MAX_ANSWER_LINES) {
        char* out = app->answer_lines[app->answer_line_count];
        size_t out_pos = 0;
        int col = 0;
        size_t last_space_pos = 0;
        const char* last_space_ptr = NULL;

        while(*p && col < CHARS_PER_LINE) {
            const char* char_start = p;
            uint32_t cp = utf8_next_cp(&p);
            size_t clen = (size_t)(p - char_start);

            if(cp == '\n') {
                last_space_ptr = NULL;
                break;
            }
            if(cp == ' ') {
                last_space_pos = out_pos;
                last_space_ptr = p;
            }
            if(out_pos + clen >= sizeof(app->answer_lines[0]) - 1) break;
            memcpy(out + out_pos, char_start, clen);
            out_pos += clen;
            col++;
        }

        // Break at last space if we stopped mid-word
        if(*p && *p != ' ' && *p != '\n' && last_space_ptr && last_space_pos > 0) {
            out_pos = last_space_pos;
            p = last_space_ptr;
        } else {
            while(*p == ' ') p++;
        }

        out[out_pos] = '\0';
        app->answer_line_count++;
    }
}

static bool br_read_char(BufferedReader* br, char* out_ch) {
    if(br->pos >= br->len) {
        br->len = storage_file_read(br->file, br->buf, SD_READ_BUF_SIZE);
        br->pos = 0;
        if(br->len == 0) return false;
    }
    *out_ch = br->buf[br->pos++];
    return true;
}

static bool br_read_line(BufferedReader* br, char* buf, size_t max_len) {
    size_t pos = 0;
    char ch = 0;
    while(true) {
        if(!br_read_char(br, &ch)) {
            if(pos == 0) return false;
            break;
        }
        if(ch == '\r') continue;
        if(ch == '\n') break;
        if(pos < max_len - 1) {
            buf[pos++] = ch;
        }
    }
    buf[pos] = '\0';
    return true;
}

/* Local AI provider: checks SD card kb.tsv first, then built-in fallback KB. */
static AiProviderStatus local_ai_request(
    void* context,
    const char* query,
    char* response,
    size_t response_capacity) {
    FliperAiApp* app = context;
    uint32_t qtoks[FLIPER_AI_MAX_TOKENS][FLIPER_AI_MAX_TOKEN_LEN];
    size_t qlens[FLIPER_AI_MAX_TOKENS];
    size_t qcount = ai_tokenize(query, qtoks, qlens);

    if(qcount == 0) {
        snprintf(response, response_capacity, "Напечатай вопрос, например: где версия прошивки?");
        app->loaded_from_sd = false;
        return AiProviderStatusOk;
    }

    bool greeted = ai_has_greeting(qtoks, qlens, qcount);
    int best_score = 0;
    char best_sd_answer[ANSWER_BUF_SIZE];
    best_sd_answer[0] = '\0';

    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    if(storage_file_open(file, FLIPER_AI_KB_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
        BufferedReader br;
        br.file = file;
        br.pos = 0;
        br.len = 0;

        char line[LINE_BUF_SIZE];
        while(br_read_line(&br, line, sizeof(line))) {
            if(line[0] == '\0' || line[0] == '#') continue;
            char* tab = strchr(line, '\t');
            if(!tab) continue;
            *tab = '\0';
            int s = ai_score_keywords(qtoks, qlens, qcount, line);
            if(s > best_score) {
                best_score = s;
                strncpy(best_sd_answer, tab + 1, ANSWER_BUF_SIZE - 1);
                best_sd_answer[ANSWER_BUF_SIZE - 1] = '\0';
            }
        }
        storage_file_close(file);
    }
    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);

    const char* builtin_ans = NULL;
    int builtin_score = ai_query_builtin(qtoks, qlens, qcount, &builtin_ans);

    furi_mutex_acquire(app->mutex, FuriWaitForever);
    app->loaded_from_sd = false;
    if(best_score >= 3 && best_score >= builtin_score && best_sd_answer[0] != '\0') {
        app->loaded_from_sd = true;
        ai_format_reply(response, response_capacity, greeted, best_sd_answer);
    } else if(builtin_score >= 3 && builtin_ans) {
        ai_format_reply(response, response_capacity, greeted, builtin_ans);
    } else if(greeted) {
        snprintf(
            response,
            response_capacity,
            "Привет! Я FliperAi. Спроси про прошивку, Sub-GHz, NFC, RFID, IR, BadUSB или GPIO.");
    } else {
        snprintf(
            response,
            response_capacity,
            "Пока не знаю ответа. Добавь его в /ext/apps_data/fliper_ai/kb.tsv!");
    }
    furi_mutex_release(app->mutex);

    return AiProviderStatusOk;
}

/* Phone BLE Bridge provider (protocol FPAI/1).
 * Note: external .fap apps on Flipper Zero cannot register a custom BLE GATT
 * service without firmware BT stack integration. This provider prepares the
 * validated FPAI/1 frame and returns AiProviderStatusUnavailable until a
 * custom GATT transport is bound, allowing AUTO mode to fall back cleanly to
 * the local engine.
 */
static AiProviderStatus phone_ai_request(
    void* context,
    const char* query,
    char* response,
    size_t response_capacity) {
    FliperAiApp* app = context;
    (void)response;
    (void)response_capacity;

    uint32_t req_id = ++app->phone_bridge.next_request_id;
    char framed_req[FLIPER_PHONE_MAX_QUERY + 48];
    size_t req_len = fpai_format_request(req_id, query, framed_req, sizeof(framed_req));
    if(req_len == 0) {
        return AiProviderStatusProtocolError;
    }

    if(!app->phone_bridge.connected) {
        snprintf(app->phone_bridge.last_error, sizeof(app->phone_bridge.last_error), "Телефон не подключен");
        return AiProviderStatusUnavailable;
    }

    /* Transport hook: send framed_req[0..req_len] via custom BLE GATT TX,
     * reassemble RX bytes within FLIPER_PHONE_REQUEST_TIMEOUT_MS, and validate
     * with fpai_parse_response(..., req_id, ...).
     */
    return AiProviderStatusUnavailable;
}

static const char* mode_short_label(AiProviderMode mode) {
    switch(mode) {
    case AiProviderModeLocal:
        return "LOC";
    case AiProviderModeCloud:
        return "CLD";
    case AiProviderModeAuto:
    default:
        return "AUTO";
    }
}

static void cycle_ai_mode(FliperAiApp* app) {
    if(app->router.mode == AiProviderModeAuto) {
        app->router.mode = AiProviderModeLocal;
    } else if(app->router.mode == AiProviderModeLocal) {
        app->router.mode = AiProviderModeCloud;
    } else {
        app->router.mode = AiProviderModeAuto;
    }
}

static void fliper_ai_answer_query(FliperAiApp* app) {
    char tmp_answer[ANSWER_BUF_SIZE];
    tmp_answer[0] = '\0';

    AiProviderStatus st = ai_provider_router_request(
        &app->router, app->query, tmp_answer, sizeof(tmp_answer));

    furi_mutex_acquire(app->mutex, FuriWaitForever);
    if(st == AiProviderStatusOk && tmp_answer[0] != '\0') {
        strncpy(app->answer, tmp_answer, ANSWER_BUF_SIZE - 1);
        app->answer[ANSWER_BUF_SIZE - 1] = '\0';
    } else if(app->router.mode == AiProviderModeCloud) {
        snprintf(
            app->answer,
            ANSWER_BUF_SIZE,
            "Нет связи с телефоном (BLE). Включи AUTO для локального режима.");
    } else {
        snprintf(app->answer, ANSWER_BUF_SIZE, "Ошибка AI-маршрутизатора. Попробуй снова.");
    }
    wrap_text_lines(app, app->answer);
    furi_mutex_release(app->mutex);
}

static int32_t fliper_ai_worker_cb(void* ctx) {
    FliperAiApp* app = ctx;
    fliper_ai_answer_query(app);
    furi_mutex_acquire(app->mutex, FuriWaitForever);
    app->worker_done = true;
    furi_mutex_release(app->mutex);
    return 0;
}

static void start_thinking(FliperAiApp* app) {
    if(app->worker) {
        furi_thread_join(app->worker);
        furi_thread_free(app->worker);
        app->worker = NULL;
    }
    app->worker_done = false;
    app->anim_frame = 0;
    app->think_start_tick = furi_get_tick();
    app->mode = ViewModeThinking;

    app->worker = furi_thread_alloc();
    if(!app->worker) {
        snprintf(app->answer, ANSWER_BUF_SIZE, "Не удалось запустить AI-поток. Попробуй ещё раз.");
        wrap_text_lines(app, app->answer);
        app->mode = ViewModeAnswer;
        app->worker_done = true;
        return;
    }
    furi_thread_set_name(app->worker, "FliperAiWork");
    furi_thread_set_stack_size(app->worker, 3072);
    furi_thread_set_context(app->worker, app);
    furi_thread_set_callback(app->worker, fliper_ai_worker_cb);
    furi_thread_start(app->worker);
}

static void stop_worker_if_running(FliperAiApp* app) {
    if(app->worker) {
        furi_thread_join(app->worker);
        furi_thread_free(app->worker);
        app->worker = NULL;
    }
}

static void query_append_str(FliperAiApp* app, const char* s) {
    size_t cur = strlen(app->query);
    size_t add = strlen(s);
    if(cur + add < QUERY_BUF_SIZE - 1) {
        memcpy(app->query + cur, s, add);
        app->query[cur + add] = '\0';
    }
}

static void query_backspace_utf8(FliperAiApp* app) {
    size_t len = strlen(app->query);
    if(len == 0) return;
    while(len > 0 && (((uint8_t)app->query[len - 1] & 0xC0) == 0x80)) {
        len--;
    }
    if(len > 0) len--;
    app->query[len] = '\0';
}

static void draw_input_view(Canvas* canvas, FliperAiApp* app) {
    canvas_draw_frame(canvas, 0, 0, 128, 13);

    const char* disp = app->query;
    size_t qlen = strlen(disp);
    if(qlen > 0) {
        int chars = 0;
        const char* p = disp;
        while(*p) {
            utf8_next_cp(&p);
            chars++;
        }
        int skip = chars - 14;
        p = disp;
        while(skip > 0 && *p) {
            utf8_next_cp(&p);
            skip--;
        }
        disp = p;
        draw_str_ru(canvas, 2, 3, disp);
    } else {
        draw_str_ru(canvas, 2, 3, "Вопрос...");
    }

    // Mode pill on top right: [AUTO] / [LOC] / [CLD]
    const char* mlabel = mode_short_label(app->router.mode);
    canvas_set_color(canvas, ColorBlack);
    canvas_draw_box(canvas, 100, 1, 27, 11);
    canvas_set_color(canvas, ColorWhite);
    draw_str_ru(canvas, 102, 3, mlabel);
    canvas_set_color(canvas, ColorBlack);

    for(int r = 0; r < 3; r++) {
        for(int c = 0; c < KB_COLS; c++) {
            int x = 1 + c * 11;
            int y = 16 + r * 11;
            const char* ch = app->lang_ru ? kb_ru[r][c] : kb_en[r][c];
            bool selected = (app->cursor_row == r && app->cursor_col == c);
            if(selected) {
                canvas_set_color(canvas, ColorBlack);
                canvas_draw_box(canvas, x, y, 10, 10);
                canvas_set_color(canvas, ColorWhite);
                draw_str_ru(canvas, x + 2, y + 1, ch);
                canvas_set_color(canvas, ColorBlack);
            } else {
                draw_str_ru(canvas, x + 2, y + 1, ch);
            }
        }
    }

    const char* ctrl_labels[4] = {
        "ПРОБ",
        "DEL",
        app->lang_ru ? "EN" : "RU",
        "OK",
    };
    const int ctrl_x[4] = {1, 36, 68, 97};
    const int ctrl_w[4] = {33, 30, 27, 29};

    for(int i = 0; i < 4; i++) {
        bool selected = (app->cursor_row == 3 && app->cursor_col == i);
        int y = 51;
        if(selected) {
            canvas_set_color(canvas, ColorBlack);
            canvas_draw_box(canvas, ctrl_x[i], y, ctrl_w[i], 11);
            canvas_set_color(canvas, ColorWhite);
            draw_str_ru(canvas, ctrl_x[i] + 4, y + 2, ctrl_labels[i]);
            canvas_set_color(canvas, ColorBlack);
        } else {
            canvas_draw_frame(canvas, ctrl_x[i], y, ctrl_w[i], 11);
            draw_str_ru(canvas, ctrl_x[i] + 4, y + 2, ctrl_labels[i]);
        }
    }
}

static void draw_thinking_view(Canvas* canvas, FliperAiApp* app) {
    canvas_set_color(canvas, ColorBlack);
    canvas_draw_box(canvas, 0, 0, 128, 11);
    canvas_set_color(canvas, ColorWhite);
    draw_str_ru(canvas, 2, 2, "FliperAi");
    draw_str_ru(canvas, 100, 2, mode_short_label(app->router.mode));
    canvas_set_color(canvas, ColorBlack);

    canvas_draw_rframe(canvas, 12, 16, 104, 42, 4);

    const int cx = 36;
    const int cy = 35;
    const uint8_t head = app->anim_frame % 8;

    for(int i = 0; i < 8; i++) {
        int dist = (head - i + 8) % 8;
        int px = cx + spinner_dx[i];
        int py = cy + spinner_dy[i];
        if(dist == 0) {
            canvas_draw_disc(canvas, px, py, 2);
        } else if(dist == 1 || dist == 2) {
            canvas_draw_box(canvas, px - 1, py - 1, 3, 3);
        } else if(dist == 3 || dist == 4) {
            canvas_draw_box(canvas, px, py, 2, 2);
        } else {
            canvas_draw_dot(canvas, px, py);
        }
    }

    if((app->anim_frame / 2) % 2 == 0) {
        canvas_draw_dot(canvas, cx, cy);
    }

    const char* texts[4] = {"Думаю", "Думаю.", "Думаю..", "Думаю..."};
    draw_str_ru(canvas, 56, 31, texts[(app->anim_frame / 2) % 4]);

    const int bar_x = 22;
    const int bar_y = 50;
    const int bar_w = 84;
    canvas_draw_frame(canvas, bar_x, bar_y, bar_w, 4);
    int pos = (app->anim_frame * 7) % (bar_w - 18);
    canvas_draw_box(canvas, bar_x + 1 + pos, bar_y + 1, 16, 2);
}

static void draw_answer_view(Canvas* canvas, FliperAiApp* app) {
    canvas_set_color(canvas, ColorBlack);
    canvas_draw_box(canvas, 0, 0, 128, 11);
    canvas_set_color(canvas, ColorWhite);

    const char* header = "FliperAi [LOCAL]";
    if(app->router.last_source == AiProviderSourcePhone) {
        header = "FliperAi [PHONE]";
    } else if(app->router.last_source == AiProviderSourceLocal && app->loaded_from_sd) {
        header = "FliperAi [SD]";
    } else if(app->router.last_source == AiProviderSourceNone) {
        header = "FliperAi [OFFLINE]";
    }
    draw_str_ru(canvas, 2, 2, header);
    canvas_set_color(canvas, ColorBlack);

    int visible = 4;
    for(int i = 0; i < visible; i++) {
        int idx = app->scroll_line + i;
        if(idx >= app->answer_line_count) break;
        draw_str_ru(canvas, 1, 14 + i * 10, app->answer_lines[idx]);
    }

    canvas_draw_line(canvas, 0, 54, 128, 54);
    draw_str_ru(canvas, 2, 56, "OK:новый  ^v:скролл");
}

static void render_callback(Canvas* canvas, void* ctx) {
    FliperAiApp* app = ctx;
    if(furi_mutex_acquire(app->mutex, 100) != FuriStatusOk) return;
    canvas_clear(canvas);
    if(app->mode == ViewModeInput) {
        draw_input_view(canvas, app);
    } else if(app->mode == ViewModeThinking) {
        draw_thinking_view(canvas, app);
    } else {
        draw_answer_view(canvas, app);
    }
    furi_mutex_release(app->mutex);
}

static void input_callback(InputEvent* event, void* ctx) {
    FliperAiApp* app = ctx;
    furi_message_queue_put(app->event_queue, event, FuriWaitForever);
}

static void handle_input_event(FliperAiApp* app, InputEvent* ev) {
    if(ev->type != InputTypeShort && ev->type != InputTypeRepeat && ev->type != InputTypeLong) {
        return;
    }

    if(app->mode == ViewModeThinking) {
        if(ev->type == InputTypeLong && ev->key == InputKeyBack) {
            app->running = false;
        }
        return;
    }

    if(app->mode == ViewModeAnswer) {
        if(ev->type == InputTypeShort || ev->type == InputTypeRepeat) {
            if(ev->key == InputKeyUp && app->scroll_line > 0) {
                app->scroll_line--;
            } else if(ev->key == InputKeyDown && app->scroll_line + 4 < app->answer_line_count) {
                app->scroll_line++;
            } else if(ev->key == InputKeyOk) {
                app->query[0] = '\0';
                app->mode = ViewModeInput;
            } else if(ev->key == InputKeyBack) {
                app->mode = ViewModeInput;
            }
        }
        return;
    }

    // ViewModeInput: long Left cycles AUTO -> LOC -> CLD
    if(ev->type == InputTypeLong && ev->key == InputKeyLeft) {
        cycle_ai_mode(app);
        return;
    }

    if(ev->type == InputTypeLong && ev->key == InputKeyOk) {
        start_thinking(app);
        return;
    }

    if(ev->type == InputTypeLong && ev->key == InputKeyBack) {
        app->running = false;
        return;
    }

    if(ev->key == InputKeyBack && ev->type == InputTypeShort) {
        if(app->query[0] != '\0') {
            query_backspace_utf8(app);
        } else {
            app->running = false;
        }
        return;
    }

    if(ev->key == InputKeyUp) {
        app->cursor_row = (app->cursor_row + KB_ROWS - 1) % KB_ROWS;
        if(app->cursor_row == 3 && app->cursor_col > 3) app->cursor_col = 3;
    } else if(ev->key == InputKeyDown) {
        app->cursor_row = (app->cursor_row + 1) % KB_ROWS;
        if(app->cursor_row == 3 && app->cursor_col > 3) app->cursor_col = 3;
    } else if(ev->key == InputKeyLeft) {
        int maxc = (app->cursor_row == 3) ? 4 : KB_COLS;
        app->cursor_col = (app->cursor_col + maxc - 1) % maxc;
    } else if(ev->key == InputKeyRight) {
        int maxc = (app->cursor_row == 3) ? 4 : KB_COLS;
        app->cursor_col = (app->cursor_col + 1) % maxc;
    } else if(ev->key == InputKeyOk && ev->type == InputTypeShort) {
        if(app->cursor_row < 3) {
            const char* ch = app->lang_ru ? kb_ru[app->cursor_row][app->cursor_col] :
                                            kb_en[app->cursor_row][app->cursor_col];
            query_append_str(app, ch);
        } else {
            switch(app->cursor_col) {
            case 0: // ПРОБ
                query_append_str(app, " ");
                break;
            case 1: // DEL
                query_backspace_utf8(app);
                break;
            case 2: // EN/RU
                app->lang_ru = !app->lang_ru;
                break;
            case 3: // OK
                start_thinking(app);
                break;
            }
        }
    }
}

int32_t fliper_ai_app(void* p) {
    UNUSED(p);
    FliperAiApp* app = malloc(sizeof(FliperAiApp));
    if(!app) return 0;
    memset(app, 0, sizeof(FliperAiApp));
    app->running = true;
    app->lang_ru = true;
    app->mode = ViewModeInput;

    AiProvider local_provider = {
        .request = local_ai_request,
        .context = app,
    };
    AiProvider phone_provider = {
        .request = phone_ai_request,
        .context = app,
    };
    ai_provider_router_init(&app->router, local_provider, phone_provider);

    app->mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    if(!app->mutex) {
        free(app);
        return 0;
    }
    app->event_queue = furi_message_queue_alloc(8, sizeof(InputEvent));
    if(!app->event_queue) {
        furi_mutex_free(app->mutex);
        free(app);
        return 0;
    }

    app->view_port = view_port_alloc();
    if(!app->view_port) {
        furi_message_queue_free(app->event_queue);
        furi_mutex_free(app->mutex);
        free(app);
        return 0;
    }
    view_port_draw_callback_set(app->view_port, render_callback, app);
    view_port_input_callback_set(app->view_port, input_callback, app);

    app->gui = furi_record_open(RECORD_GUI);
    gui_add_view_port(app->gui, app->view_port, GuiLayerFullscreen);

    InputEvent event;
    while(app->running) {
        uint32_t timeout = (app->mode == ViewModeThinking) ? THINK_FRAME_MS : 100;
        if(furi_message_queue_get(app->event_queue, &event, timeout) == FuriStatusOk) {
            furi_mutex_acquire(app->mutex, FuriWaitForever);
            handle_input_event(app, &event);
            furi_mutex_release(app->mutex);
            view_port_update(app->view_port);
        } else if(app->mode == ViewModeThinking) {
            furi_mutex_acquire(app->mutex, FuriWaitForever);
            app->anim_frame++;
            uint32_t elapsed = furi_get_tick() - app->think_start_tick;
            if(app->worker_done && elapsed >= furi_ms_to_ticks(THINK_MIN_MS)) {
                stop_worker_if_running(app);
                app->mode = ViewModeAnswer;
            }
            furi_mutex_release(app->mutex);
            view_port_update(app->view_port);
        }
    }

    stop_worker_if_running(app);
    gui_remove_view_port(app->gui, app->view_port);
    view_port_free(app->view_port);
    furi_record_close(RECORD_GUI);
    furi_message_queue_free(app->event_queue);
    furi_mutex_free(app->mutex);
    free(app);
    return 0;
}
