#include "renderer.h"
#include "font_atlas.h"

#include <GLES2/gl2.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ANDROID__
#include <android/log.h>
#define REN_LOGE(...) ((void)__android_log_print(ANDROID_LOG_ERROR, "SkyrimNotes", __VA_ARGS__))
#else
#define REN_LOGE(...) fprintf(stderr, __VA_ARGS__)
#endif

#define MAX_BATCH_VERTS 16384

typedef struct {
    float x, y;
    float u, v;
    float r, g, b, a;
} Vertex;

static struct {
    int width;
    int height;
    float time_sec;

    /* Textured / colored quad batch shader */
    GLuint quad_prog;
    GLint quad_u_proj;
    GLint quad_u_tex;
    GLint quad_u_use_tex;

    /* Procedural parchment / leather shader */
    GLuint paper_prog;
    GLint paper_u_proj;
    GLint paper_u_rect;
    GLint paper_u_scroll;
    GLint paper_u_line_sp;
    GLint paper_u_rules;
    GLint paper_u_mode;
    GLint paper_u_time;

    GLuint font_tex;
    GLuint vbo;

    Vertex verts[MAX_BATCH_VERTS];
    int vert_count;
    int batch_use_tex;

    int clip_active;
} g_ren;

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        REN_LOGE("Shader compile error: %s\n", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint link_program(const char *vs_src, const char *fs_src) {
    GLuint vs = compile_shader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile_shader(GL_FRAGMENT_SHADER, fs_src);
    if (!vs || !fs) return 0;
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glBindAttribLocation(p, 0, "a_pos");
    glBindAttribLocation(p, 1, "a_uv");
    glBindAttribLocation(p, 2, "a_col");
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(p, sizeof(log), NULL, log);
        REN_LOGE("Program link error: %s\n", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

static const char *QUAD_VS =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec4 a_col;\n"
    "uniform mat4 u_proj;\n"
    "varying vec2 v_uv;\n"
    "varying vec4 v_col;\n"
    "void main() {\n"
    "    v_uv = a_uv;\n"
    "    v_col = a_col;\n"
    "    gl_Position = u_proj * vec4(a_pos, 0.0, 1.0);\n"
    "}\n";

static const char *QUAD_FS =
    "precision mediump float;\n"
    "varying vec2 v_uv;\n"
    "varying vec4 v_col;\n"
    "uniform sampler2D u_tex;\n"
    "uniform float u_use_tex;\n"
    "void main() {\n"
    "    if (u_use_tex > 0.5) {\n"
    "        float a = texture2D(u_tex, v_uv).a;\n"
    "        gl_FragColor = vec4(v_col.rgb, v_col.a * a);\n"
    "    } else {\n"
    "        gl_FragColor = v_col;\n"
    "    }\n"
    "}\n";

static const char *PAPER_VS =
    "attribute vec2 a_pos;\n"
    "attribute vec2 a_uv;\n"
    "attribute vec4 a_col;\n"
    "uniform mat4 u_proj;\n"
    "varying vec2 v_px;\n"
    "void main() {\n"
    "    v_px = a_pos;\n"
    "    gl_Position = u_proj * vec4(a_pos, 0.0, 1.0);\n"
    "}\n";

/* Procedural aged parchment & weathered leather fragment shader */
static const char *PAPER_FS =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
    "varying vec2 v_px;\n"
    "uniform vec4 u_rect;\n"
    "uniform float u_scroll;\n"
    "uniform float u_line_sp;\n"
    "uniform float u_rules;\n"
    "uniform float u_mode;\n"
    "uniform float u_time;\n"
    "\n"
    "float hash(vec2 p) {\n"
    "    p = mod(p, 289.0);\n"
    "    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);\n"
    "}\n"
    "\n"
    "float noise(vec2 p) {\n"
    "    vec2 i = floor(p);\n"
    "    vec2 f = fract(p);\n"
    "    f = f * f * (3.0 - 2.0 * f);\n"
    "    float a = hash(i);\n"
    "    float b = hash(i + vec2(1.0, 0.0));\n"
    "    float c = hash(i + vec2(0.0, 1.0));\n"
    "    float d = hash(i + vec2(1.0, 1.0));\n"
    "    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);\n"
    "}\n"
    "\n"
    "float fbm(vec2 p) {\n"
    "    float v = 0.0;\n"
    "    v += 0.55 * noise(p);\n"
    "    v += 0.30 * noise(p * 2.13 + vec2(4.2, 1.7));\n"
    "    v += 0.15 * noise(p * 4.41 + vec2(8.1, 5.3));\n"
    "    return v;\n"
    "}\n"
    "\n"
    "void main() {\n"
    "    vec2 uv = (v_px - u_rect.xy) / max(u_rect.zw, vec2(1.0));\n"
    "    if (u_mode > 0.5) {\n"
    "        /* Weathered dark leather */\n"
    "        float grain = fbm(v_px * 0.06);\n"
    "        float fine = noise(v_px * 0.35);\n"
    "        vec3 base = vec3(0.14, 0.09, 0.06);\n"
    "        vec3 worn = vec3(0.24, 0.16, 0.10);\n"
    "        vec3 col = mix(base, worn, grain * 0.7 + fine * 0.2);\n"
    "        float edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));\n"
    "        float vig = smoothstep(0.0, 0.12, edge);\n"
    "        col *= mix(0.65, 1.05, vig);\n"
    "        gl_FragColor = vec4(col, 1.0);\n"
    "        return;\n"
    "    }\n"
    "    /* Aged Skyrim parchment */\n"
    "    float n1 = fbm(v_px * 0.015);\n"
    "    float n2 = fbm(v_px * 0.08);\n"
    "    float stain = fbm(uv * 3.5 + vec2(1.7, 2.9));\n"
    "    vec3 light_vellum = vec3(0.91, 0.84, 0.68);\n"
    "    vec3 aged_ochre   = vec3(0.80, 0.70, 0.52);\n"
    "    vec3 burnt_edge   = vec3(0.49, 0.36, 0.22);\n"
    "\n"
    "    vec3 col = mix(aged_ochre, light_vellum, n1 * 0.75 + 0.25);\n"
    "    col = mix(col, burnt_edge, smoothstep(0.55, 0.92, stain) * 0.28);\n"
    "    col *= 0.95 + 0.08 * n2;\n"
    "\n"
    "    /* Candlelight subtle warmth near center-top */\n"
    "    float candle = 1.0 - length(uv - vec2(0.5, 0.35)) * 0.45;\n"
    "    float flicker = 0.985 + 0.015 * sin(u_time * 3.1);\n"
    "    col *= clamp(candle * flicker, 0.80, 1.08);\n"
    "\n"
    "    /* Ruled ink lines */\n"
    "    if (u_rules > 0.5 && u_line_sp > 2.0) {\n"
    "        float y_in = (v_px.y - u_rect.y) + u_scroll;\n"
    "        float m = mod(y_in, u_line_sp);\n"
    "        float rule = 1.0 - smoothstep(0.0, 1.6, abs(m - (u_line_sp - 2.0)));\n"
    "        col = mix(col, vec3(0.54, 0.42, 0.28), rule * 0.26);\n"
    "    }\n"
    "    gl_FragColor = vec4(col, 1.0);\n"
    "}\n";

static void make_ortho(float *m, float l, float r, float b, float t) {
    memset(m, 0, 16 * sizeof(float));
    m[0]  = 2.0f / (r - l);
    m[5]  = 2.0f / (t - b);
    m[10] = -1.0f;
    m[12] = -(r + l) / (r - l);
    m[13] = -(t + b) / (t - b);
    m[15] = 1.0f;
}

static void unpack_rgba(uint32_t c, float *r, float *g, float *b, float *a) {
    *r = ((c >> 24) & 0xFF) / 255.0f;
    *g = ((c >> 16) & 0xFF) / 255.0f;
    *b = ((c >> 8)  & 0xFF) / 255.0f;
    *a = (c & 0xFF) / 255.0f;
}

static void flush_batch(void) {
    if (g_ren.vert_count == 0) return;

    float proj[16];
    make_ortho(proj, 0.0f, (float)g_ren.width, (float)g_ren.height, 0.0f);

    glUseProgram(g_ren.quad_prog);
    glUniformMatrix4fv(g_ren.quad_u_proj, 1, GL_FALSE, proj);
    glUniform1i(g_ren.quad_u_tex, 0);
    glUniform1f(g_ren.quad_u_use_tex, g_ren.batch_use_tex ? 1.0f : 0.0f);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_ren.font_tex);

    glBindBuffer(GL_ARRAY_BUFFER, g_ren.vbo);
    glBufferData(GL_ARRAY_BUFFER, g_ren.vert_count * (int)sizeof(Vertex),
                 g_ren.verts, GL_STREAM_DRAW);

    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)(2 * sizeof(float)));
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)(4 * sizeof(float)));

    glDrawArrays(GL_TRIANGLES, 0, g_ren.vert_count);
    g_ren.vert_count = 0;
}

