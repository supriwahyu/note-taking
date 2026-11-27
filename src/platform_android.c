#include "notes_store.h"
#include "platform.h"
#include "renderer.h"
#include "ui.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <android/input.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <android/native_activity.h>
#include <android/window.h>
#include <android_native_app_glue.h>
#include <jni.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define LOGI(...) ((void)__android_log_print(ANDROID_LOG_INFO, "SkyrimNotes", __VA_ARGS__))
#define LOGE(...) ((void)__android_log_print(ANDROID_LOG_ERROR, "SkyrimNotes", __VA_ARGS__))

#define IME_QUEUE_CAP 64

typedef struct {
    pthread_mutex_t lock;
    PlatformEvent items[IME_QUEUE_CAP];
    int head;
    int tail;
    ALooper *looper;
} ImeEventQueue;

static ImeEventQueue g_ime_queue = {PTHREAD_MUTEX_INITIALIZER, {{0}}, 0, 0, NULL};

static void ime_queue_push(const PlatformEvent *ev) {
    pthread_mutex_lock(&g_ime_queue.lock);
    int next = (g_ime_queue.tail + 1) % IME_QUEUE_CAP;
    if (next != g_ime_queue.head) {
        g_ime_queue.items[g_ime_queue.tail] = *ev;
        g_ime_queue.tail = next;
    }
    ALooper *looper = g_ime_queue.looper;
    pthread_mutex_unlock(&g_ime_queue.lock);
    if (looper) ALooper_wake(looper);
}

static int ime_queue_pop(PlatformEvent *out) {
    int ok = 0;
    pthread_mutex_lock(&g_ime_queue.lock);
    if (g_ime_queue.head != g_ime_queue.tail) {
        *out = g_ime_queue.items[g_ime_queue.head];
        g_ime_queue.head = (g_ime_queue.head + 1) % IME_QUEUE_CAP;
        ok = 1;
    }
    pthread_mutex_unlock(&g_ime_queue.lock);
    return ok;
}

JNIEXPORT void JNICALL Java_com_skyrimnotes_app_MainActivity_nativeOnText(
    JNIEnv *env, jclass cls, jstring jtext) {
    (void)cls;
    if (!jtext) return;
    const char *utf = (*env)->GetStringUTFChars(env, jtext, NULL);
    if (!utf) return;

    PlatformEvent ev = {0};
    ev.type = PLAT_EVENT_TEXT_INPUT;
    size_t i = 0;
    while (utf[i] && i < sizeof(ev.text) - 1) {
        ev.text[i] = utf[i];
        i++;
    }
    ev.text[i] = '\0';
    (*env)->ReleaseStringUTFChars(env, jtext, utf);

    if (i > 0) ime_queue_push(&ev);
}

JNIEXPORT void JNICALL Java_com_skyrimnotes_app_MainActivity_nativeOnKey(
    JNIEnv *env, jclass cls, jint keyCode) {
    (void)env;
    (void)cls;
    PlatformEvent ev = {0};
    if (keyCode == AKEYCODE_DEL) {
        ev.type = PLAT_EVENT_KEY_BACKSPACE;
    } else if (keyCode == AKEYCODE_ENTER || keyCode == AKEYCODE_NUMPAD_ENTER) {
        ev.type = PLAT_EVENT_KEY_ENTER;
    } else if (keyCode == AKEYCODE_DPAD_LEFT) {
        ev.type = PLAT_EVENT_KEY_LEFT;
    } else if (keyCode == AKEYCODE_DPAD_RIGHT) {
        ev.type = PLAT_EVENT_KEY_RIGHT;
    }
    if (ev.type != PLAT_EVENT_NONE) {
        ime_queue_push(&ev);
    }
}

typedef struct {
    struct android_app *app;
    EGLDisplay display;
    EGLSurface surface;
    EGLContext context;
    int width;
    int height;
    int gl_ready;
    int quit_requested;

    NoteStore store;
    AppUI ui;
    int ui_initialized;
} AndroidState;

