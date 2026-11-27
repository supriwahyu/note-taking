#include "ui.h"
#include "renderer.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define COL_INK_DARK     RGBA(0, 0, 0, 255)
#define COL_INK_FADED    RGBA(45, 45, 45, 255)
#define COL_INK_RULE     RGBA(135, 50, 38, 95)
#define COL_INK_CRIMSON  RGBA(138, 34, 26, 255)
#define COL_CRIMSON_RIM  RGBA(90, 18, 14, 255)
#define COL_GOLD_BRASS   RGBA(205, 166, 92, 255)
#define COL_GOLD_DIM     RGBA(145, 112, 60, 200)
#define COL_CREAM_TEXT   RGBA(240, 224, 190, 255)
#define COL_HIGHLIGHT    RGBA(112, 76, 38, 36)
#define COL_MODAL_BG     RGBA(18, 11, 6, 180)

typedef struct {
    float x, y, w, h;
} Rect;

static int pt_in_rect(float px, float py, Rect r) {
    return px >= r.x && px <= r.x + r.w && py >= r.y && py <= r.y + r.h;
}

static int str_contains_ci(const char *hay, const char *needle) {
    if (!needle || !needle[0]) return 1;
    if (!hay) return 0;
    size_t nlen = strlen(needle);
    for (size_t i = 0; hay[i]; i++) {
        size_t j = 0;
        while (j < nlen && hay[i + j] &&
               tolower((unsigned char)hay[i + j]) == tolower((unsigned char)needle[j])) {
            j++;
        }
        if (j == nlen) return 1;
    }
    return 0;
}

static void format_timestamp(int64_t ts, char *out, size_t out_sz) {
    time_t t = (time_t)ts;
    struct tm *tm_info = localtime(&t);
    if (tm_info) {
        strftime(out, out_sz, "%b %d, %H:%M", tm_info);
    } else {
        snprintf(out, out_sz, "Unknown");
    }
}

static void ensure_body_cap(AppUI *ui, size_t needed) {
    if (needed <= ui->edit_body_cap) return;
    size_t cap = ui->edit_body_cap ? ui->edit_body_cap : 512;
    while (cap < needed) cap *= 2;
    char *nb = (char *)realloc(ui->edit_body, cap);
    if (!nb) return;
    ui->edit_body = nb;
    ui->edit_body_cap = cap;
}

static void load_note_into_editor(AppUI *ui, const Note *n) {
    ui->active_note_id = n->id;
    snprintf(ui->edit_title, sizeof(ui->edit_title), "%s", n->title);
    ui->edit_title_len = strlen(ui->edit_title);
    ui->title_cursor = ui->edit_title_len;

    size_t blen = n->body ? n->body_len : 0;
    ensure_body_cap(ui, blen + 1);
    if (blen > 0) memcpy(ui->edit_body, n->body, blen);
    ui->edit_body[blen] = '\0';
    ui->edit_body_len = blen;
    ui->body_cursor = blen;
    ui->edit_pinned = n->pinned;
    ui->editor_scroll = 0.0f;
    ui->dirty = 0;
    ui->confirm_delete = 0;
}

static void open_note_view(AppUI *ui, uint64_t note_id) {
    Note *n = notes_store_find(ui->store, note_id);
    if (!n) return;
    load_note_into_editor(ui, n);
    ui->view = UI_VIEW_EDITOR;
    ui->focus = UI_FOCUS_BODY;
    ui->page_anim = 1.0f;
    ui->page_anim_dir = 1;
}

void ui_flush_save(AppUI *ui) {
    if (ui->view == UI_VIEW_EDITOR && ui->dirty && ui->active_note_id != 0) {
        const char *title = ui->edit_title[0] ? ui->edit_title : "Untitled Entry";
        notes_store_update(ui->store, ui->active_note_id, title, ui->edit_body, ui->edit_pinned);
        ui->dirty = 0;
        ui->last_save_time = ui->time_sec;
        ui->status_flash_time = ui->time_sec;
    }
}

static void return_to_index(AppUI *ui) {
    ui_flush_save(ui);
    ui->view = UI_VIEW_INDEX;
    ui->focus = UI_FOCUS_NONE;
    ui->confirm_delete = 0;
    ui->page_anim = 1.0f;
    ui->page_anim_dir = -1;
    if (ui->host.show_keyboard) ui->host.show_keyboard(ui->host.userdata, 0);
}

static void compute_scale(AppUI *ui) {
    float min_dim = (float)(ui->width < ui->height ? ui->width : ui->height);
    float s = min_dim / 440.0f;
    if (s < 0.85f) s = 0.85f;
    if (s > 2.4f) s = 2.4f;
    ui->scale = s;
}

void ui_init(AppUI *ui, NoteStore *store, PlatformHost host, int width, int height) {
    memset(ui, 0, sizeof(*ui));
    ui->store = store;
    ui->host = host;
    ui->width = width > 0 ? width : 800;
    ui->height = height > 0 ? height : 1000;
    ui->view = UI_VIEW_INDEX;
    ui->focus = UI_FOCUS_NONE;
    ensure_body_cap(ui, 512);
    if (ui->edit_body) ui->edit_body[0] = '\0';
    compute_scale(ui);
}

void ui_free(AppUI *ui) {
    ui_flush_save(ui);
    free(ui->edit_body);
    ui->edit_body = NULL;
}

