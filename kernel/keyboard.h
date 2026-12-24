#ifndef KEYBOARD_H
#define KEYBOARD_H

#include "input.h"

void keyboard_init(void);
void keyboard_drain(void);
void keyboard_handler(void);

int  keyboard_poll_event(key_event_t *out);
void keyboard_wait_event(key_event_t *out);

void keyboard_push_event(const key_event_t *ev);

void keyboard_set_grab(int on);
int  keyboard_grabbed(void);

void keyboard_set_key_hook(int (*hook)(const key_event_t *ev));
void keyboard_set_idle_hook(void (*hook)(void));

int keyboard_available(void);

void keyboard_push_char(char c);

char keyboard_getchar(void);

#endif