static double android_get_time_sec(void *userdata) {
    (void)userdata;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void android_request_quit(void *userdata) {
    AndroidState *st = (AndroidState *)userdata;
    if (st && st->app && st->app->activity) {
        ANativeActivity_finish(st->app->activity);
    }
}

static JNIEnv *jni_attach(JavaVM *vm, int *did_attach) {
    *did_attach = 0;
    if (!vm) return NULL;
    JNIEnv *env = NULL;
    jint res = (*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6);
    if (res == JNI_OK && env) {
        return env;
    }
    if (res == JNI_EDETACHED) {
        if ((*vm)->AttachCurrentThread(vm, &env, NULL) == JNI_OK && env) {
            *did_attach = 1;
            return env;
        }
    }
    return NULL;
}

static void jni_detach(JavaVM *vm, int did_attach) {
    if (did_attach && vm) {
        (*vm)->DetachCurrentThread(vm);
    }
}

static int jni_clear_exception(JNIEnv *env) {
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        return 1;
    }
    return 0;
}

static void android_show_keyboard(void *userdata, int show) {
    AndroidState *st = (AndroidState *)userdata;
    if (!st || !st->app || !st->app->activity) return;

    JavaVM *vm = st->app->activity->vm;
    int did_attach = 0;
    JNIEnv *env = jni_attach(vm, &did_attach);
    if (env) {
        jobject act = st->app->activity->clazz;
        jclass cls = (*env)->GetObjectClass(env, act);
        if (cls) {
            jmethodID mid = (*env)->GetMethodID(env, cls, "showKeyboard", "(Z)V");
            if (mid) {
                (*env)->CallVoidMethod(env, act, mid, show ? JNI_TRUE : JNI_FALSE);
            }
            (*env)->DeleteLocalRef(env, cls);
        }
        jni_clear_exception(env);
        jni_detach(vm, did_attach);
    }
}

static void android_get_internal_data_dir(struct android_app *app, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    out[0] = '\0';

    if (app && app->activity && app->activity->internalDataPath &&
        app->activity->internalDataPath[0]) {
        snprintf(out, out_sz, "%s", app->activity->internalDataPath);
        return;
    }

    if (app && app->activity && app->activity->vm && app->activity->clazz) {
        JavaVM *vm = app->activity->vm;
        int did_attach = 0;
        JNIEnv *env = jni_attach(vm, &did_attach);
        if (env) {
            jclass act_cls = (*env)->GetObjectClass(env, app->activity->clazz);
            if (act_cls && !jni_clear_exception(env)) {
                jmethodID get_files = (*env)->GetMethodID(env, act_cls, "getFilesDir",
                                                          "()Ljava/io/File;");
                if (get_files && !jni_clear_exception(env)) {
                    jobject file_obj = (*env)->CallObjectMethod(env, app->activity->clazz, get_files);
                    if (file_obj && !jni_clear_exception(env)) {
                        jclass file_cls = (*env)->GetObjectClass(env, file_obj);
                        if (file_cls && !jni_clear_exception(env)) {
                            jmethodID get_path = (*env)->GetMethodID(env, file_cls, "getAbsolutePath",
                                                                     "()Ljava/lang/String;");
                            if (get_path && !jni_clear_exception(env)) {
                                jstring path_str = (jstring)(*env)->CallObjectMethod(env, file_obj, get_path);
                                if (path_str && !jni_clear_exception(env)) {
                                    const char *utf = (*env)->GetStringUTFChars(env, path_str, NULL);
                                    if (utf) {
                                        snprintf(out, out_sz, "%s", utf);
                                        (*env)->ReleaseStringUTFChars(env, path_str, utf);
                                    }
                                    (*env)->DeleteLocalRef(env, path_str);
                                }
                            }
                            (*env)->DeleteLocalRef(env, file_cls);
                        }
                        (*env)->DeleteLocalRef(env, file_obj);
                    }
                }
                (*env)->DeleteLocalRef(env, act_cls);
            }
            jni_clear_exception(env);
            jni_detach(vm, did_attach);
        }
    }

    if (!out[0]) {
        snprintf(out, out_sz, "/data/local/tmp/skyrim_notes");
    }
}

