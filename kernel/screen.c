#include "screen.h"
#include "glyph.h"
#include "gfx.h"
#include "io.h"

#pragma GCC optimize ("O2", "no-tree-vectorize", "no-tree-slp-vectorize", "no-tree-loop-distribute-patterns")

const theme_t theme_default = {
    .ansi = {
        0x000000, 0x0000AA, 0x00AA00, 0x00AAAA,
        0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
        0x555555, 0x5555FF, 0x55FF55, 0x55FFFF,
        0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
    },
    .fg = 0xAAAAAA,
    .bg = 0x000000,
};

static const theme_t *theme = &theme_default;

const theme_t *theme_get(void) { return theme; }
void theme_set(const theme_t *t) { theme = t ? t : &theme_default; }

#define STYLE_CURSOR   0x80u
#define FRONT_INVALID  0x80000000u

static cell_t  back[SCREEN_MAX_COLS * SCREEN_MAX_ROWS];
static cell_t  front[SCREEN_MAX_COLS * SCREEN_MAX_ROWS];
static uint8_t dirty[SCREEN_MAX_ROWS];

static uint32_t cols = 0, rows = 0;
static int      active = 0;

static int cur_row = -1, cur_col = -1, cur_visible = 0;

static screen_stats_t stats;

int      screen_active(void) { return active; }
uint32_t screen_cols(void)   { return cols; }
uint32_t screen_rows(void)   { return rows; }

static inline uint32_t eff_fg(const cell_t *c)
{
    return (CELL_STYLE(*c) & STYLE_REVERSE) ? CELL_RGB(c->bg) : CELL_RGB(c->fg);
}

static inline uint32_t eff_bg(const cell_t *c)
{
    return (CELL_STYLE(*c) & STYLE_REVERSE) ? CELL_RGB(c->fg) : CELL_RGB(c->bg);
}

static inline int has_underline(const cell_t *c)
{
    return (CELL_STYLE(*c) & (STYLE_UNDERLINE | STYLE_CURSOR)) != 0;
}

static int same_pixels(const cell_t *a, const cell_t *b)
{
    if (b->bg & FRONT_INVALID) return 0;
    if (a->cp == b->cp && a->fg == b->fg && a->bg == b->bg) return 1;
    if (eff_bg(a) != eff_bg(b)) return 0;

    const uint8_t *ga = glyph_for(a->cp);
    const uint8_t *gb = glyph_for(b->cp);
    int blank_a = glyph_is_blank(ga), blank_b = glyph_is_blank(gb);
    int ul_a = has_underline(a), ul_b = has_underline(b);

    if (ul_a != ul_b) return 0;
    if (blank_a && blank_b) return !ul_a || eff_fg(a) == eff_fg(b);
    if (blank_a != blank_b) return 0;
    return ga == gb && eff_fg(a) == eff_fg(b) &&
           ((CELL_STYLE(*a) ^ CELL_STYLE(*b)) & STYLE_BOLD) == 0;
}

static inline cell_t effective(uint32_t r, uint32_t c)
{
    cell_t e = back[r * cols + c];
    if (cur_visible && (int)r == cur_row && (int)c == cur_col) e.fg |= (uint32_t)STYLE_CURSOR << 24;
    return e;
}

static void paint(uint32_t r, uint32_t c, const cell_t *e)
{
    uint8_t  st = CELL_STYLE(*e);
    uint32_t fg = eff_fg(e), bg = eff_bg(e);

    const uint8_t *g = glyph_for(e->cp);
    uint8_t bits[GLYPH_HEIGHT];
    for (int i = 0; i < GLYPH_HEIGHT; i++) {
        uint8_t b = g[i];
        if (st & STYLE_BOLD) b |= (uint8_t)(b >> 1);
        bits[i] = b;
    }
    if (st & (STYLE_UNDERLINE | STYLE_CURSOR)) bits[GLYPH_HEIGHT - 1] = 0xFF;

    gfx_draw_glyph8x16(c * GLYPH_WIDTH, r * GLYPH_HEIGHT, bits, gfx_rgb_to_raw(fg), gfx_rgb_to_raw(bg));
}

static void invalidate_front(void)
{
    for (uint32_t i = 0; i < cols * rows; i++) {
        front[i].cp = 0;
        front[i].fg = 0;
        front[i].bg = FRONT_INVALID;
    }
    for (uint32_t r = 0; r < rows; r++) dirty[r] = 1;
}

