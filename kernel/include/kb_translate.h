#ifndef PAVANOS_KB_TRANSLATE_H
#define PAVANOS_KB_TRANSLATE_H

#include <stdbool.h>
#include <stdint.h>

enum kb_event_kind {
    KB_EVENT_NONE = 0,
    KB_EVENT_CHAR,
    KB_EVENT_ENTER,
    KB_EVENT_BACKSPACE,
    KB_EVENT_TAB,
};

struct kb_event {
    enum kb_event_kind kind;
    char ch;
};

struct kb_state {
    bool left_shift;
    bool right_shift;
    bool ctrl;
    bool alt;
    bool caps_lock;
    bool extended;
};

/*
 * Translate one scancode of the PS/2 set 1 (US layout).
 * Returns true when the scancode produced an event. Modifier and release
 * scancodes update *state and return false.
 */
bool kb_translate(uint8_t scancode, struct kb_state *state, struct kb_event *event);

#endif