static void ensure_batch_mode(int use_tex, int needed_verts) {
    if (g_ren.batch_use_tex != use_tex || g_ren.vert_count + needed_verts > MAX_BATCH_VERTS) {
        flush_batch();
        g_ren.batch_use_tex = use_tex;
    }
}

static void push_tri(float x0, float y0, float u0, float v0,
                     float x1, float y1, float u1, float v1,
                     float x2, float y2, float u2, float v2,
                     float r, float g, float b, float a) {
    Vertex *v = &g_ren.verts[g_ren.vert_count];
    v[0] = (Vertex){x0, y0, u0, v0, r, g, b, a};
    v[1] = (Vertex){x1, y1, u1, v1, r, g, b, a};
    v[2] = (Vertex){x2, y2, u2, v2, r, g, b, a};
    g_ren.vert_count += 3;
}

static void push_quad(float x, float y, float w, float h,
                      float u0, float v0, float u1, float v1,
                      uint32_t rgba) {
    float r, g, b, a;
    unpack_rgba(rgba, &r, &g, &b, &a);
    push_tri(x, y, u0, v0, x + w, y, u1, v0, x + w, y + h, u1, v1, r, g, b, a);
    push_tri(x, y, u0, v0, x + w, y + h, u1, v1, x, y + h, u0, v1, r, g, b, a);
}

