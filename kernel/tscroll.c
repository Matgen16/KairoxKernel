#include "term.h"

static void clear_line(tscroll_t *t, int i)
{
    for (int c = 0; c <= TS_COLS; c++) t->line[i][c] = 0;
}

void ts_init(tscroll_t *t)
{
    t->head = 0; t->col = 0; t->count = 1; t->esc = 0; t->version = 1; t->newlines = 0;
    clear_line(t, 0);
}

static void newline(tscroll_t *t)
{
    t->head = (t->head + 1) % TS_LINES;
    clear_line(t, t->head);
    t->col = 0;
    t->newlines++;
    if (t->count < TS_LINES) t->count++;
}

void ts_putc(tscroll_t *t, char c)
{

    if (t->esc == 1) { t->esc = (c == '[') ? 2 : 0; return; }
    if (t->esc == 2) { if (c >= '@' && c <= '~') t->esc = 0; return; }
    if (c == 0x1B) { t->esc = 1; return; }

    if (c == '\r') return;
    t->version++;
    if (c == '\n') { newline(t); return; }
    if (c == '\b') { if (t->col > 0) { t->col--; t->line[t->head][t->col] = 0; } return; }
    if (c == '\t') { do { ts_putc(t, ' '); } while (t->col % 4); return; }
    if (c < 32 || c > 126) c = '?';
    if (t->col >= TS_COLS) newline(t);
    t->line[t->head][t->col++] = c;
}

void ts_puts(tscroll_t *t, const char *s)
{
    for (; *s; s++) ts_putc(t, *s);
}

const char *ts_line(const tscroll_t *t, int back)
{
    if (back < 0 || back >= t->count) return 0;
    return t->line[(t->head - back + TS_LINES * 2) % TS_LINES];
}
