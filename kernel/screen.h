#ifndef SCREEN_H
#define SCREEN_H

#include <stdint.h>

#define STYLE_BOLD       0x01
#define STYLE_UNDERLINE  0x02
#define STYLE_REVERSE    0x04

typedef struct {
    uint32_t cp;
    uint32_t fg;
    uint32_t bg;
} cell_t;

#define CELL_RGB(v)    ((v) & 0x00FFFFFFu)
#define CELL_STYLE(c)  ((uint8_t)((c).fg >> 24))

static inline cell_t cell_make(uint32_t cp, uint32_t fg_rgb, uint32_t bg_rgb, uint8_t style)
{
    cell_t c;
    c.cp = cp;
    c.fg = CELL_RGB(fg_rgb) | ((uint32_t)(style & 0x7F) << 24);
    c.bg = CELL_RGB(bg_rgb);
    return c;
}

typedef struct {
    uint32_t ansi[16];
    uint32_t fg;
    uint32_t bg;
} theme_t;

extern const theme_t theme_default;
const theme_t *theme_get(void);
void theme_set(const theme_t *t);

#define SCREEN_MAX_COLS 256
#define SCREEN_MAX_ROWS 128

int      screen_init(void);
int      screen_active(void);
uint32_t screen_cols(void);
uint32_t screen_rows(void);

cell_t   screen_get(uint32_t row, uint32_t col);
void     screen_put(uint32_t row, uint32_t col, cell_t c);
void     screen_fill(uint32_t row, uint32_t col, uint32_t rows, uint32_t cols, cell_t c);
void     screen_clear(cell_t blank);

void     screen_scroll_up(uint32_t top, uint32_t bottom, uint32_t n, cell_t blank);

uint32_t screen_puts(uint32_t row, uint32_t col, const char *utf8, uint32_t fg, uint32_t bg, uint8_t style);

void     screen_set_cursor(int row, int col, int visible);

uint32_t screen_present(void);

void     screen_invalidate(void);

typedef struct {
    uint32_t rows_scanned;
    uint32_t cells_compared;
    uint32_t cells_painted;
    uint64_t frames;
    uint64_t total_painted;
} screen_stats_t;

void     screen_get_stats(screen_stats_t *out);

#endif
