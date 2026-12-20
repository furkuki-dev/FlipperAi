#include <furi.h>
#include <gui/gui.h>
#include <gui/view_port.h>
#include <input/input.h>
#include <storage/storage.h>
#include <string.h>
#include <stdlib.h>

#include "font_ru.h"
#include "fliper_ai_engine.h"

#define QUERY_BUF_SIZE  160
#define ANSWER_BUF_SIZE 256
#define LINE_BUF_SIZE   256
#define MAX_ANSWER_LINES 16
#define CHARS_PER_LINE  21 // 128px / 6px per char

#define KB_ROWS 4
#define KB_COLS 11

typedef enum {
    ViewModeInput = 0,
    ViewModeAnswer = 1,
} ViewMode;

typedef struct {
    Gui* gui;
    ViewPort* view_port;
    FuriMessageQueue* event_queue;
    FuriMutex* mutex;

    ViewMode mode;
    bool running;
    bool lang_ru; // true = RU, false = EN

    int cursor_row;
    int cursor_col;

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

// Read one line from an open Flipper Storage File.
static bool storage_read_line(File* file, char* buf, size_t max_len) {
    size_t pos = 0;
    char ch = 0;
    while(pos < max_len - 1) {
        uint16_t read = storage_file_read(file, &ch, 1);
        if(read == 0) {
            if(pos == 0) return false;
            break;
        }
        if(ch == '\r') continue;
        if(ch == '\n') break;
        buf[pos++] = ch;
    }
    buf[pos] = '\0';
    return true;
}

// Process query: checks SD card kb.tsv first, then built-in fallback KB.
static void fliper_ai_answer_query(FliperAiApp* app) {
    uint32_t qtoks[FLIPER_AI_MAX_TOKENS][FLIPER_AI_MAX_TOKEN_LEN];
    size_t qlens[FLIPER_AI_MAX_TOKENS];
    size_t qcount = ai_tokenize(app->query, qtoks, qlens);

    if(qcount == 0) {
        snprintf(app->answer, ANSWER_BUF_SIZE, "Напечатай вопрос, например: где версия прошивки?");
        wrap_text_lines(app, app->answer);
        return;
    }

    bool greeted = ai_has_greeting(qtoks, qlens, qcount);
    int best_score = 0;
    char best_sd_answer[ANSWER_BUF_SIZE];
    best_sd_answer[0] = '\0';
    app->loaded_from_sd = false;

    // 1. Try SD card knowledge base (/ext/apps_data/fliper_ai/kb.tsv)
    Storage* storage = furi_record_open(RECORD_STORAGE);
    File* file = storage_file_alloc(storage);
    if(storage_file_open(file, FLIPER_AI_KB_PATH, FSAM_READ, FSOM_OPEN_EXISTING)) {
        app->loaded_from_sd = true;
        char line[LINE_BUF_SIZE];
        while(storage_read_line(file, line, sizeof(line))) {
            if(line[0] == '\0' || line[0] == '#') continue;
            char* tab = strchr(line, '\t');
            if(!tab) continue;
            *tab = '\0';
            const char* kws = line;
            const char* ans = tab + 1;
            int s = ai_score_keywords(qtoks, qlens, qcount, kws);
            if(s > best_score) {
                best_score = s;
                strncpy(best_sd_answer, ans, ANSWER_BUF_SIZE - 1);
                best_sd_answer[ANSWER_BUF_SIZE - 1] = '\0';
            }
        }
        storage_file_close(file);
    }
    storage_file_free(file);
    furi_record_close(RECORD_STORAGE);

    // 2. Check built-in fallback KB
    const char* builtin_ans = NULL;
    int builtin_score = ai_query_builtin(qtoks, qlens, qcount, &builtin_ans);

    if(best_score >= builtin_score && best_score > 0 && best_sd_answer[0] != '\0') {
        ai_format_reply(app->answer, ANSWER_BUF_SIZE, greeted, best_sd_answer);
    } else if(builtin_score > 0 && builtin_ans) {
        ai_format_reply(app->answer, ANSWER_BUF_SIZE, greeted, builtin_ans);
    } else if(greeted) {
        snprintf(
            app->answer,
            ANSWER_BUF_SIZE,
            "Привет! Я FliperAi. Спроси про прошивку, Sub-GHz, NFC, RFID, IR, BadUSB или GPIO.");
    } else {
        snprintf(
            app->answer,
            ANSWER_BUF_SIZE,
            "Пока не знаю ответа. Добавь его в /ext/apps_data/fliper_ai/kb.tsv!");
    }

    wrap_text_lines(app, app->answer);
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
    // Walk back over UTF-8 continuation bytes (10xxxxxx)
    while(len > 0 && (((uint8_t)app->query[len - 1] & 0xC0) == 0x80)) {
        len--;
    }
    if(len > 0) len--;
    app->query[len] = '\0';
}

static void draw_input_view(Canvas* canvas, FliperAiApp* app) {
    // Header / input box
    canvas_draw_frame(canvas, 0, 0, 128, 13);

    // Show tail of query so user always sees latest typed Russian characters
    const char* disp = app->query;
    size_t qlen = strlen(disp);
    if(qlen > 0) {
        // Count UTF-8 chars
        int chars = 0;
        const char* p = disp;
        while(*p) {
            utf8_next_cp(&p);
            chars++;
        }
        int skip = chars - 19;
        p = disp;
        while(skip > 0 && *p) {
            utf8_next_cp(&p);
            skip--;
        }
        disp = p;
        draw_str_ru(canvas, 2, 3, disp);
    } else {
        draw_str_ru(canvas, 2, 3, "FliperAi: вопрос...");
    }

    // Draw 3 character rows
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

    // Bottom control row: [ПРОБ] [DEL] [EN/RU] [OK]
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

static void draw_answer_view(Canvas* canvas, FliperAiApp* app) {
    // Title bar
    canvas_set_color(canvas, ColorBlack);
    canvas_draw_box(canvas, 0, 0, 128, 11);
    canvas_set_color(canvas, ColorWhite);
    draw_str_ru(canvas, 2, 2, app->loaded_from_sd ? "FliperAi [SD]" : "FliperAi [ встроен ]");
    canvas_set_color(canvas, ColorBlack);

    // Body text (up to 4 visible lines)
    int visible = 4;
    for(int i = 0; i < visible; i++) {
        int idx = app->scroll_line + i;
        if(idx >= app->answer_line_count) break;
        draw_str_ru(canvas, 1, 14 + i * 10, app->answer_lines[idx]);
    }

    // Bottom hint bar
    canvas_draw_line(canvas, 0, 54, 128, 54);
    draw_str_ru(canvas, 2, 56, "OK:новый  ^v:скролл");
}

static void render_callback(Canvas* canvas, void* ctx) {
    FliperAiApp* app = ctx;
    if(furi_mutex_acquire(app->mutex, 100) != FuriStatusOk) return;
    canvas_clear(canvas);
    if(app->mode == ViewModeInput) {
        draw_input_view(canvas, app);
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

    // ViewModeInput
    if(ev->type == InputTypeLong && ev->key == InputKeyOk) {
        fliper_ai_answer_query(app);
        app->mode = ViewModeAnswer;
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
                fliper_ai_answer_query(app);
                app->mode = ViewModeAnswer;
                break;
            }
        }
    }
}

int32_t fliper_ai_app(void* p) {
    UNUSED(p);
    FliperAiApp* app = malloc(sizeof(FliperAiApp));
    memset(app, 0, sizeof(FliperAiApp));
    app->running = true;
    app->lang_ru = true;
    app->mode = ViewModeInput;
    app->mutex = furi_mutex_alloc(FuriMutexTypeNormal);
    app->event_queue = furi_message_queue_alloc(8, sizeof(InputEvent));

    app->view_port = view_port_alloc();
    view_port_draw_callback_set(app->view_port, render_callback, app);
    view_port_input_callback_set(app->view_port, input_callback, app);

    app->gui = furi_record_open(RECORD_GUI);
    gui_add_view_port(app->gui, app->view_port, GuiLayerFullscreen);

    InputEvent event;
    while(app->running) {
        if(furi_message_queue_get(app->event_queue, &event, 100) == FuriStatusOk) {
            furi_mutex_acquire(app->mutex, FuriWaitForever);
            handle_input_event(app, &event);
            furi_mutex_release(app->mutex);
            view_port_update(app->view_port);
        }
    }

    gui_remove_view_port(app->gui, app->view_port);
    view_port_free(app->view_port);
    furi_record_close(RECORD_GUI);
    furi_message_queue_free(app->event_queue);
    furi_mutex_free(app->mutex);
    free(app);
    return 0;
}
