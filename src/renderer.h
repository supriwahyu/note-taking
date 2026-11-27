#ifndef RENDERER_H
#define RENDERER_H

#include <stddef.h>
#include <stdint.h>

/* Color helper: 0xRRGGBBAA */
#define RGBA(r, g, b, a) \
    ((((uint32_t)(r) & 0xFFu) << 24) | (((uint32_t)(g) & 0xFFu) << 16) | \
     (((uint32_t)(b) & 0xFFu) << 8)  | ((uint32_t)(a) & 0xFFu))

int renderer_init(int width, int height);
void renderer_resize(int width, int height);
void renderer_destroy(void);

void renderer_begin_frame(float time_sec);
void renderer_end_frame(void);

void renderer_push_clip(float x, float y, float w, float h);
void renderer_pop_clip(void);

/* Procedural Skyrim parchment & leather surfaces */
void renderer_draw_parchment(float x, float y, float w, float h,
                             float scroll_y, float line_spacing, int show_rules);
void renderer_draw_leather(float x, float y, float w, float h);

/* 2D primitives */
void renderer_draw_rect(float x, float y, float w, float h, uint32_t rgba);
void renderer_draw_rect_outline(float x, float y, float w, float h, float thickness, uint32_t rgba);
void renderer_draw_rounded_rect(float x, float y, float w, float h, float r, uint32_t rgba);
void renderer_draw_rounded_rect_outline(float x, float y, float w, float h, float r, float thickness, uint32_t rgba);
void renderer_draw_diamond(float cx, float cy, float r, uint32_t rgba);
void renderer_draw_ornament_divider(float x, float y, float w, uint32_t rgba);
void renderer_draw_wax_seal(float cx, float cy, float r, uint32_t rgba, uint32_t rim_rgba);

/* Serif typography */
float renderer_line_height(float scale);
float renderer_measure_text(const char *text, float scale);
float renderer_measure_text_n(const char *text, size_t len, float scale);
void renderer_draw_text(float x, float y, float scale, const char *text, uint32_t rgba);
void renderer_draw_text_n(float x, float y, float scale, const char *text, size_t len, uint32_t rgba);

#endif /* RENDERER_H */