int screen_init(void)
{
    if (!gfx_available()) { active = 0; cols = rows = 0; return 0; }

    glyph_init();

    gfx_info_t gi;
    gfx_get_info(&gi);
    uint32_t c = gi.width / GLYPH_WIDTH;
    uint32_t r = gi.height / GLYPH_HEIGHT;
    if (c > SCREEN_MAX_COLS) c = SCREEN_MAX_COLS;
    if (r > SCREEN_MAX_ROWS) r = SCREEN_MAX_ROWS;
    if (c < 1 || r < 1) { active = 0; return 0; }
    cols = c;
    rows = r;
    active = 1;

    gfx_fillrect(0, 0, gi.width, gi.height, theme->bg);

    cur_row = cur_col = -1;
    cur_visible = 0;

    cell_t blank = cell_make(' ', theme->fg, theme->bg, 0);
    for (uint32_t i = 0; i < cols * rows; i++) back[i] = blank;
    invalidate_front();
    screen_present();
    return 1;
}

cell_t screen_get(uint32_t row, uint32_t col)
{
    if (!active || row >= rows || col >= cols) return cell_make(' ', 0, 0, 0);
    return back[row * cols + col];
}

void screen_put(uint32_t row, uint32_t col, cell_t c)
{
    if (!active || row >= rows || col >= cols) return;
    c.fg &= 0x7FFFFFFFu;
    c.bg &= 0x00FFFFFFu;
    back[row * cols + col] = c;
    dirty[row] = 1;
}

void screen_fill(uint32_t row, uint32_t col, uint32_t nrows, uint32_t ncols, cell_t c)
{
    if (!active || row >= rows || col >= cols) return;
    if (row + nrows > rows) nrows = rows - row;
    if (col + ncols > cols) ncols = cols - col;
    for (uint32_t r = row; r < row + nrows; r++)
        for (uint32_t k = col; k < col + ncols; k++)
            screen_put(r, k, c);
}

void screen_clear(cell_t blank)
{
    screen_fill(0, 0, rows, cols, blank);
}

void screen_scroll_up(uint32_t top, uint32_t bottom, uint32_t n, cell_t blank)
{
    if (!active) return;
    if (bottom > rows) bottom = rows;
    if (top >= bottom || n == 0) return;
    if (n > bottom - top) n = bottom - top;

    for (uint32_t r = top; r + n < bottom; r++) {
        for (uint32_t k = 0; k < cols; k++) back[r * cols + k] = back[(r + n) * cols + k];
        dirty[r] = 1;
    }
    for (uint32_t r = bottom - n; r < bottom; r++) screen_fill(r, 0, 1, cols, blank);
}

uint32_t screen_puts(uint32_t row, uint32_t col, const char *utf8, uint32_t fg, uint32_t bg, uint8_t style)
{
    uint32_t n = 0;
    for (;;) {
        uint32_t cp = utf8_next(&utf8);
        if (!cp || col + n >= cols) break;
        screen_put(row, col + n, cell_make(cp, fg, bg, style));
        n++;
    }
    return n;
}

void screen_set_cursor(int row, int col, int visible)
{
    if (!active) return;

    if (cur_row >= 0 && (uint32_t)cur_row < rows) dirty[cur_row] = 1;
    cur_row = row;
    cur_col = col;
    cur_visible = visible && row >= 0 && col >= 0 && (uint32_t)row < rows && (uint32_t)col < cols;
    if (cur_visible) dirty[row] = 1;
}

uint32_t screen_present(void)
{
    stats.rows_scanned = stats.cells_compared = stats.cells_painted = 0;
    if (!active) return 0;

    for (uint32_t r = 0; r < rows; r++) {
        if (!dirty[r]) continue;
        dirty[r] = 0;
        stats.rows_scanned++;

        for (uint32_t c = 0; c < cols; c++) {
            cell_t want = effective(r, c);
            stats.cells_compared++;
            if (same_pixels(&want, &front[r * cols + c])) {
                front[r * cols + c] = want;
                continue;
            }

            uint64_t f = irq_save();
            want = effective(r, c);
            paint(r, c, &want);
            front[r * cols + c] = want;
            irq_restore(f);
            stats.cells_painted++;
        }
    }

    if (stats.cells_painted) {
        stats.frames++;
        stats.total_painted += stats.cells_painted;
    }
    return stats.cells_painted;
}

void screen_invalidate(void)
{
    if (!active) return;
    invalidate_front();
}

void screen_get_stats(screen_stats_t *out)
{

    out->rows_scanned   = stats.rows_scanned;
    out->cells_compared = stats.cells_compared;
    out->cells_painted  = stats.cells_painted;
    out->frames         = stats.frames;
    out->total_painted  = stats.total_painted;
}
