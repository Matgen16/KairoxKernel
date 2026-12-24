#ifndef MOUSE_H
#define MOUSE_H

#include "input.h"

int  mouse_init(void);
int  mouse_present(void);
int  mouse_has_wheel(void);

void mouse_handler(void);

void mouse_usb_attach(void);
int  mouse_usb_present(void);
int  mouse_ps2_present(void);

void mouse_get_state(int *x, int *y, uint8_t *buttons);

int  mouse_poll_event(mouse_event_t *out);
void mouse_wait_event(mouse_event_t *out);

void mouse_push_motion(int dx, int dy, uint8_t buttons, int wheel);

#endif
