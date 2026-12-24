#ifndef EDBUF_H
#define EDBUF_H

#include <stdint.h>

#define EDBUF_MAX 16384
#define EDBUF_TAB 4

typedef struct {
    char text[EDBUF_MAX];
    int  len;
    int  cur;
    int  want_col;
    int  dirty;
} edbuf_t;

void edbuf_init(edbuf_t *b);

int  edbuf_load(edbuf_t *b, const char *data, int len);

int  edbuf_insert(edbuf_t *b, char c);
int  edbuf_tab(edbuf_t *b);
int  edbuf_backspace(edbuf_t *b);
int  edbuf_delete(edbuf_t *b);

void edbuf_left(edbuf_t *b);
void edbuf_right(edbuf_t *b);
void edbuf_up(edbuf_t *b);
void edbuf_down(edbuf_t *b);
void edbuf_home(edbuf_t *b);
void edbuf_end(edbuf_t *b);
void edbuf_page(edbuf_t *b, int lines);

int  edbuf_line_count(const edbuf_t *b);
void edbuf_cursor_pos(const edbuf_t *b, int *line, int *col);
int  edbuf_line_start(const edbuf_t *b, int line);
int  edbuf_line_len(const edbuf_t *b, int line);
void edbuf_goto(edbuf_t *b, int line, int col);

void edbuf_mark_clean(edbuf_t *b);

#endif