int renderer_init(int width, int height) {
    memset(&g_ren, 0, sizeof(g_ren));
    g_ren.width = width > 0 ? width : 1;
    g_ren.height = height > 0 ? height : 1;

    g_ren.quad_prog = link_program(QUAD_VS, QUAD_FS);
    g_ren.paper_prog = link_program(PAPER_VS, PAPER_FS);
    if (!g_ren.quad_prog || !g_ren.paper_prog) return -1;

    g_ren.quad_u_proj = glGetUniformLocation(g_ren.quad_prog, "u_proj");
    g_ren.quad_u_tex = glGetUniformLocation(g_ren.quad_prog, "u_tex");
    g_ren.quad_u_use_tex = glGetUniformLocation(g_ren.quad_prog, "u_use_tex");

    g_ren.paper_u_proj = glGetUniformLocation(g_ren.paper_prog, "u_proj");
    g_ren.paper_u_rect = glGetUniformLocation(g_ren.paper_prog, "u_rect");
    g_ren.paper_u_scroll = glGetUniformLocation(g_ren.paper_prog, "u_scroll");
    g_ren.paper_u_line_sp = glGetUniformLocation(g_ren.paper_prog, "u_line_sp");
    g_ren.paper_u_rules = glGetUniformLocation(g_ren.paper_prog, "u_rules");
    g_ren.paper_u_mode = glGetUniformLocation(g_ren.paper_prog, "u_mode");
    g_ren.paper_u_time = glGetUniformLocation(g_ren.paper_prog, "u_time");

    glGenTextures(1, &g_ren.font_tex);
    glBindTexture(GL_TEXTURE_2D, g_ren.font_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, FONT_ATLAS_W, FONT_ATLAS_H, 0,
                 GL_ALPHA, GL_UNSIGNED_BYTE, FONT_ATLAS_ALPHA);

    glGenBuffers(1, &g_ren.vbo);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glViewport(0, 0, g_ren.width, g_ren.height);
    return 0;
}

void renderer_resize(int width, int height) {
    g_ren.width = width > 0 ? width : 1;
    g_ren.height = height > 0 ? height : 1;
    glViewport(0, 0, g_ren.width, g_ren.height);
}