static void clamp_index_scroll(AppUI *ui);
static void clamp_editor_scroll(AppUI *ui);

void ui_resize(AppUI *ui, int width, int height) {
    ui->width = width > 0 ? width : 1;
    ui->height = height > 0 ? height : 1;
    compute_scale(ui);
    clamp_index_scroll(ui);
    clamp_editor_scroll(ui);
}

void ui_set_insets(AppUI *ui, float top, float bottom) {
    ui->inset_top = top > 0.0f ? top : 0.0f;
    ui->inset_bottom = bottom > 0.0f ? bottom : 0.0f;
    clamp_index_scroll(ui);
    clamp_editor_scroll(ui);
}

/* Word-wrapping layout helper */
typedef struct {
    size_t start;
    size_t len;
} WrappedLine;

static int wrap_text(const char *text, size_t text_len, float max_w, float text_scale,
                     WrappedLine *out_lines, int max_lines) {
    if (!text) return 0;
    int count = 0;
    size_t i = 0;

    while (i <= text_len && count < max_lines) {
        size_t line_start = i;
        size_t last_space = (size_t)-1;
        float w = 0.0f;

        while (i < text_len) {
            char c = text[i];
            if (c == '\n') break;
            float cw = renderer_measure_text_n(&c, 1, text_scale);
            if (w + cw > max_w && i > line_start) {
                if (last_space != (size_t)-1 && last_space > line_start) {
                    i = last_space + 1;
                    out_lines[count++] = (WrappedLine){line_start, last_space - line_start};
                    goto next_line;
                } else {
                    out_lines[count++] = (WrappedLine){line_start, i - line_start};
                    goto next_line;
                }
            }
            if (c == ' ') last_space = i;
            w += cw;
            i++;
        }

        out_lines[count++] = (WrappedLine){line_start, i - line_start};
        if (i < text_len && text[i] == '\n') {
            i++;
            /* If trailing newline at end of text, emit one more empty line */
            if (i == text_len && count < max_lines) {
                out_lines[count++] = (WrappedLine){text_len, 0};
                break;
            }
        } else {
            break;
        }
    next_line:;
    }

    if (count == 0 && max_lines > 0) {
        out_lines[0] = (WrappedLine){0, 0};
        count = 1;
    }
    return count;
}

/* Layout rectangles */
static Rect get_page_rect(const AppUI *ui) {
    return (Rect){0.0f, 0.0f, (float)ui->width, (float)ui->height};
}

static void get_editor_buttons(const AppUI *ui, Rect *back_btn, Rect *pin_btn,
                               Rect *kb_btn, Rect *del_btn) {
    float s = ui->scale;
    float y = ui->inset_top + 12.0f * s;
    float h = 32.0f * s;
    float gap = 8.0f * s;
    *back_btn = (Rect){16.0f * s, y, 88.0f * s, h};
    *del_btn  = (Rect){(float)ui->width - 16.0f * s - 64.0f * s, y, 64.0f * s, h};
    *kb_btn   = (Rect){del_btn->x - gap - 64.0f * s, y, 64.0f * s, h};
    *pin_btn  = (Rect){kb_btn->x - gap - 74.0f * s, y, 74.0f * s, h};
}

static Rect get_search_rect(const AppUI *ui) {
    Rect page = get_page_rect(ui);
    float m = 20.0f * ui->scale;
    return (Rect){page.x + m, page.y + ui->inset_top + 52.0f * ui->scale,
                  page.w - 2.0f * m, 34.0f * ui->scale};
}

static float get_index_row_h(const AppUI *ui) {
    return 72.0f * ui->scale;
}

static void clamp_index_scroll(AppUI *ui) {
    Rect page = get_page_rect(ui);
    Rect search = get_search_rect(ui);
    float list_y0 = search.y + search.h + 10.0f * ui->scale;
    float list_h = (page.y + page.h - ui->inset_bottom - 10.0f * ui->scale) - list_y0;
    if (list_h < 0.0f) list_h = 0.0f;

    int total_rows = 1; /* "+ New Chronicle" row */
    for (size_t i = 0; i < ui->store->count; i++) {
        const Note *n = &ui->store->items[i];
        if (str_contains_ci(n->title, ui->search_buf) ||
            str_contains_ci(n->body, ui->search_buf)) {
            total_rows++;
        }
    }
    float content_h = (float)total_rows * get_index_row_h(ui);
    float max_scroll = content_h - list_h;
    if (max_scroll < 0.0f) max_scroll = 0.0f;
    if (ui->index_scroll < 0.0f) ui->index_scroll = 0.0f;
    if (ui->index_scroll > max_scroll) ui->index_scroll = max_scroll;
}

static void clamp_editor_scroll(AppUI *ui) {
    float s = ui->scale;
    Rect page = get_page_rect(ui);
    float margin_x = page.x + 24.0f * s;
    float title_y = page.y + ui->inset_top + 54.0f * s;
    float body_y0 = title_y + 54.0f * s;
    float body_h = (page.y + page.h - ui->inset_bottom - 26.0f * s) - body_y0;
    if (body_h < 0.0f) body_h = 0.0f;
    float max_w = (page.x + page.w - 18.0f * s) - margin_x;
    float text_scale = 0.72f * s;
    float line_h = renderer_line_height(text_scale);

    WrappedLine lines[1024];
    int nlines = wrap_text(ui->edit_body, ui->edit_body_len, max_w, text_scale, lines, 1024);
    float content_h = (float)nlines * line_h;
    float max_scroll = content_h - body_h;
    if (max_scroll < 0.0f) max_scroll = 0.0f;
    if (ui->editor_scroll < 0.0f) ui->editor_scroll = 0.0f;
    if (ui->editor_scroll > max_scroll) ui->editor_scroll = max_scroll;
}

