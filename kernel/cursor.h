#ifndef CURSOR_H
#define CURSOR_H

#include <stdint.h>

typedef enum {
    CURSOR_ARROW = 0,
    CURSOR_CARET,
    CURSOR_HAND,
    CURSOR_BUSY,
    CURSOR_SHAPE_COUNT
} cursor_shape_t;

void cursor_init(void);

int  cursor_available(void);

void cursor_show(void);
void cursor_hide(void);
void cursor_set_shape(cursor_shape_t shape);

void cursor_move(int x, int y);

void cursor_guard_begin(int x, int y, int w, int h);
void cursor_guard_end(void);

#endif