static int android_key_to_unicode(struct android_app *app, int32_t keycode, int32_t meta) {
    if (!app || !app->activity || !app->activity->vm) return 0;
    JavaVM *vm = app->activity->vm;
    int did_attach = 0;
    JNIEnv *env = jni_attach(vm, &did_attach);
    if (!env) return 0;

    jint ch = 0;
    jclass ke_cls = (*env)->FindClass(env, "android/view/KeyEvent");
    if (ke_cls && !jni_clear_exception(env)) {
        jmethodID ctor = (*env)->GetMethodID(env, ke_cls, "<init>", "(II)V");
        if (ctor && !jni_clear_exception(env)) {
            jobject ke = (*env)->NewObject(env, ke_cls, ctor, AKEY_EVENT_ACTION_DOWN, keycode);
            if (ke && !jni_clear_exception(env)) {
                jmethodID get_uni = (*env)->GetMethodID(env, ke_cls, "getUnicodeChar", "(I)I");
                if (get_uni && !jni_clear_exception(env)) {
                    ch = (*env)->CallIntMethod(env, ke, get_uni, meta);
                    if (jni_clear_exception(env)) ch = 0;
                }
                (*env)->DeleteLocalRef(env, ke);
            }
        }
        (*env)->DeleteLocalRef(env, ke_cls);
    }
    jni_clear_exception(env);
    jni_detach(vm, did_attach);
    return (int)ch;
}

static void term_egl(AndroidState *st);

static int init_egl(AndroidState *st) {
    if (!st->app || !st->app->window) return -1;
    if (st->display != EGL_NO_DISPLAY || st->gl_ready) {
        term_egl(st);
    }

    const EGLint attribs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_BLUE_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_RED_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    const EGLint ctx_attribs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};

    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display == EGL_NO_DISPLAY) {
        LOGE("eglGetDisplay failed");
        return -1;
    }
    if (!eglInitialize(display, NULL, NULL)) {
        LOGE("eglInitialize failed");
        return -1;
    }

    EGLConfig config;
    EGLint num_configs = 0;
    if (!eglChooseConfig(display, attribs, &config, 1, &num_configs) || num_configs < 1) {
        LOGE("eglChooseConfig failed");
        eglTerminate(display);
        return -1;
    }

    EGLint format = 0;
    eglGetConfigAttrib(display, config, EGL_NATIVE_VISUAL_ID, &format);
    ANativeWindow_setBuffersGeometry(st->app->window, 0, 0, format);

    EGLSurface surface = eglCreateWindowSurface(display, config, st->app->window, NULL);
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctx_attribs);
    if (surface == EGL_NO_SURFACE || context == EGL_NO_CONTEXT) {
        LOGE("eglCreateWindowSurface/Context failed");
        if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
        if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
        eglTerminate(display);
        return -1;
    }

    if (!eglMakeCurrent(display, surface, surface, context)) {
        LOGE("eglMakeCurrent failed");
        eglDestroyContext(display, context);
        eglDestroySurface(display, surface);
        eglTerminate(display);
        return -1;
    }

    EGLint w = 0, h = 0;
    eglQuerySurface(display, surface, EGL_WIDTH, &w);
    eglQuerySurface(display, surface, EGL_HEIGHT, &h);
    if (w <= 0) w = ANativeWindow_getWidth(st->app->window);
    if (h <= 0) h = ANativeWindow_getHeight(st->app->window);
    if (w <= 0) w = 1;
    if (h <= 0) h = 1;

    st->display = display;
    st->surface = surface;
    st->context = context;
    st->width = w;
    st->height = h;

    if (renderer_init(w, h) != 0) {
        LOGE("renderer_init failed");
        term_egl(st);
        return -1;
    }
    st->gl_ready = 1;

    if (!st->ui_initialized) {
        PlatformHost host = {
            .show_keyboard = android_show_keyboard,
            .request_quit = android_request_quit,
            .get_time_sec = android_get_time_sec,
            .userdata = st
        };
        ui_init(&st->ui, &st->store, host, w, h);
        st->ui_initialized = 1;
    } else {
        ui_resize(&st->ui, w, h);
    }
    LOGI("EGL initialized %dx%d", w, h);
    return 0;
}

