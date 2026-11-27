#include "notes_store.h"
#include "platform.h"
#include "renderer.h"
#include "ui.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    int quit;
    SDL_Window *win;
} SDLHostCtx;

static double sdl_get_time_sec(void *userdata) {
    (void)userdata;
    return (double)SDL_GetTicks() / 1000.0;
}

static void sdl_request_quit(void *userdata) {
    SDLHostCtx *ctx = (SDLHostCtx *)userdata;
    ctx->quit = 1;
}

static void sdl_show_keyboard(void *userdata, int show) {
    (void)userdata;
    if (show) SDL_StartTextInput();
    else SDL_StopTextInput();
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    int win_w = 540;
    int win_h = 900;
    SDL_Window *win = SDL_CreateWindow(
        "Skyrim Chronicles - C Note App",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        win_w, win_h,
        SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI
    );
    if (!win) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_GLContext gl_ctx = SDL_GL_CreateContext(win);
    if (!gl_ctx) {
        fprintf(stderr, "SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }
    SDL_GL_SetSwapInterval(1);

    int dw = win_w, dh = win_h;
    SDL_GL_GetDrawableSize(win, &dw, &dh);
    if (renderer_init(dw, dh) != 0) {
        fprintf(stderr, "renderer_init failed\n");
        return 1;
    }

    char data_dir[512];
    const char *home = getenv("HOME");
    if (home && home[0]) {
        snprintf(data_dir, sizeof(data_dir), "%s/.local/share/skyrim-notes", home);
    } else {
        snprintf(data_dir, sizeof(data_dir), "./notes_data");
    }

    NoteStore store;
    notes_store_init(&store, data_dir);

    SDLHostCtx host_ctx = {.quit = 0, .win = win};
    PlatformHost host = {
        .show_keyboard = sdl_show_keyboard,
        .request_quit = sdl_request_quit,
        .get_time_sec = sdl_get_time_sec,
        .userdata = &host_ctx
    };

    AppUI ui;
    ui_init(&ui, &store, host, dw, dh);
    SDL_StartTextInput();

    double last_t = sdl_get_time_sec(NULL);
    while (!host_ctx.quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            PlatformEvent pe = {0};
            if (ev.type == SDL_QUIT) {
                host_ctx.quit = 1;
            } else if (ev.type == SDL_WINDOWEVENT &&
                       ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                SDL_GL_GetDrawableSize(win, &dw, &dh);
                renderer_resize(dw, dh);
                ui_resize(&ui, dw, dh);
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                pe.type = PLAT_EVENT_POINTER_DOWN;
                pe.x = (float)ev.button.x;
                pe.y = (float)ev.button.y;
                ui_handle_event(&ui, &pe);
            } else if (ev.type == SDL_MOUSEMOTION) {
                pe.type = PLAT_EVENT_POINTER_MOVE;
                pe.x = (float)ev.motion.x;
                pe.y = (float)ev.motion.y;
                ui_handle_event(&ui, &pe);
            } else if (ev.type == SDL_MOUSEBUTTONUP && ev.button.button == SDL_BUTTON_LEFT) {
                pe.type = PLAT_EVENT_POINTER_UP;
                pe.x = (float)ev.button.x;
                pe.y = (float)ev.button.y;
                ui_handle_event(&ui, &pe);
            } else if (ev.type == SDL_MOUSEWHEEL) {
                pe.type = PLAT_EVENT_SCROLL;
                pe.dy = (float)ev.wheel.y;
                ui_handle_event(&ui, &pe);
            } else if (ev.type == SDL_TEXTINPUT) {
                pe.type = PLAT_EVENT_TEXT_INPUT;
                snprintf(pe.text, sizeof(pe.text), "%s", ev.text.text);
                ui_handle_event(&ui, &pe);
            } else if (ev.type == SDL_KEYDOWN) {
                switch (ev.key.keysym.sym) {
                case SDLK_BACKSPACE: pe.type = PLAT_EVENT_KEY_BACKSPACE; break;
                case SDLK_RETURN:
                case SDLK_KP_ENTER:  pe.type = PLAT_EVENT_KEY_ENTER; break;
                case SDLK_LEFT:      pe.type = PLAT_EVENT_KEY_LEFT; break;
                case SDLK_RIGHT:     pe.type = PLAT_EVENT_KEY_RIGHT; break;
                case SDLK_UP:        pe.type = PLAT_EVENT_KEY_UP; break;
                case SDLK_DOWN:      pe.type = PLAT_EVENT_KEY_DOWN; break;
                case SDLK_HOME:      pe.type = PLAT_EVENT_KEY_HOME; break;
                case SDLK_END:       pe.type = PLAT_EVENT_KEY_END; break;
                case SDLK_ESCAPE:    pe.type = PLAT_EVENT_BACK_BUTTON; break;
                default: break;
                }
                if (pe.type != PLAT_EVENT_NONE) {
                    ui_handle_event(&ui, &pe);
                }
            }
        }

        double now = sdl_get_time_sec(NULL);
        float dt = (float)(now - last_t);
        last_t = now;
        if (dt > 0.1f) dt = 0.1f;

        ui_update(&ui, dt, now);
        ui_render(&ui);
        SDL_GL_SwapWindow(win);
    }

    ui_free(&ui);
    notes_store_free(&store);
    renderer_destroy();
    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
