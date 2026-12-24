#include "cursor.h"
#include "gfx.h"
#include "io.h"

#define CUR_MAX_W 16
#define CUR_MAX_H 20

typedef struct {
    const char *const *rows;
    int w, h;
    int hx, hy;
} shape_def_t;

static const char *const spr_arrow[] = {
    "X",
    "XX",
    "XoX",
    "XooX",
    "XoooX",
    "XooooX",
    "XoooooX",
    "XooooooX",
    "XoooooooX",
    "XooooooooX",
    "XoooooXXXXXX",
    "XooXooX",
    "XoX XooX",
    "XX  XooX",
    "X    XooX",
    "     XooX",
    "      XooX",
    "      XooX",
    "       XX",
};

static const char *const spr_caret[] = {
    "XXXXXXX",
    "XooXooX",
    "XXXoXXX",
    "  XoX  ",
    "  XoX  ",
    "  XoX  ",
    "  XoX  ",
    "  XoX  ",
    "  XoX  ",
    "  XoX  ",
    "  XoX  ",
    "  XoX  ",
    "XXXoXXX",
    "XooXooX",
    "XXXXXXX",
};

static const char *const spr_hand[] = {
    "    XX",
    "   XooX",
    "   XooX",
    "   XooX",
    "   XooXXX",
    "   XooXooXXX",
    "XX XooXooXooX",
    "XooXooooooooX",
    " XooooooooooX",
    "  XoooooooooX",
    "  XoooooooooX",
    "   XooooooooX",
    "    XoooooooX",
    "    XooooooX",
    "    XXXXXXXX",
};

static const char *const spr_busy[] = {
    "XXXXXXXXXXX",
    "XoooooooooX",
    " XoooooooX",
    "  XoooooX",
    "   XoooX",
    "    XoX",
    "     X",
    "    XoX",
    "   XoooX",
    "  XoooooX",
    " XoooooooX",
    "XoooooooooX",
    "XXXXXXXXXXX",
};

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))
static const shape_def_t shapes[CURSOR_SHAPE_COUNT] = {
    [CURSOR_ARROW] = { spr_arrow, 12, N(spr_arrow), 0, 0 },
    [CURSOR_CARET] = { spr_caret,  7, N(spr_caret), 3, 7 },
    [CURSOR_HAND]  = { spr_hand,  13, N(spr_hand),  4, 0 },
    [CURSOR_BUSY]  = { spr_busy,  11, N(spr_busy),  5, 6 },
};

static int      ready   = 0;
static int      shown   = 0;
static int      busy    = 0;
static uint32_t scr_w, scr_h;

static int      cx, cy;
static cursor_shape_t shape = CURSOR_ARROW;

static int      drawn = 0;
static int      last_x, last_y;
static cursor_shape_t last_shape;
static int      rx, ry, rw, rh;
static uint32_t under[CUR_MAX_W * CUR_MAX_H];

static uint32_t col_black, col_white;

void cursor_init(void)
{
    if (!gfx_available()) { ready = 0; return; }
    gfx_info_t gi;
    gfx_get_info(&gi);
    scr_w = gi.width;
    scr_h = gi.height;
    col_black = gfx_rgb_to_raw(0x000000);
    col_white = gfx_rgb_to_raw(0xFFFFFF);
    cx = (int)(scr_w / 2);
    cy = (int)(scr_h / 2);
    ready = 1;
}

int cursor_available(void) { return ready; }

static void lift(void)
{
    if (!drawn) return;
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++)
            gfx_write_raw((uint32_t)(rx + x), (uint32_t)(ry + y), under[y * CUR_MAX_W + x]);
    drawn = 0;
}

static void put_down(void)
{
    const shape_def_t *s = &shapes[shape];
    int sx = cx - s->hx, sy = cy - s->hy;
    int x0 = sx < 0 ? 0 : sx;
    int y0 = sy < 0 ? 0 : sy;
    int x1 = sx + s->w; if (x1 > (int)scr_w) x1 = (int)scr_w;
    int y1 = sy + s->h; if (y1 > (int)scr_h) y1 = (int)scr_h;
    if (x1 <= x0 || y1 <= y0) return;

    rx = x0; ry = y0; rw = x1 - x0; rh = y1 - y0;

    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++)
            under[y * CUR_MAX_W + x] = gfx_read_raw((uint32_t)(rx + x), (uint32_t)(ry + y));

    for (int y = y0; y < y1; y++) {
        const char *row = s->rows[y - sy];
        int len = 0;
        while (row[len]) len++;
        for (int x = x0; x < x1; x++) {
            int col = x - sx;
            if (col >= len) break;
            char ch = row[col];
            if (ch == 'X')      gfx_write_raw((uint32_t)x, (uint32_t)y, col_black);
            else if (ch == 'o') gfx_write_raw((uint32_t)x, (uint32_t)y, col_white);
        }
    }

    drawn = 1;
    last_x = cx; last_y = cy; last_shape = shape;
}

static void refresh(void)
{
    if (!ready || busy) return;
    if (!shown) { lift(); return; }
    if (drawn && last_x == cx && last_y == cy && last_shape == shape) return;
    lift();
    put_down();
}

void cursor_show(void)
{
    uint64_t f = irq_save();
    shown = 1;
    refresh();
    irq_restore(f);
}

void cursor_hide(void)
{
    uint64_t f = irq_save();
    shown = 0;
    refresh();
    irq_restore(f);
}

void cursor_set_shape(cursor_shape_t s)
{
    if ((int)s < 0 || s >= CURSOR_SHAPE_COUNT) return;
    uint64_t f = irq_save();
    shape = s;
    refresh();
    irq_restore(f);
}

void cursor_move(int x, int y)
{
    uint64_t f = irq_save();
    cx = x;
    cy = y;
    refresh();
    irq_restore(f);
}

void cursor_guard_begin(int x, int y, int w, int h)
{
    uint64_t f = irq_save();
    busy++;
    if (drawn && x < rx + rw && x + w > rx && y < ry + rh && y + h > ry) {
        lift();
    }
    irq_restore(f);
}

void cursor_guard_end(void)
{
    uint64_t f = irq_save();
    if (busy > 0) busy--;
    refresh();
    irq_restore(f);
}
