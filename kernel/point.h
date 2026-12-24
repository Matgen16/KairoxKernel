#ifndef POINT_H
#define POINT_H

#include <stdint.h>
#include "input.h"

#define PT_APPEND   0
#define PT_REPLACE  1
#define PT_RUN      2

void point_init(void (*run_line)(const char *text, int mode), int (*file_exists)(const char *name));

void point_service(void);

int  point_key_hook(const key_event_t *ev);

int  point_menu_open(void);
int  point_hint_active(void);
int  point_selection_active(void);

#endif