static void draw_text_ellipsized_n(float x, float y, float scale, const char *text,
                                   size_t len, float max_w, uint32_t color, int force_ellipsis) {
    if (!text) return;
    float full_w = renderer_measure_text_n(text, len, scale);
    if (!force_ellipsis && full_w <= max_w) {
        renderer_draw_text_n(x, y, scale, text, len, color);
        return;
    }
    float ell_w = renderer_measure_text("...", scale);
    if (max_w <= ell_w) return;
    size_t fit = len;
    while (fit > 0 && renderer_measure_text_n(text, fit, scale) + ell_w > max_w) {
        fit--;
    }
    char buf[256];
    if (fit > sizeof(buf) - 4) fit = sizeof(buf) - 4;
    if (fit > 0) memcpy(buf, text, fit);
    memcpy(buf + fit, "...", 4);
    renderer_draw_text(x, y, scale, buf, color);
}

static void insert_bytes(char *buf, size_t *len, size_t cap, size_t *cursor,
                         const char *ins, size_t ins_len) {
    if (*len + ins_len >= cap) return;
    memmove(buf + *cursor + ins_len, buf + *cursor, *len - *cursor + 1);
    memcpy(buf + *cursor, ins, ins_len);
    *len += ins_len;
    *cursor += ins_len;
}

static void delete_before_cursor(char *buf, size_t *len, size_t *cursor) {
    if (*cursor == 0 || *len == 0) return;
    /* Handle UTF-8 continuation bytes */
    size_t del_start = *cursor - 1;
    while (del_start > 0 && ((unsigned char)buf[del_start] & 0xC0) == 0x80) {
        del_start--;
    }
    size_t del_len = *cursor - del_start;
    memmove(buf + del_start, buf + *cursor, *len - *cursor + 1);
    *len -= del_len;
    *cursor = del_start;
}

static void handle_text_edit_event(AppUI *ui, const PlatformEvent *ev) {
    if (ui->focus == UI_FOCUS_SEARCH) {
        if (ev->type == PLAT_EVENT_TEXT_INPUT) {
            for (const char *p = ev->text; *p; p++) {
                if ((unsigned char)*p >= 32 && ui->search_len + 1 < sizeof(ui->search_buf)) {
                    ui->search_buf[ui->search_len++] = *p;
                    ui->search_buf[ui->search_len] = '\0';
                }
            }
            ui->index_scroll = 0.0f;
        } else if (ev->type == PLAT_EVENT_KEY_BACKSPACE && ui->search_len > 0) {
            ui->search_buf[--ui->search_len] = '\0';
            ui->index_scroll = 0.0f;
        } else if (ev->type == PLAT_EVENT_KEY_ENTER) {
            ui->focus = UI_FOCUS_NONE;
            if (ui->host.show_keyboard) ui->host.show_keyboard(ui->host.userdata, 0);
        }
        return;
    }

    if (ui->view != UI_VIEW_EDITOR) return;

    if (ui->focus == UI_FOCUS_TITLE) {
        if (ev->type == PLAT_EVENT_TEXT_INPUT) {
            for (const char *p = ev->text; *p; p++) {
                if ((unsigned char)*p >= 32) {
                    insert_bytes(ui->edit_title, &ui->edit_title_len, sizeof(ui->edit_title),
                                 &ui->title_cursor, p, 1);
                    ui->dirty = 1;
                }
            }
        } else if (ev->type == PLAT_EVENT_KEY_BACKSPACE) {
            if (ui->title_cursor > 0) {
                delete_before_cursor(ui->edit_title, &ui->edit_title_len, &ui->title_cursor);
                ui->dirty = 1;
            }
        } else if (ev->type == PLAT_EVENT_KEY_ENTER) {
            ui->focus = UI_FOCUS_BODY;
        } else if (ev->type == PLAT_EVENT_KEY_LEFT && ui->title_cursor > 0) {
            ui->title_cursor--;
        } else if (ev->type == PLAT_EVENT_KEY_RIGHT && ui->title_cursor < ui->edit_title_len) {
            ui->title_cursor++;
        } else if (ev->type == PLAT_EVENT_KEY_HOME) {
            ui->title_cursor = 0;
        } else if (ev->type == PLAT_EVENT_KEY_END) {
            ui->title_cursor = ui->edit_title_len;
        }
        return;
    }

    if (ui->focus == UI_FOCUS_BODY) {
        if (ev->type == PLAT_EVENT_TEXT_INPUT) {
            size_t ilen = strlen(ev->text);
            ensure_body_cap(ui, ui->edit_body_len + ilen + 16);
            insert_bytes(ui->edit_body, &ui->edit_body_len, ui->edit_body_cap,
                         &ui->body_cursor, ev->text, ilen);
            ui->dirty = 1;
        } else if (ev->type == PLAT_EVENT_KEY_BACKSPACE) {
            if (ui->body_cursor > 0) {
                delete_before_cursor(ui->edit_body, &ui->edit_body_len, &ui->body_cursor);
                ui->dirty = 1;
            }
        } else if (ev->type == PLAT_EVENT_KEY_ENTER) {
            ensure_body_cap(ui, ui->edit_body_len + 16);
            insert_bytes(ui->edit_body, &ui->edit_body_len, ui->edit_body_cap,
                         &ui->body_cursor, "\n", 1);
            ui->dirty = 1;
        } else if (ev->type == PLAT_EVENT_KEY_LEFT && ui->body_cursor > 0) {
            ui->body_cursor--;
        } else if (ev->type == PLAT_EVENT_KEY_RIGHT && ui->body_cursor < ui->edit_body_len) {
            ui->body_cursor++;
        } else if (ev->type == PLAT_EVENT_KEY_HOME) {
            while (ui->body_cursor > 0 && ui->edit_body[ui->body_cursor - 1] != '\n') {
                ui->body_cursor--;
            }
        } else if (ev->type == PLAT_EVENT_KEY_END) {
            while (ui->body_cursor < ui->edit_body_len && ui->edit_body[ui->body_cursor] != '\n') {
                ui->body_cursor++;
            }
        }
    }
}

