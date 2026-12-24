#ifndef INPUT_H
#define INPUT_H

#include <stdint.h>

#define MOD_SHIFT 0x01
#define MOD_CTRL  0x02
#define MOD_ALT   0x04
#define MOD_CAPS  0x08

#define KEY_NONE      0
#define KEY_BACKSPACE '\b'
#define KEY_TAB       '\t'
#define KEY_ENTER     '\n'
#define KEY_ESC       27
#define KEY_SPACE     ' '

#define KEY_F1        0x101
#define KEY_F12       0x10C
#define KEY_UP        0x110
#define KEY_DOWN      0x111
#define KEY_LEFT      0x112
#define KEY_RIGHT     0x113
#define KEY_HOME      0x114
#define KEY_END       0x115
#define KEY_PAGEUP    0x116
#define KEY_PAGEDOWN  0x117
#define KEY_INSERT    0x118
#define KEY_DELETE    0x119
#define KEY_LSHIFT    0x120
#define KEY_RSHIFT    0x121
#define KEY_LCTRL     0x122
#define KEY_RCTRL     0x123
#define KEY_LALT      0x124
#define KEY_RALT      0x125
#define KEY_CAPSLOCK  0x126

typedef struct {
    uint16_t key;
    uint8_t  mods;
    uint8_t  pressed;
    uint8_t  repeat;
    char     text;
} key_event_t;

#define MOUSE_BTN_LEFT   0x01
#define MOUSE_BTN_RIGHT  0x02
#define MOUSE_BTN_MIDDLE 0x04

#define MOUSE_EV_MOVE    0
#define MOUSE_EV_BUTTON  1
#define MOUSE_EV_WHEEL   2

typedef struct {
    uint8_t  type;
    uint8_t  buttons;
    uint8_t  changed;
    int8_t   wheel;
    int16_t  x, y;
} mouse_event_t;

#endif
