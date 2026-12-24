#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "win.h"
#include "wm.h"
#include "screen.h"
#include "glyph.h"
#include "gfx.h"
#include "cursor.h"
#include "keyboard.h"
#include "mouse.h"
#include "tty.h"

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

#define FW 645
#define FH 405
static uint32_t fb[FW * FH];
static int draw_calls = 0;

int  gfx_available(void) { return 1; }
void gfx_get_info(gfx_info_t *o) { memset(o, 0, sizeof *o); o->width = FW; o->height = FH; o->bpp = 32; }
uint32_t gfx_rgb_to_raw(uint32_t rgb) { return rgb; }
void gfx_fillrect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb)
{
    for (uint32_t j = y; j < y + h && j < FH; j++) for (uint32_t i = x; i < x + w && i < FW; i++) fb[j * FW + i] = rgb;
}
void gfx_draw_glyph8x16(uint32_t x, uint32_t y, const uint8_t rows[16], uint32_t fg, uint32_t bg)
{
    draw_calls++;
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 8; c++)
            fb[(y + r) * FW + x + c] = (rows[r] & (0x80 >> c)) ? fg : bg;
}

static uint64_t fake_ms = 0;
uint64_t pit_get_millis(void) { return fake_ms; }
void *kmalloc(size_t n) { return malloc(n); }
void  kfree(void *p) { free(p); }

static int deferred = 0, grab = 0, shape = CURSOR_ARROW, shape_calls = 0;
void tty_set_deferred(int on) { deferred = on; }
void keyboard_set_grab(int on) { grab = on; }
void cursor_set_shape(cursor_shape_t s) { shape = s; shape_calls++; }

static key_event_t   kq[256]; static int kq_h = 0, kq_t = 0;
static mouse_event_t mq[256]; static int mq_h = 0, mq_t = 0;
int keyboard_poll_event(key_event_t *o) { if (kq_t == kq_h) return 0; *o = kq[kq_t++]; return 1; }
int mouse_poll_event(mouse_event_t *o)  { if (mq_t == mq_h) return 0; *o = mq[mq_t++]; return 1; }

static uint8_t held = 0;
static void key(uint16_t k, uint8_t mods, int pressed)
{
    key_event_t e; memset(&e, 0, sizeof e);
    e.key = k; e.mods = mods; e.pressed = (uint8_t)pressed;
    if (!mods && pressed && k >= 0x20 && k < 0x7F) e.text = (char)k;
    kq[kq_h++ & 255] = e;
}

static void mouse(int type, int col, int row, uint8_t buttons, uint8_t changed)
{
    mouse_event_t e; memset(&e, 0, sizeof e);
    e.type = (uint8_t)type; e.x = (int16_t)(col * 8 + 3); e.y = (int16_t)(row * 16 + 5);
    e.buttons = buttons; e.changed = changed;
    mq[mq_h++ & 255] = e;
}
static void press(int col, int row)   { held = MOUSE_BTN_LEFT; mouse(MOUSE_EV_BUTTON, col, row, held, MOUSE_BTN_LEFT); }
static void release(int col, int row) { held = 0; mouse(MOUSE_EV_BUTTON, col, row, 0, MOUSE_BTN_LEFT); }

static int put_text(int task, int h, int row, int col, const char *s, uint32_t fg, uint32_t bg)
{
    win_put_t p; memset(&p, 0, sizeof p);
    p.row = row; p.col = col; p.fg = fg; p.bg = bg; p.flags = WIN_PUT_TEXT; p.len = (uint32_t)strlen(s);
    return win_put(task, h, &p, s);
}

static int next_ev(int task, win_event_t *e) { return win_event_next(task, e); }

static int drain(int task)
{
    win_event_t e; int n = 0;
    while (win_event_next(task, &e) == 1) n++;
    return n;
}

static void fresh_console(void)
{

    cell_t blank = cell_make(' ', 0xAAAAAA, 0, 0);
    screen_clear(blank);
    screen_puts(0, 0, "Shell>ls", 0xAAAAAA, 0, 0);
    screen_puts(3, 10, "hello console", 0x55FF55, 0, STYLE_BOLD);
    screen_present();
}