void renderer_destroy(void) {
    if (g_ren.vbo) glDeleteBuffers(1, &g_ren.vbo);
    if (g_ren.font_tex) glDeleteTextures(1, &g_ren.font_tex);
    if (g_ren.quad_prog) glDeleteProgram(g_ren.quad_prog);
    if (g_ren.paper_prog) glDeleteProgram(g_ren.paper_prog);
    memset(&g_ren, 0, sizeof(g_ren));
}

void renderer_begin_frame(float time_sec) {
    g_ren.time_sec = time_sec;
    g_ren.vert_count = 0;
    glDisable(GL_SCISSOR_TEST);
    g_ren.clip_active = 0;
    glClearColor(0.08f, 0.05f, 0.03f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

void renderer_end_frame(void) {
    flush_batch();
    glDisable(GL_SCISSOR_TEST);
}

void renderer_push_clip(float x, float y, float w, float h) {
    flush_batch();
    int sx = (int)floorf(x);
    int sw = (int)ceilf(w);
    int sh = (int)ceilf(h);
    int sy = g_ren.height - (int)ceilf(y + h);
    if (sw < 0) sw = 0;
    if (sh < 0) sh = 0;
    glEnable(GL_SCISSOR_TEST);
    glScissor(sx, sy, sw, sh);
    g_ren.clip_active = 1;
}

void renderer_pop_clip(void) {
    flush_batch();
    glDisable(GL_SCISSOR_TEST);
    g_ren.clip_active = 0;
}

static void draw_procedural_surface(float x, float y, float w, float h,
                                    float scroll_y, float line_spacing,
                                    int show_rules, float mode) {
    flush_batch();

    float proj[16];
    make_ortho(proj, 0.0f, (float)g_ren.width, (float)g_ren.height, 0.0f);

    Vertex quad[6] = {
        {x,     y,     0, 0, 1, 1, 1, 1},
        {x + w, y,     1, 0, 1, 1, 1, 1},
        {x + w, y + h, 1, 1, 1, 1, 1, 1},
        {x,     y,     0, 0, 1, 1, 1, 1},
        {x + w, y + h, 1, 1, 1, 1, 1, 1},
        {x,     y + h, 0, 1, 1, 1, 1, 1}
    };

    glUseProgram(g_ren.paper_prog);
    glUniformMatrix4fv(g_ren.paper_u_proj, 1, GL_FALSE, proj);
    glUniform4f(g_ren.paper_u_rect, x, y, w, h);
    glUniform1f(g_ren.paper_u_scroll, scroll_y);
    glUniform1f(g_ren.paper_u_line_sp, line_spacing);
    glUniform1f(g_ren.paper_u_rules, show_rules ? 1.0f : 0.0f);
    glUniform1f(g_ren.paper_u_mode, mode);
    glUniform1f(g_ren.paper_u_time, g_ren.time_sec);

    glBindBuffer(GL_ARRAY_BUFFER, g_ren.vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void *)0);

    glDrawArrays(GL_TRIANGLES, 0, 6);
}

void renderer_draw_parchment(float x, float y, float w, float h,
                             float scroll_y, float line_spacing, int show_rules) {
    draw_procedural_surface(x, y, w, h, scroll_y, line_spacing, show_rules, 0.0f);
}

void renderer_draw_leather(float x, float y, float w, float h) {
    draw_procedural_surface(x, y, w, h, 0.0f, 0.0f, 0, 1.0f);
}

void renderer_draw_rect(float x, float y, float w, float h, uint32_t rgba) {
    ensure_batch_mode(0, 6);
    push_quad(x, y, w, h, 0, 0, 0, 0, rgba);
}

void renderer_draw_rect_outline(float x, float y, float w, float h, float t, uint32_t rgba) {
    renderer_draw_rect(x, y, w, t, rgba);
    renderer_draw_rect(x, y + h - t, w, t, rgba);
    renderer_draw_rect(x, y + t, t, h - 2.0f * t, rgba);
    renderer_draw_rect(x + w - t, y + t, t, h - 2.0f * t, rgba);
}

void renderer_draw_rounded_rect(float x, float y, float w, float h, float r, uint32_t rgba) {
    if (w <= 0.0f || h <= 0.0f) return;
    float max_r = (w < h ? w : h) * 0.5f;
    if (r > max_r) r = max_r;
    if (r <= 0.5f) {
        renderer_draw_rect(x, y, w, h, rgba);
        return;
    }

    renderer_draw_rect(x + r, y, w - 2.0f * r, h, rgba);
    renderer_draw_rect(x, y + r, r, h - 2.0f * r, rgba);
    renderer_draw_rect(x + w - r, y + r, r, h - 2.0f * r, rgba);

    const int segs = 12;
    ensure_batch_mode(0, 4 * segs * 3);
    float cr, cg, cb, ca;
    unpack_rgba(rgba, &cr, &cg, &cb, &ca);

    float cx[4] = {x + w - r, x + r, x + r, x + w - r};
    float cy[4] = {y + h - r, y + h - r, y + r, y + r};
    float a_start[4] = {0.0f, 1.5707963f, 3.1415926f, 4.7123890f};
    float step = 1.5707963f / (float)segs;

    for (int c = 0; c < 4; c++) {
        for (int i = 0; i < segs; i++) {
            float a0 = a_start[c] + (float)i * step;
            float a1 = a_start[c] + (float)(i + 1) * step;
            push_tri(cx[c], cy[c], 0, 0,
                     cx[c] + cosf(a0) * r, cy[c] + sinf(a0) * r, 0, 0,
                     cx[c] + cosf(a1) * r, cy[c] + sinf(a1) * r, 0, 0,
                     cr, cg, cb, ca);
        }
    }
}

void renderer_draw_rounded_rect_outline(float x, float y, float w, float h, float r, float t, uint32_t rgba) {
    if (w <= 0.0f || h <= 0.0f || t <= 0.0f) return;
    float max_r = (w < h ? w : h) * 0.5f;
    if (r > max_r) r = max_r;
    if (r <= 0.5f) {
        renderer_draw_rect_outline(x, y, w, h, t, rgba);
        return;
    }
    if (t > r) t = r;
    float ir = r - t;

    renderer_draw_rect(x + r, y, w - 2.0f * r, t, rgba);
    renderer_draw_rect(x + r, y + h - t, w - 2.0f * r, t, rgba);
    renderer_draw_rect(x, y + r, t, h - 2.0f * r, rgba);
    renderer_draw_rect(x + w - t, y + r, t, h - 2.0f * r, rgba);

    const int segs = 12;
    ensure_batch_mode(0, 4 * segs * 6);
    float cr, cg, cb, ca;
    unpack_rgba(rgba, &cr, &cg, &cb, &ca);

    float cx[4] = {x + w - r, x + r, x + r, x + w - r};
    float cy[4] = {y + h - r, y + h - r, y + r, y + r};
    float a_start[4] = {0.0f, 1.5707963f, 3.1415926f, 4.7123890f};
    float step = 1.5707963f / (float)segs;

    for (int c = 0; c < 4; c++) {
        for (int i = 0; i < segs; i++) {
            float a0 = a_start[c] + (float)i * step;
            float a1 = a_start[c] + (float)(i + 1) * step;
            float ox0 = cx[c] + cosf(a0) * r, oy0 = cy[c] + sinf(a0) * r;
            float ox1 = cx[c] + cosf(a1) * r, oy1 = cy[c] + sinf(a1) * r;
            float ix0 = cx[c] + cosf(a0) * ir, iy0 = cy[c] + sinf(a0) * ir;
            float ix1 = cx[c] + cosf(a1) * ir, iy1 = cy[c] + sinf(a1) * ir;
            push_tri(ox0, oy0, 0, 0, ox1, oy1, 0, 0, ix1, iy1, 0, 0, cr, cg, cb, ca);
            push_tri(ox0, oy0, 0, 0, ix1, iy1, 0, 0, ix0, iy0, 0, 0, cr, cg, cb, ca);
        }
    }
}

void renderer_draw_diamond(float cx, float cy, float r, uint32_t rgba) {
    ensure_batch_mode(0, 6);
    float cr, cg, cb, ca;
    unpack_rgba(rgba, &cr, &cg, &cb, &ca);
    push_tri(cx, cy - r, 0, 0, cx + r, cy, 0, 0, cx, cy + r, 0, 0, cr, cg, cb, ca);
    push_tri(cx, cy - r, 0, 0, cx, cy + r, 0, 0, cx - r, cy, 0, 0, cr, cg, cb, ca);
}

void renderer_draw_ornament_divider(float x, float y, float w, uint32_t rgba) {
    float cy = y;
    float cx = x + w * 0.5f;
    float gap = 14.0f;
    if (w > gap * 3.0f) {
        renderer_draw_rect(x, cy - 0.75f, (w * 0.5f) - gap, 1.5f, rgba);
        renderer_draw_rect(cx + gap, cy - 0.75f, (w * 0.5f) - gap, 1.5f, rgba);
    }
    renderer_draw_diamond(cx, cy, 5.5f, rgba);
    renderer_draw_diamond(cx - 10.0f, cy, 2.5f, rgba);
    renderer_draw_diamond(cx + 10.0f, cy, 2.5f, rgba);
}

void renderer_draw_wax_seal(float cx, float cy, float r, uint32_t rgba, uint32_t rim_rgba) {
    const int segs = 20;
    ensure_batch_mode(0, segs * 6);
    float cr, cg, cb, ca;
    float rr, rg, rb, ra;
    unpack_rgba(rim_rgba, &rr, &rg, &rb, &ra);
    unpack_rgba(rgba, &cr, &cg, &cb, &ca);

    float step = 6.2831853f / (float)segs;
    for (int i = 0; i < segs; i++) {
        float a0 = i * step;
        float a1 = (i + 1) * step;
        push_tri(cx, cy, 0, 0,
                 cx + cosf(a0) * r, cy + sinf(a0) * r, 0, 0,
                 cx + cosf(a1) * r, cy + sinf(a1) * r, 0, 0,
                 rr, rg, rb, ra);
    }
    float ir = r * 0.80f;
    for (int i = 0; i < segs; i++) {
        float a0 = i * step;
        float a1 = (i + 1) * step;
        push_tri(cx, cy, 0, 0,
                 cx + cosf(a0) * ir, cy + sinf(a0) * ir, 0, 0,
                 cx + cosf(a1) * ir, cy + sinf(a1) * ir, 0, 0,
                 cr, cg, cb, ca);
    }
}

float renderer_line_height(float scale) {
    return (float)FONT_LINE_HEIGHT * scale;
}

float renderer_measure_text_n(const char *text, size_t len, float scale) {
    if (!text) return 0.0f;
    float w = 0.0f;
    for (size_t i = 0; i < len && text[i]; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c < 32 || c > 126) c = '?';
        w += FONT_GLYPHS[c - 32].advance * scale;
    }
    return w;
}