static void handle_index_tap(AppUI *ui, float x, float y) {
    Rect search = get_search_rect(ui);
    if (pt_in_rect(x, y, search)) {
        /* Clear button on right side of search */
        if (ui->search_len > 0 && x > search.x + search.w - 42.0f * ui->scale) {
            ui->search_buf[0] = '\0';
            ui->search_len = 0;
            ui->index_scroll = 0.0f;
        } else {
            ui->focus = UI_FOCUS_SEARCH;
            if (ui->host.show_keyboard) ui->host.show_keyboard(ui->host.userdata, 1);
        }
        return;
    }

    if (ui->focus == UI_FOCUS_SEARCH && ui->host.show_keyboard) {
        ui->host.show_keyboard(ui->host.userdata, 0);
    }
    ui->focus = UI_FOCUS_NONE;

    Rect page = get_page_rect(ui);
    float list_y0 = search.y + search.h + 10.0f * ui->scale;
    float row_h = get_index_row_h(ui);
    if (y < list_y0 || y > page.y + page.h - ui->inset_bottom) return;

    float rel_y = y - list_y0 + ui->index_scroll;
    int target_vis_idx = (int)(rel_y / row_h);
    if (target_vis_idx < 0) return;

    if (target_vis_idx == 0) {
        Note *n = notes_store_create(ui->store, "New Chronicle", "");
        if (n) {
            open_note_view(ui, n->id);
            ui->focus = UI_FOCUS_TITLE;
            ui->title_cursor = ui->edit_title_len;
            if (ui->host.show_keyboard) ui->host.show_keyboard(ui->host.userdata, 1);
        }
        return;
    }

    int vis_idx = 1;
    for (size_t i = 0; i < ui->store->count; i++) {
        Note *n = &ui->store->items[i];
        if (!str_contains_ci(n->title, ui->search_buf) &&
            !str_contains_ci(n->body, ui->search_buf)) {
            continue;
        }
        if (vis_idx == target_vis_idx) {
            /* Tapping the diamond on the left toggles pin */
            if (x < page.x + 48.0f * ui->scale) {
                notes_store_update(ui->store, n->id, NULL, NULL, !n->pinned);
            } else {
                open_note_view(ui, n->id);
            }
            return;
        }
        vis_idx++;
    }
}

