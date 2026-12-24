#ifndef TERM_H
#define TERM_H

#include <stdint.h>

void term_open(void);
void term_task(void);

#define TS_LINES 200
#define TS_COLS  120

typedef struct {
    char     line[TS_LINES][TS_COLS + 1];
    int      head;
    int      col;
    int      count;
    int      esc;
    uint32_t version;
    uint32_t newlines;
} tscroll_t;

void ts_init(tscroll_t *t);
void ts_putc(tscroll_t *t, char c);
void ts_puts(tscroll_t *t, const char *s);

const char *ts_line(const tscroll_t *t, int back);

#endif