float renderer_measure_text(const char *text, float scale) {
    if (!text) return 0.0f;
    return renderer_measure_text_n(text, strlen(text), scale);
}

void renderer_draw_text_n(float x, float y, float scale, const char *text, size_t len, uint32_t rgba) {
    if (!text || len == 0) return;
    float pen_x = x;
    float baseline_y = y + (float)FONT_ASCENT * scale;

    for (size_t i = 0; i < len && text[i]; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c < 32 || c > 126) c = '?';
        const FontGlyph *g = &FONT_GLYPHS[c - 32];
        if (g->w > 0 && g->h > 0) {
            ensure_batch_mode(1, 6);
            float gx = pen_x + (float)g->xoff * scale;
            float gy = baseline_y + (float)g->yoff * scale - (float)FONT_ASCENT * scale * 0.0f;
            /* Note: PIL getbbox y0 is relative to top of text line, so y + yoff*scale */
            gy = y + (float)g->yoff * scale;
            float gw = (float)g->w * scale;
            float gh = (float)g->h * scale;
            float u0 = (float)g->x / (float)FONT_ATLAS_W;
            float v0 = (float)g->y / (float)FONT_ATLAS_H;
            float u1 = (float)(g->x + g->w) / (float)FONT_ATLAS_W;
            float v1 = (float)(g->y + g->h) / (float)FONT_ATLAS_H;
            push_quad(gx, gy, gw, gh, u0, v0, u1, v1, rgba);
        }
        pen_x += g->advance * scale;
    }
}

void renderer_draw_text(float x, float y, float scale, const char *text, uint32_t rgba) {
    if (!text) return;
    renderer_draw_text_n(x, y, scale, text, strlen(text), rgba);
}