static void handle_editor_tap(AppUI *ui, float x, float y) {
    float s = ui->scale;
    if (ui->confirm_delete) {
        float mw = 280.0f * s;
        float mh = 140.0f * s;
        float mx = ((float)ui->width - mw) * 0.5f;
        float my = ((float)ui->height - mh) * 0.5f;
        Rect burn_btn = {mx + 20.0f * s, my + mh - 48.0f * s, 108.0f * s, 34.0f * s};
        Rect keep_btn = {mx + mw - 128.0f * s, my + mh - 48.0f * s, 108.0f * s, 34.0f * s};
        if (pt_in_rect(x, y, burn_btn)) {
            uint64_t id = ui->active_note_id;
            ui->dirty = 0;
            ui->active_note_id = 0;
            notes_store_delete(ui->store, id);
            ui->confirm_delete = 0;
            ui->view = UI_VIEW_INDEX;
            ui->focus = UI_FOCUS_NONE;
            if (ui->host.show_keyboard) ui->host.show_keyboard(ui->host.userdata, 0);
        } else if (pt_in_rect(x, y, keep_btn) || !pt_in_rect(x, y, (Rect){mx, my, mw, mh})) {
            ui->confirm_delete = 0;
        }
        return;
    }

    Rect back_btn, pin_btn, kb_btn, del_btn;
    get_editor_buttons(ui, &back_btn, &pin_btn, &kb_btn, &del_btn);
    if (y <= back_btn.y + back_btn.h + 6.0f * s) {
        if (pt_in_rect(x, y, back_btn)) {
            return_to_index(ui);
        } else if (pt_in_rect(x, y, del_btn)) {
            ui->confirm_delete = 1;
        } else if (pt_in_rect(x, y, kb_btn)) {
            if (ui->focus == UI_FOCUS_NONE) ui->focus = UI_FOCUS_BODY;
            if (ui->host.show_keyboard) ui->host.show_keyboard(ui->host.userdata, 1);
        } else if (pt_in_rect(x, y, pin_btn)) {
            ui->edit_pinned = !ui->edit_pinned;
            ui->dirty = 1;
            ui_flush_save(ui);
        }
        return;
    }

    Rect page = get_page_rect(ui);
    float margin_x = page.x + 24.0f * s;
    float title_y = page.y + ui->inset_top + 54.0f * s;
    float title_h = 36.0f * s;
    if (y >= title_y && y <= title_y + title_h + 10.0f * s) {
        ui->focus = UI_FOCUS_TITLE;
        ui->title_cursor = ui->edit_title_len;
        if (ui->host.show_keyboard) ui->host.show_keyboard(ui->host.userdata, 1);
        return;
    }

    /* Body tap: place cursor at tapped line/column */
    float body_y0 = title_y + 54.0f * s;
    if (y >= body_y0) {
        ui->focus = UI_FOCUS_BODY;
        float text_scale = 0.72f * s;
        float line_h = renderer_line_height(text_scale);
        float max_w = (page.x + page.w - 18.0f * s) - margin_x;

        WrappedLine lines[1024];
        int nlines = wrap_text(ui->edit_body, ui->edit_body_len, max_w, text_scale, lines, 1024);
        if (nlines <= 0) return;
        int clicked_line = (int)((y - body_y0 + ui->editor_scroll) / line_h);
        if (clicked_line < 0) clicked_line = 0;
        if (clicked_line >= nlines) clicked_line = nlines - 1;

        WrappedLine wl = lines[clicked_line];
        float rel_x = x - margin_x;
        size_t best_col = 0;
        float best_dist = 1e9f;
        for (size_t c = 0; c <= wl.len; c++) {
            float w = renderer_measure_text_n(ui->edit_body + wl.start, c, text_scale);
            float d = fabsf(w - rel_x);
            if (d < best_dist) {
                best_dist = d;
                best_col = c;
            }
        }
        ui->body_cursor = wl.start + best_col;
        if (ui->host.show_keyboard) ui->host.show_keyboard(ui->host.userdata, 1);
    }
}

void ui_handle_event(AppUI *ui, const PlatformEvent *ev) {
    if (!ev) return;
    switch (ev->type) {
    case PLAT_EVENT_POINTER_DOWN:
        ui->pointer_down = 1;
        ui->down_x = ui->last_x = ev->x;
        ui->down_y = ui->last_y = ev->y;
        ui->dragged = 0;
        break;
    case PLAT_EVENT_POINTER_MOVE:
        if (ui->pointer_down) {
            float dx = ev->x - ui->down_x;
            float dy = ev->y - ui->down_y;
            if (dx * dx + dy * dy > 100.0f) {
                ui->dragged = 1;
            }
            if (ui->dragged) {
                float step_y = ev->y - ui->last_y;
                if (ui->view == UI_VIEW_INDEX) {
                    ui->index_scroll -= step_y;
                    clamp_index_scroll(ui);
                } else {
                    ui->editor_scroll -= step_y;
                    clamp_editor_scroll(ui);
                }
            }
            ui->last_x = ev->x;
            ui->last_y = ev->y;
        }
        break;
    case PLAT_EVENT_POINTER_UP:
        if (ui->pointer_down && !ui->dragged) {
            if (ui->view == UI_VIEW_INDEX) {
                handle_index_tap(ui, ev->x, ev->y);
            } else {
                handle_editor_tap(ui, ev->x, ev->y);
            }
        }
        ui->pointer_down = 0;
        ui->dragged = 0;
        break;
    case PLAT_EVENT_SCROLL:
        if (ui->view == UI_VIEW_INDEX) {
            ui->index_scroll -= ev->dy * 32.0f * ui->scale;
            clamp_index_scroll(ui);
        } else {
            ui->editor_scroll -= ev->dy * 32.0f * ui->scale;
            clamp_editor_scroll(ui);
        }
        break;
    case PLAT_EVENT_BACK_BUTTON:
        if (ui->confirm_delete) {
            ui->confirm_delete = 0;
        } else if (ui->view == UI_VIEW_EDITOR) {
            return_to_index(ui);
        } else if (ui->host.request_quit) {
            ui->host.request_quit(ui->host.userdata);
        }
        break;
    case PLAT_EVENT_TEXT_INPUT:
    case PLAT_EVENT_KEY_BACKSPACE:
    case PLAT_EVENT_KEY_ENTER:
    case PLAT_EVENT_KEY_LEFT:
    case PLAT_EVENT_KEY_RIGHT:
    case PLAT_EVENT_KEY_UP:
    case PLAT_EVENT_KEY_DOWN:
    case PLAT_EVENT_KEY_HOME:
    case PLAT_EVENT_KEY_END:
        handle_text_edit_event(ui, ev);
        break;
    default:
        break;
    }
}

