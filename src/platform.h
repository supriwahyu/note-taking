#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdint.h>

typedef enum {
    PLAT_EVENT_NONE = 0,
    PLAT_EVENT_POINTER_DOWN,
    PLAT_EVENT_POINTER_MOVE,
    PLAT_EVENT_POINTER_UP,
    PLAT_EVENT_SCROLL,
    PLAT_EVENT_TEXT_INPUT,
    PLAT_EVENT_KEY_BACKSPACE,
    PLAT_EVENT_KEY_ENTER,
    PLAT_EVENT_KEY_LEFT,
    PLAT_EVENT_KEY_RIGHT,
    PLAT_EVENT_KEY_UP,
    PLAT_EVENT_KEY_DOWN,
    PLAT_EVENT_KEY_HOME,
    PLAT_EVENT_KEY_END,
    PLAT_EVENT_BACK_BUTTON
} PlatformEventType;

typedef struct {
    PlatformEventType type;
    float x;
    float y;
    float dy;
    char text[32]; /* UTF-8 text for PLAT_EVENT_TEXT_INPUT */
} PlatformEvent;

typedef struct {
    void (*show_keyboard)(void *userdata, int show);
    void (*request_quit)(void *userdata);
    double (*get_time_sec)(void *userdata);
    void *userdata;
} PlatformHost;

#endif /* PLATFORM_H */