static void term_egl(AndroidState *st) {
    if (st->gl_ready) {
        renderer_destroy();
    }
    if (st->display != EGL_NO_DISPLAY) {
        eglMakeCurrent(st->display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (st->context != EGL_NO_CONTEXT) eglDestroyContext(st->display, st->context);
        if (st->surface != EGL_NO_SURFACE) eglDestroySurface(st->display, st->surface);
        eglTerminate(st->display);
    }
    st->display = EGL_NO_DISPLAY;
    st->surface = EGL_NO_SURFACE;
    st->context = EGL_NO_CONTEXT;
    st->gl_ready = 0;
}

static void on_app_cmd(struct android_app *app, int32_t cmd) {
    AndroidState *st = (AndroidState *)app->userData;
    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        if (app->window != NULL) {
            ANativeActivity_setWindowFlags(app->activity, 0, AWINDOW_FLAG_FULLSCREEN);
            init_egl(st);
        }
        break;
    case APP_CMD_GAINED_FOCUS:
        break;
    case APP_CMD_TERM_WINDOW:
        if (st->ui_initialized) ui_flush_save(&st->ui);
        term_egl(st);
        break;
    case APP_CMD_WINDOW_RESIZED:
    case APP_CMD_CONFIG_CHANGED:
    case APP_CMD_CONTENT_RECT_CHANGED:
        if (st->gl_ready && st->surface != EGL_NO_SURFACE) {
            EGLint w = 0, h = 0;
            eglQuerySurface(st->display, st->surface, EGL_WIDTH, &w);
            eglQuerySurface(st->display, st->surface, EGL_HEIGHT, &h);
            if (w > 0 && h > 0) {
                st->width = w;
                st->height = h;
                renderer_resize(w, h);
                if (st->ui_initialized) ui_resize(&st->ui, w, h);
            }
        }
        if (st->ui_initialized && st->height > 0) {
            float top = (float)app->contentRect.top;
            float bottom = 0.0f;
            if (app->contentRect.bottom > 0 && app->contentRect.bottom < st->height) {
                bottom = (float)(st->height - app->contentRect.bottom);
            }
            ui_set_insets(&st->ui, top, bottom);
        }
        break;
    case APP_CMD_LOST_FOCUS:
    case APP_CMD_PAUSE:
    case APP_CMD_SAVE_STATE:
        if (st->ui_initialized) ui_flush_save(&st->ui);
        break;
    default:
        break;
    }
}

