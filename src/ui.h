#ifndef UI_H
#define UI_H

#include "notes_store.h"
#include "platform.h"

typedef enum {
    UI_VIEW_INDEX = 0,
    UI_VIEW_EDITOR = 1
} UIView;

typedef enum {
    UI_FOCUS_NONE = 0,
    UI_FOCUS_SEARCH,
    UI_FOCUS_TITLE,
    UI_FOCUS_BODY
} UIFocus;

typedef struct {
    NoteStore *store;
    PlatformHost host;

    int width;
    int height;
    float scale;
    float inset_top;
    float inset_bottom;

    UIView view;
    UIFocus focus;

    /* Index state */
    char search_buf[64];
    size_t search_len;
    float index_scroll;

    /* Editor state */
    uint64_t active_note_id;
    char edit_title[NOTE_TITLE_MAX];
    size_t edit_title_len;
    size_t title_cursor;

    char *edit_body;
    size_t edit_body_len;
    size_t edit_body_cap;
    size_t body_cursor;
    float editor_scroll;

    int edit_pinned;
    int dirty;
    double last_save_time;
    double status_flash_time;
    int confirm_delete;

    /* Pointer / drag tracking */
    int pointer_down;
    float down_x, down_y;
    float last_x, last_y;
    int dragged;

    /* Page transition animation (0 = settled, >0 = sliding) */
    float page_anim;
    int page_anim_dir;
    double time_sec;
} AppUI;

void ui_init(AppUI *ui, NoteStore *store, PlatformHost host, int width, int height);
void ui_free(AppUI *ui);
void ui_resize(AppUI *ui, int width, int height);
void ui_set_insets(AppUI *ui, float top, float bottom);
void ui_handle_event(AppUI *ui, const PlatformEvent *ev);
void ui_update(AppUI *ui, float dt_sec, double time_sec);
void ui_render(AppUI *ui);
void ui_flush_save(AppUI *ui);

#endif /* UI_H */