void ui_update(AppUI *ui, float dt_sec, double time_sec) {
    ui->time_sec = time_sec;
    if (ui->page_anim > 0.0f) {
        ui->page_anim -= dt_sec * 4.5f;
        if (ui->page_anim < 0.0f) ui->page_anim = 0.0f;
    }
    /* Auto-save dirty notes every 1.5s */
    if (ui->view == UI_VIEW_EDITOR && ui->dirty &&
        (time_sec - ui->last_save_time) > 1.5) {
        ui_flush_save(ui);
    }
}

static void render_index_view(AppUI *ui, float anim_offset_x) {
    float s = ui->scale;
    Rect page = get_page_rect(ui);
    page.x += anim_offset_x;
    renderer_draw_parchment(page.x, page.y, page.w, page.h, 0.0f, 0.0f, 0);

    float title_scale = 0.95f * s;
    const char *hdr_title = "CHRONICLES";
    float tw = renderer_measure_text(hdr_title, title_scale);
    float tx = page.x + (page.w - tw) * 0.5f;
    float ty = page.y + ui->inset_top + 14.0f * s;
    float mid_y = ty + renderer_line_height(title_scale) * 0.48f;
    renderer_draw_diamond(tx - 16.0f * s, mid_y, 4.5f * s, COL_INK_CRIMSON);
    renderer_draw_text(tx, ty, title_scale, hdr_title, COL_INK_DARK);
    renderer_draw_diamond(tx + tw + 16.0f * s, mid_y, 4.5f * s, COL_INK_CRIMSON);

    Rect search = get_search_rect(ui);
    search.x += anim_offset_x;
    float search_r = search.h * 0.5f;
    renderer_draw_rounded_rect(search.x, search.y, search.w, search.h, search_r, COL_HIGHLIGHT);
    renderer_draw_rounded_rect_outline(search.x, search.y, search.w, search.h, search_r,
                                       ui->focus == UI_FOCUS_SEARCH ? 1.8f * s : 1.0f * s,
                                       ui->focus == UI_FOCUS_SEARCH ? COL_INK_DARK : COL_INK_FADED);

    float st_scale = 0.68f * s;
    float st_lh = renderer_line_height(st_scale);
    float st_y = search.y + (search.h - st_lh) * 0.5f;
    float text_x = search.x + 16.0f * s;
    if (ui->search_len > 0) {
        float clear_w = 34.0f * s;
        float search_max_w = search.w - 16.0f * s - clear_w;
        draw_text_ellipsized_n(text_x, st_y, st_scale, ui->search_buf, ui->search_len,
                               search_max_w, COL_INK_DARK, 0);
        renderer_draw_text(search.x + search.w - 24.0f * s, st_y, st_scale, "x", COL_INK_CRIMSON);
    } else if (ui->focus != UI_FOCUS_SEARCH) {
        renderer_draw_text(text_x, st_y, st_scale, "Search chronicles...", COL_INK_FADED);
    }

    int blink = ((int)(ui->time_sec * 2.0)) % 2 == 0;
    if (ui->focus == UI_FOCUS_SEARCH && blink) {
        float cw = renderer_measure_text_n(ui->search_buf, ui->search_len, st_scale);
        float max_cx = search.x + search.w - 36.0f * s;
        float cx = text_x + cw;
        if (cx > max_cx) cx = max_cx;
        renderer_draw_rect(cx, st_y + 2.0f * s, 2.0f * s, st_lh - 4.0f * s, COL_INK_CRIMSON);
    }

    float list_y0 = search.y + search.h + 10.0f * s;
    float list_h = (page.y + page.h - ui->inset_bottom - 10.0f * s) - list_y0;
    renderer_push_clip(page.x + 2.0f * s, list_y0, page.w - 4.0f * s, list_h);

    float row_h = get_index_row_h(ui);

    /* First row in list: Add new chronicle */
    float add_ry = list_y0 - ui->index_scroll;
    if (add_ry + row_h >= list_y0 && add_ry <= list_y0 + list_h) {
        renderer_draw_text(page.x + 20.0f * s, add_ry + 4.0f * s, 0.92f * s, "+", COL_INK_DARK);
        renderer_draw_text(page.x + 44.0f * s, add_ry + 8.0f * s, 0.78f * s, "New Chronicle", COL_INK_DARK);
        renderer_draw_text(page.x + 44.0f * s, add_ry + 30.0f * s, 0.56f * s,
                           "Tap to inscribe a new entry", COL_INK_FADED);
        renderer_draw_rect(page.x + 16.0f * s, add_ry + row_h - 1.0f * s,
                           page.w - 32.0f * s, 1.0f * s, RGBA(0, 0, 0, 35));
    }

    int vis_idx = 1;
    int matched_notes = 0;
    for (size_t i = 0; i < ui->store->count; i++) {
        const Note *n = &ui->store->items[i];
        if (!str_contains_ci(n->title, ui->search_buf) &&
            !str_contains_ci(n->body, ui->search_buf)) {
            continue;
        }
        matched_notes++;
        float ry = list_y0 + vis_idx * row_h - ui->index_scroll;
        vis_idx++;
        if (ry + row_h < list_y0 || ry > list_y0 + list_h) continue;

        float cx = page.x + 26.0f * s;
        float cy = ry + 20.0f * s;
        if (n->pinned) {
            renderer_draw_diamond(cx, cy, 6.0f * s, COL_INK_CRIMSON);
        } else {
            renderer_draw_diamond(cx, cy, 5.0f * s, COL_INK_FADED);
        }

        char date_buf[32];
        format_timestamp(n->updated_at, date_buf, sizeof(date_buf));
        float meta_scale = 0.56f * s;
        float dw = renderer_measure_text(date_buf, meta_scale);
        renderer_draw_text(page.x + page.w - 16.0f * s - dw, ry + 11.0f * s,
                           meta_scale, date_buf, COL_INK_FADED);

        /* Title: strictly 1 line, truncated to fit before timestamp */
        float nt_scale = 0.78f * s;
        float content_x = page.x + 44.0f * s;
        float title_max_w = (page.x + page.w - 24.0f * s - dw) - content_x;
        const char *title = n->title[0] ? n->title : "Untitled Entry";
        draw_text_ellipsized_n(content_x, ry + 8.0f * s, nt_scale,
                               title, strlen(title), title_max_w, COL_INK_DARK, 0);

        /* Content preview: Gmail-style 2 lines */
        float body_max_w = (page.x + page.w - 16.0f * s) - content_x;
        char flat[512];
        size_t fl = 0;
        if (n->body) {
            for (size_t k = 0; n->body[k] && fl < sizeof(flat) - 1; k++) {
                char c = n->body[k];
                if (c == '\r' || c == '\n' || c == '\t') c = ' ';
                if (c == ' ' && (fl == 0 || flat[fl - 1] == ' ')) continue;
                flat[fl++] = c;
            }
        }
        flat[fl] = '\0';

        if (fl == 0) {
            renderer_draw_text(content_x, ry + 30.0f * s, meta_scale,
                               "(Empty parchment)", COL_INK_FADED);
        } else {
            WrappedLine preview_lines[3];
            int pcount = wrap_text(flat, fl, body_max_w, meta_scale, preview_lines, 3);
            if (pcount >= 1 && preview_lines[0].len > 0) {
                renderer_draw_text_n(content_x, ry + 30.0f * s, meta_scale,
                                     flat + preview_lines[0].start, preview_lines[0].len,
                                     COL_INK_FADED);
            }
            if (pcount >= 2 && preview_lines[1].len > 0) {
                int truncated = (pcount > 2) ||
                                (preview_lines[1].start + preview_lines[1].len < fl);
                draw_text_ellipsized_n(content_x, ry + 47.0f * s, meta_scale,
                                       flat + preview_lines[1].start, preview_lines[1].len,
                                       body_max_w, COL_INK_FADED, truncated);
            }
        }

        renderer_draw_rect(page.x + 16.0f * s, ry + row_h - 1.0f * s,
                           page.w - 32.0f * s, 1.0f * s, RGBA(0, 0, 0, 35));
    }

    if (matched_notes == 0 && ui->search_len > 0) {
        renderer_draw_text(page.x + 36.0f * s, list_y0 + row_h - ui->index_scroll + 16.0f * s,
                           0.72f * s, "No entries match your quill.", COL_INK_FADED);
    }

    renderer_pop_clip();
}