static int32_t on_input_event(struct android_app *app, AInputEvent *ev) {
    AndroidState *st = (AndroidState *)app->userData;
    if (!st->ui_initialized) return 0;

    int32_t type = AInputEvent_getType(ev);
    if (type == AINPUT_EVENT_TYPE_MOTION) {
        if (AMotionEvent_getPointerCount(ev) < 1) return 0;
        int32_t action = AMotionEvent_getAction(ev) & AMOTION_EVENT_ACTION_MASK;
        float x = AMotionEvent_getX(ev, 0);
        float y = AMotionEvent_getY(ev, 0);
        PlatformEvent pe = {0};
        pe.x = x;
        pe.y = y;
        if (action == AMOTION_EVENT_ACTION_DOWN) {
            pe.type = PLAT_EVENT_POINTER_DOWN;
        } else if (action == AMOTION_EVENT_ACTION_MOVE) {
            pe.type = PLAT_EVENT_POINTER_MOVE;
        } else if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL) {
            pe.type = PLAT_EVENT_POINTER_UP;
        }
        if (pe.type != PLAT_EVENT_NONE) {
            ui_handle_event(&st->ui, &pe);
            return 1;
        }
    } else if (type == AINPUT_EVENT_TYPE_KEY) {
        int32_t action = AKeyEvent_getAction(ev);
        int32_t code = AKeyEvent_getKeyCode(ev);
        if (action == AKEY_EVENT_ACTION_DOWN) {
            PlatformEvent pe = {0};
            if (code == AKEYCODE_BACK) {
                pe.type = PLAT_EVENT_BACK_BUTTON;
                ui_handle_event(&st->ui, &pe);
                return 1;
            } else if (code == AKEYCODE_DEL) {
                pe.type = PLAT_EVENT_KEY_BACKSPACE;
                ui_handle_event(&st->ui, &pe);
                return 1;
            } else if (code == AKEYCODE_ENTER || code == AKEYCODE_NUMPAD_ENTER) {
                pe.type = PLAT_EVENT_KEY_ENTER;
                ui_handle_event(&st->ui, &pe);
                return 1;
            } else if (code == AKEYCODE_DPAD_LEFT) {
                pe.type = PLAT_EVENT_KEY_LEFT;
                ui_handle_event(&st->ui, &pe);
                return 1;
            } else if (code == AKEYCODE_DPAD_RIGHT) {
                pe.type = PLAT_EVENT_KEY_RIGHT;
                ui_handle_event(&st->ui, &pe);
                return 1;
            } else {
                int32_t meta = AKeyEvent_getMetaState(ev);
                int uni = android_key_to_unicode(app, code, meta);
                if (uni >= 32 && uni < 127) {
                    pe.type = PLAT_EVENT_TEXT_INPUT;
                    pe.text[0] = (char)uni;
                    pe.text[1] = '\0';
                    ui_handle_event(&st->ui, &pe);
                    return 1;
                }
            }
        }
    }
    return 0;
}

void android_main(struct android_app *app) {
    AndroidState st;
    memset(&st, 0, sizeof(st));
    st.app = app;
    st.display = EGL_NO_DISPLAY;
    st.surface = EGL_NO_SURFACE;
    st.context = EGL_NO_CONTEXT;

    app->userData = &st;
    app->onAppCmd = on_app_cmd;
    app->onInputEvent = on_input_event;

    char data_dir[NOTE_PATH_MAX];
    android_get_internal_data_dir(app, data_dir, sizeof(data_dir));
    if (notes_store_init(&st.store, data_dir) != 0) {
        LOGE("notes_store_init failed for dir: %s", data_dir);
    }

    double last_t = android_get_time_sec(&st);

    pthread_mutex_lock(&g_ime_queue.lock);
    g_ime_queue.looper = app->looper;
    g_ime_queue.head = 0;
    g_ime_queue.tail = 0;
    pthread_mutex_unlock(&g_ime_queue.lock);

    while (!st.quit_requested) {
        int events = 0;
        struct android_poll_source *source = NULL;
        while (ALooper_pollOnce(st.gl_ready ? 16 : -1, NULL, &events, (void **)&source) >= 0) {
            if (source) source->process(app, source);
            if (app->destroyRequested) {
                st.quit_requested = 1;
                break;
            }
        }
        if (st.quit_requested) break;

        if (st.ui_initialized) {
            PlatformEvent ime_ev;
            while (ime_queue_pop(&ime_ev)) {
                ui_handle_event(&st.ui, &ime_ev);
            }
        }

        if (st.gl_ready && st.ui_initialized) {
            double now = android_get_time_sec(&st);
            float dt = (float)(now - last_t);
            last_t = now;
            if (dt > 0.1f) dt = 0.1f;
            ui_update(&st.ui, dt, now);
            ui_render(&st.ui);
            if (!eglSwapBuffers(st.display, st.surface)) {
                EGLint err = eglGetError();
                if (err == EGL_CONTEXT_LOST || err == EGL_BAD_SURFACE) {
                    LOGE("eglSwapBuffers error 0x%x, reinitializing EGL", err);
                    term_egl(&st);
                    if (app->window != NULL) {
                        init_egl(&st);
                    }
                }
            }
        }
    }

    pthread_mutex_lock(&g_ime_queue.lock);
    g_ime_queue.looper = NULL;
    pthread_mutex_unlock(&g_ime_queue.lock);

    if (st.ui_initialized) ui_free(&st.ui);
    notes_store_free(&st.store);
    term_egl(&st);
}