int main(void)
{
    CHECK(screen_init());
    uint32_t SC = screen_cols(), SR = screen_rows();
    CHECK(SC == 80 && SR == 25);

    printf("create and draw\n");
    fresh_console();
    CHECK(win_count() == 0);
    CHECK(win_event_next(1, &(win_event_t){0}) == -1);
    int h = win_create(1, "demo", 0);
    CHECK(h > 0);
    CHECK(win_count() == 1);
    CHECK(deferred == 1 && grab == 1);
    win_size_t sz;
    CHECK(win_size(1, h, &sz) == 0);
    CHECK(sz.cols == SC - 2 && sz.rows == SR - 3 && sz.cell_w == 8 && sz.cell_h == 16 && sz.x == 1 && sz.y == 1 && sz.focused == 1);
    uint32_t OX = sz.x, OY = sz.y, WC = sz.cols;
    CHECK(screen_get(0, 0).cp == ' ');
    CHECK(screen_get(3, 10).cp == ' ');

    win_event_t ev;
    CHECK(next_ev(1, &ev) == 1 && ev.type == WIN_EV_FOCUS && ev.x == 1 && ev.win == (uint32_t)h);
    CHECK(next_ev(1, &ev) == 0);

    CHECK(put_text(1, h, 2, 4, "caf\xC3\xA9 \xE2\x94\x82", 0xFF0000, 0x000080) == 6);
    CHECK(screen_get(OY+2, OX+4).cp == ' ');
    int painted = win_flush(1, h);
    CHECK(painted > 0);
    CHECK(screen_get(OY+2, OX+4).cp == 'c' && screen_get(OY+2, OX+7).cp == 0xE9 && screen_get(OY+2, OX+9).cp == 0x2502);
    CHECK(CELL_RGB(screen_get(OY+2, OX+4).fg) == 0xFF0000 && CELL_RGB(screen_get(OY+2, OX+4).bg) == 0x000080);
    CHECK(win_flush(1, h) == 0);

    CHECK(put_text(1, h, 5, (int)WC - 3, "abcdef", 0xFFFFFF, 0) == 3);
    CHECK(put_text(1, h, 5, (int)WC + 5, "zzz", 0xFFFFFF, 0) == 0);
    CHECK(put_text(1, h, (int)SR + 2, 0, "zzz", 0xFFFFFF, 0) == 0);
    CHECK(put_text(1, h, -1, 0, "zzz", 0xFFFFFF, 0) == -1);
    win_flush(1, h);
    CHECK(screen_get(OY+5, OX+WC - 1).cp == 'c');
    CHECK(screen_get(OY+5, OX+WC).cp == 0x2502);

    win_put_t fp; memset(&fp, 0, sizeof fp);
    fp.row = 10; fp.col = 20; fp.len = 5; fp.height = 3; fp.fg = 0x111111; fp.bg = 0x222222; fp.flags = WIN_PUT_FILL;
    CHECK(win_put(1, h, &fp, 0) == 15);
    cell_t cells[3] = { cell_make('X', 0x123456, 0x654321, STYLE_BOLD), cell_make('Y', 1, 2, STYLE_UNDERLINE | STYLE_REVERSE), cell_make('Z', 3, 4, 0) };
    cells[0].fg |= 0x80000000u;
    win_put_t cp; memset(&cp, 0, sizeof cp);
    cp.row = 11; cp.col = 21; cp.len = 3; cp.flags = WIN_PUT_CELLS;
    CHECK(win_put(1, h, &cp, cells) == 3);
    win_flush(1, h);
    CHECK(screen_get(OY+10, OX+20).cp == ' ' && CELL_RGB(screen_get(OY+10, OX+20).bg) == 0x222222);
    CHECK(screen_get(OY+11, OX+21).cp == 'X' && (CELL_STYLE(screen_get(OY+11, OX+21)) & STYLE_BOLD) && screen_get(OY+11, OX+22).cp == 'Y' && screen_get(OY+11, OX+23).cp == 'Z');
    CHECK(screen_get(0, 1).cp == 'd' && screen_get(SR - 1, 0).cp != 0);
    fp.flags = 99; CHECK(win_put(1, h, &fp, 0) == -1);

    printf("ownership and stale handles\n");
    CHECK(win_put(2, h, &fp, 0) == -1);
    CHECK(win_flush(2, h) == -1 && win_close(2, h) == -1 && win_size(2, h, &sz) == -1);
    CHECK(win_flush(1, 0) == -1 && win_flush(1, -5) == -1 && win_flush(1, 0x7FFFFFF0) == -1);
    CHECK(win_close(1, h) == 0);
    CHECK(win_count() == 0 && deferred == 0 && grab == 0);
    CHECK(win_flush(1, h) == -1);
    int h2 = win_create(1, "again", 0);
    CHECK(h2 > 0 && h2 != h);
    CHECK(win_flush(1, h) == -1);
    CHECK(win_close(1, h2) == 0);

    printf("console comes back untouched\n");
    CHECK(screen_get(0, 0).cp == 'S' && screen_get(0, 5).cp == '>' && screen_get(3, 10).cp == 'h');
    CHECK(CELL_RGB(screen_get(3, 10).fg) == 0x55FF55 && (CELL_STYLE(screen_get(3, 10)) & STYLE_BOLD));
    CHECK(screen_get(2, 4).cp == ' ');
    screen_present();
    CHECK(screen_get(11, 21).cp == ' ');

    printf("two windows side by side\n");
    int a = win_create(1, "A", 0);
    int b = win_create(2, "B", 0);
    CHECK(a > 0 && b > 0 && a != b);
    win_size_t sa, sb;
    CHECK(win_size(1, a, &sa) == 0 && win_size(2, b, &sb) == 0);
    CHECK(sa.cols + 2 + sb.cols + 2 == SC);
    CHECK(sa.x == 1 && sb.x == sa.cols + 3);
    CHECK(sa.rows == SR - 3 && sb.rows == SR - 3 && sa.focused == 0 && sb.focused == 1);
    CHECK(screen_get(0, 1).cp == 'A' && screen_get(0, sb.x).cp == 'B');
    CHECK(screen_get(4, sa.x - 1).cp == 0x2502 && screen_get(4, sa.x + sa.cols).cp == 0x2502);
    CHECK(CELL_RGB(screen_get(4, sb.x - 1).fg) == 0x55FFFF);
    CHECK(CELL_RGB(screen_get(4, sa.x - 1).fg) == 0x555555);

    CHECK(next_ev(1, &ev) == 1 && ev.type == WIN_EV_FOCUS && ev.x == 1);
    CHECK(next_ev(1, &ev) == 1 && ev.type == WIN_EV_RESIZE && ev.x == (int)sa.cols && ev.y == (int)sa.rows);
    CHECK(next_ev(1, &ev) == 1 && ev.type == WIN_EV_FOCUS && ev.x == 0);
    CHECK(next_ev(1, &ev) == 0);

    CHECK(next_ev(2, &ev) == 1 && ev.type == WIN_EV_FOCUS && ev.x == 1);
    CHECK(next_ev(2, &ev) == 0);

    put_text(1, a, 0, 0, "left", 0xFFFFFF, 0);
    put_text(2, b, 0, 0, "right", 0xFFFFFF, 0);
    win_flush(1, a); win_flush(2, b);
    CHECK(screen_get(sa.y, sa.x).cp == 'l' && screen_get(sb.y, sb.x).cp == 'r');

    printf("keyboard goes to the focused window\n");
    key('x', 0, 1); key('x', 0, 0);
    CHECK(next_ev(1, &ev) == 0);
    CHECK(next_ev(2, &ev) == 1 && ev.type == WIN_EV_KEY && ev.x == 'x' && ev.pressed == 1 && ev.text == 'x');
    CHECK(next_ev(2, &ev) == 1 && ev.type == WIN_EV_KEY && ev.pressed == 0 && ev.text == 0);
    CHECK(next_ev(2, &ev) == 0);
    key(KEY_UP, MOD_SHIFT | MOD_CTRL, 1);
    CHECK(next_ev(2, &ev) == 1 && ev.x == KEY_UP && ev.mods == (MOD_SHIFT | MOD_CTRL));

    printf("Alt+Tab and Alt+W belong to the OS\n");
    key(KEY_TAB, MOD_ALT, 1); key(KEY_TAB, MOD_ALT, 0);
    CHECK(next_ev(2, &ev) == 1 && ev.type == WIN_EV_FOCUS && ev.x == 0);
    CHECK(next_ev(2, &ev) == 0);
    CHECK(next_ev(1, &ev) == 1 && ev.type == WIN_EV_FOCUS && ev.x == 1);
    CHECK(next_ev(1, &ev) == 0);
    CHECK(CELL_RGB(screen_get(4, sa.x - 1).fg) == 0x55FFFF);
    key('q', 0, 1);
    CHECK(next_ev(1, &ev) == 1 && ev.type == WIN_EV_KEY && ev.x == 'q');
    key('w', MOD_ALT, 1);
    CHECK(next_ev(1, &ev) == 1 && ev.type == WIN_EV_CLOSE);
    CHECK(win_count() == 2);

    printf("mouse: window under the pointer, click to focus, drag capture\n");
    drain(1); drain(2);
    mouse(MOUSE_EV_MOVE, (int)sb.x + 3, (int)sb.y + 7, 0, 0);
    CHECK(next_ev(2, &ev) == 1 && ev.type == WIN_EV_MOUSE && ev.kind == MOUSE_EV_MOVE && ev.x == 3 && ev.y == 7);
    CHECK(next_ev(1, &ev) == 0);
    press((int)sb.x + 5, (int)sb.y + 2);
    CHECK(next_ev(2, &ev) == 1 && ev.type == WIN_EV_FOCUS && ev.x == 1);
    CHECK(next_ev(2, &ev) == 1 && ev.type == WIN_EV_MOUSE && ev.kind == MOUSE_EV_BUTTON && ev.x == 5 && ev.y == 2 && (ev.changed & MOUSE_BTN_LEFT));
    CHECK(next_ev(1, &ev) == 1 && ev.type == WIN_EV_FOCUS && ev.x == 0);

    mouse(MOUSE_EV_MOVE, (int)sa.x + 3, (int)sa.y + 3, held, 0);
    release((int)sa.x + 3, (int)sa.y + 3);
    CHECK(next_ev(2, &ev) == 1 && ev.kind == MOUSE_EV_MOVE && ev.x == (int)sa.x + 3 - (int)sb.x && ev.y == 3);
    CHECK(next_ev(2, &ev) == 1 && ev.kind == MOUSE_EV_BUTTON && ev.buttons == 0);
    CHECK(next_ev(1, &ev) == 0);
    mouse(MOUSE_EV_MOVE, (int)sa.x + 3, (int)sa.y + 3, 0, 0);
    CHECK(next_ev(1, &ev) == 1 && ev.kind == MOUSE_EV_MOVE && ev.x == 3);
    mouse(MOUSE_EV_MOVE, (int)sa.x + (int)sa.cols, 5, 0, 0);
    CHECK(next_ev(1, &ev) == 0 && next_ev(2, &ev) == 0);
    mouse(MOUSE_EV_WHEEL, (int)sa.x + 2, (int)sa.y + 2, 0, 0); mq[(mq_h - 1) & 255].wheel = -1;
    CHECK(next_ev(1, &ev) == 1 && ev.kind == MOUSE_EV_WHEEL && ev.wheel == -1);
    press((int)sa.x + (int)sa.cols, 5); release((int)sa.x + (int)sa.cols, 5);
    CHECK(next_ev(1, &ev) == 0 && next_ev(2, &ev) == 0);

    printf("tags: hit test, hand cursor, ids in events\n");
    uint32_t tt; char tv[WIN_TAG_VALUE];
    win_tag_t tg; memset(&tg, 0, sizeof tg);
    tg.row = 4; tg.col = 2; tg.len = 8; tg.type = WIN_TAG_PATH; tg.id = 77; tg.vlen = 15;
    CHECK(win_tag(1, a, &tg, "/docs/notes.txt") == 0);
    CHECK(win_tag_at(1, a, 4, 2, &tt, tv, sizeof tv) == 77 && tt == WIN_TAG_PATH && strcmp(tv, "/docs/notes.txt") == 0);
    CHECK(win_tag_at(1, a, 4, 9, 0, 0, 0) == 77 && win_tag_at(1, a, 4, 10, 0, 0, 0) == 0 && win_tag_at(1, a, 5, 2, 0, 0, 0) == 0);
    CHECK(win_tag_at(2, a, 4, 2, 0, 0, 0) == 0);
    shape = CURSOR_ARROW;
    mouse(MOUSE_EV_MOVE, (int)sa.x + 4, (int)sa.y + 4, 0, 0);
    CHECK(next_ev(1, &ev) == 1 && ev.tag == 77 && ev.tag_type == WIN_TAG_PATH);
    CHECK(shape == CURSOR_HAND);
    mouse(MOUSE_EV_MOVE, (int)sa.x + 20, (int)sa.y + 4, 0, 0); drain(1);
    CHECK(shape == CURSOR_ARROW);
    int calls = shape_calls;
    mouse(MOUSE_EV_MOVE, (int)sa.x + 21, (int)sa.y + 4, 0, 0); drain(1);
    CHECK(shape_calls == calls);

    tg.col = 4; tg.len = 2; tg.id = 78; tg.type = WIN_TAG_URL; tg.vlen = 0;
    CHECK(win_tag(1, a, &tg, 0) == 0 && win_tag_at(1, a, 4, 4, &tt, 0, 0) == 78 && tt == WIN_TAG_URL && win_tag_at(1, a, 4, 3, 0, 0, 0) == 77);
    tg.id = 79; CHECK(win_tag(1, a, &tg, 0) == 0 && win_tag_at(1, a, 4, 4, 0, 0, 0) == 79);
    tg.id = 0; CHECK(win_tag(1, a, &tg, 0) == -1);
    tg.id = 5; tg.type = 0; CHECK(win_tag(1, a, &tg, 0) == -1);
    tg.type = WIN_TAG_WORD; tg.row = (int)SR; CHECK(win_tag(1, a, &tg, 0) == -1);
    tg.row = 0; tg.col = (int)sa.cols - 2; tg.len = 50; CHECK(win_tag(1, a, &tg, 0) == 0);
    CHECK(win_tag_at(1, a, 0, (int)sa.cols - 1, 0, 0, 0) == 5);
    int stored = 0;
    for (int i = 0; i < WIN_TAG_MAX + 5; i++) { tg.row = i % (int)SR; tg.col = 2 * (i / (int)SR); tg.len = 1; tg.id = 1000 + (uint32_t)i; tg.type = WIN_TAG_WORD; if (win_tag(1, a, &tg, 0) == 0) stored++; }
    CHECK(stored == WIN_TAG_MAX - 3);
    memset(&tg, 0, sizeof tg); tg.flags = WIN_TAG_CLEAR_ALL;
    CHECK(win_tag(1, a, &tg, 0) == 0 && win_tag_at(1, a, 4, 2, 0, 0, 0) == 0);

    printf("event queue limits\n");
    drain(1); drain(2);
    for (int i = 0; i < 100; i++) mouse(MOUSE_EV_MOVE, 2 + (i % 5), 2, 0, 0);
    CHECK(drain(1) == 1);
    for (int i = 0; i < 200; i++) { key('a', 0, 1); if ((i & 63) == 63) win_pump(); }
    int n2 = drain(2);
    int n1 = drain(1);
    CHECK(n1 + n2 > 0 && n1 + n2 <= WIN_QUEUE_SIZE - 1);

    printf("closing one window: survivor grows and takes focus\n");
    drain(1); drain(2);
    CHECK(win_close(2, b) == 0);
    CHECK(win_count() == 1 && deferred == 1 && grab == 1);
    CHECK(win_size(1, a, &sa) == 0 && sa.cols == SC - 2 && sa.rows == SR - 3 && sa.focused == 1);
    CHECK(next_ev(1, &ev) == 1 && ev.type == WIN_EV_RESIZE && ev.x == (int)SC - 2 && ev.y == (int)SR - 3);
    CHECK(screen_get(1, 1).cp == 'l');
    CHECK(screen_get(5, 40).cp != 0x2502);
    CHECK(win_close(1, a) == 0 && win_count() == 0 && deferred == 0 && grab == 0);

    printf("a task exiting takes its windows with it\n");
    fresh_console();
    int w1 = win_create(3, "x", 0), w2 = win_create(3, "y", 0), w3 = win_create(4, "z", 0);
    CHECK(w1 > 0 && w2 > 0 && w3 > 0 && win_count() == 3);
    win_release_task(3);
    CHECK(win_count() == 1 && win_owns_any(3) == 0 && win_owns_any(4) == 1);
    win_release_task(3);
    win_release_task(4);
    CHECK(win_count() == 0 && deferred == 0 && grab == 0 && screen_get(0, 0).cp == 'S');

    printf("limits\n");
    int hs[WIN_MAX + 1], ok = 0;
    for (int i = 0; i < WIN_MAX + 1; i++) { hs[i] = win_create(5, "m", 0); if (hs[i] > 0) ok++; }
    CHECK(ok >= 4 && ok <= WIN_MAX);
    win_size_t sm;
    char taken[25][80]; memset(taken, 0, sizeof taken);
    int overlap = 0, small = 0;
    for (int i = 0; i < WIN_MAX + 1; i++) {
        if (hs[i] <= 0) continue;
        CHECK(win_size(5, hs[i], &sm) == 0);
        if (sm.cols < WM_MIN_COLS || sm.rows < WM_MIN_ROWS) small++;
        for (uint32_t r = sm.y - 1; r < sm.y + sm.rows + 1; r++)
            for (uint32_t c = sm.x - 1; c < sm.x + sm.cols + 1; c++) { if (taken[r][c]) overlap++; taken[r][c] = 1; }
    }
    int gaps = 0;
    for (uint32_t r = 0; r < SR - 1; r++) for (uint32_t c = 0; c < SC; c++) if (!taken[r][c]) gaps++;
    CHECK(overlap == 0 && gaps == 0 && small == 0);
    win_release_task(5);
    CHECK(win_count() == 0);

    printf("pump with no window leaves the input queues alone\n");
    key('z', 0, 1); mouse(MOUSE_EV_MOVE, 1, 1, 0, 0);
    win_pump();
    key_event_t k; mouse_event_t m;
    CHECK(keyboard_poll_event(&k) == 1 && k.key == 'z');
    CHECK(mouse_poll_event(&m) == 1);

    printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