static void draw_pill_button(Rect r, float s, float text_scale, const char *label,
                             uint32_t bg, uint32_t border, uint32_t text_col) {
    float radius = r.h * 0.5f;
    if (bg != 0) {
        renderer_draw_rounded_rect(r.x, r.y, r.w, r.h, radius, bg);
    }
    if (border != 0) {
        renderer_draw_rounded_rect_outline(r.x, r.y, r.w, r.h, radius, 1.2f * s, border);
    }
    float tw = renderer_measure_text(label, text_scale);
    float th = renderer_line_height(text_scale);
    renderer_draw_text(r.x + (r.w - tw) * 0.5f, r.y + (r.h - th) * 0.5f, text_scale, label, text_col);
}

static void render_editor_view(AppUI *ui, float anim_offset_x) {
    float s = ui->scale;
    Rect page = get_page_rect(ui);
    page.x += anim_offset_x;

    float text_scale = 0.72f * s;
    float line_h = renderer_line_height(text_scale);
    renderer_draw_parchment(page.x, page.y, page.w, page.h, ui->editor_scroll, line_h, 0);

    float btn_scale = 0.62f * s;
    Rect back_btn, pin_btn, kb_btn, del_btn;
    get_editor_buttons(ui, &back_btn, &pin_btn, &kb_btn, &del_btn);
    back_btn.x += anim_offset_x;
    pin_btn.x  += anim_offset_x;
    kb_btn.x   += anim_offset_x;
    del_btn.x  += anim_offset_x;

    draw_pill_button(back_btn, s, btn_scale, "< Index", COL_HIGHLIGHT, COL_INK_FADED, COL_INK_DARK);
    draw_pill_button(pin_btn, s, btn_scale, ui->edit_pinned ? "Pinned" : "Pin",
                     ui->edit_pinned ? RGBA(138, 34, 26, 28) : COL_HIGHLIGHT,
                     ui->edit_pinned ? COL_INK_CRIMSON : COL_INK_FADED,
                     ui->edit_pinned ? COL_INK_CRIMSON : COL_INK_DARK);
    draw_pill_button(kb_btn, s, btn_scale, "Keys", COL_HIGHLIGHT, COL_INK_FADED, COL_INK_DARK);
    draw_pill_button(del_btn, s, btn_scale, "Burn", RGBA(138, 34, 26, 20), COL_INK_CRIMSON, COL_INK_CRIMSON);

    float margin_x = page.x + 24.0f * s;

    /* Title */
    float title_scale = 0.92f * s;
    float title_y = page.y + ui->inset_top + 54.0f * s;
    renderer_draw_text(margin_x, title_y, title_scale,
                       ui->edit_title[0] ? ui->edit_title : "Untitled Entry",
                       ui->edit_title[0] ? COL_INK_DARK : COL_INK_FADED);

    int blink = ((int)(ui->time_sec * 2.0)) % 2 == 0;
    if (ui->focus == UI_FOCUS_TITLE && blink) {
        float cx = margin_x + renderer_measure_text_n(ui->edit_title, ui->title_cursor, title_scale);
        renderer_draw_rect(cx, title_y + 2.0f * s, 2.0f * s, renderer_line_height(title_scale) - 4.0f * s,
                           COL_INK_CRIMSON);
    }

    renderer_draw_ornament_divider(margin_x, title_y + 36.0f * s, page.w - 54.0f * s, COL_INK_FADED);

    /* Body text */
    float body_y0 = title_y + 54.0f * s;
    float body_h = (page.y + page.h - ui->inset_bottom - 26.0f * s) - body_y0;
    float max_w = (page.x + page.w - 18.0f * s) - margin_x;

    renderer_push_clip(margin_x - 4.0f * s, body_y0, max_w + 8.0f * s, body_h);

    WrappedLine lines[1024];
    int nlines = wrap_text(ui->edit_body, ui->edit_body_len, max_w, text_scale, lines, 1024);

    if (ui->edit_body_len == 0 && ui->focus != UI_FOCUS_BODY) {
        renderer_draw_text(margin_x, body_y0, text_scale, "Inscribe your chronicle here...", COL_INK_FADED);
    }

    for (int i = 0; i < nlines; i++) {
        float ly = body_y0 + (float)i * line_h - ui->editor_scroll;
        if (ly + line_h < body_y0 || ly > body_y0 + body_h) continue;
        WrappedLine wl = lines[i];
        if (wl.len > 0) {
            renderer_draw_text_n(margin_x, ly, text_scale, ui->edit_body + wl.start, wl.len, COL_INK_DARK);
        }
        if (ui->focus == UI_FOCUS_BODY && blink) {
            if (ui->body_cursor >= wl.start && ui->body_cursor <= wl.start + wl.len) {
                /* Avoid double cursor when cursor is at start of next wrapped line */
                int is_end_of_prev = (i + 1 < nlines && ui->body_cursor == lines[i + 1].start &&
                                      wl.start + wl.len == lines[i + 1].start);
                if (!is_end_of_prev) {
                    float cx = margin_x + renderer_measure_text_n(
                        ui->edit_body + wl.start, ui->body_cursor - wl.start, text_scale);
                    renderer_draw_rect(cx, ly + 2.0f * s, 2.0f * s, line_h - 4.0f * s, COL_INK_CRIMSON);
                }
            }
        }
    }
    renderer_pop_clip();

    /* Status bar */
    const char *status = ui->dirty ? "Quill active..." :
                         ((ui->time_sec - ui->status_flash_time < 2.0) ? "Inscribed" : "Saved");
    renderer_draw_text(margin_x, page.y + page.h - ui->inset_bottom - 22.0f * s, 0.52f * s, status, COL_INK_FADED);

    /* Delete confirmation modal */
    if (ui->confirm_delete) {
        renderer_draw_rect(0, 0, (float)ui->width, (float)ui->height, COL_MODAL_BG);
        float mw = 280.0f * s;
        float mh = 140.0f * s;
        float mx = ((float)ui->width - mw) * 0.5f;
        float my = ((float)ui->height - mh) * 0.5f;
        renderer_draw_parchment(mx, my, mw, mh, 0, 0, 0);
        renderer_draw_rect_outline(mx, my, mw, mh, 2.0f * s, COL_GOLD_BRASS);
        renderer_draw_text(mx + 24.0f * s, my + 24.0f * s, 0.78f * s, "Burn this parchment?", COL_INK_DARK);
        renderer_draw_text(mx + 24.0f * s, my + 52.0f * s, 0.58f * s, "This entry will be lost forever.", COL_INK_FADED);

        Rect burn_btn = {mx + 20.0f * s, my + mh - 48.0f * s, 108.0f * s, 34.0f * s};
        Rect keep_btn = {mx + mw - 128.0f * s, my + mh - 48.0f * s, 108.0f * s, 34.0f * s};
        draw_pill_button(burn_btn, s, 0.65f * s, "Burn", COL_INK_CRIMSON, 0, COL_CREAM_TEXT);
        draw_pill_button(keep_btn, s, 0.65f * s, "Keep", COL_HIGHLIGHT, COL_INK_DARK, COL_INK_DARK);
    }
}

void ui_render(AppUI *ui) {
    renderer_begin_frame((float)ui->time_sec);
    float anim_off = ui->page_anim * (float)ui->page_anim_dir * (float)ui->width * 0.25f;
    if (ui->view == UI_VIEW_INDEX) {
        render_index_view(ui, anim_off);
    } else {
        render_editor_view(ui, anim_off);
    }
    renderer_end_frame();
}
