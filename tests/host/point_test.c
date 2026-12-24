#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "point.h"
#include "target.h"
#include "clip.h"
#include "win.h"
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

int  gfx_available(void) { return 1; }
void gfx_get_info(gfx_info_t *o) { memset(o, 0, sizeof *o); o->width = FW; o->height = FH; o->bpp = 32; }
uint32_t gfx_rgb_to_raw(uint32_t rgb) { return rgb; }
void gfx_fillrect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb)
{
    for (uint32_t j = y; j < y + h && j < FH; j++) for (uint32_t i = x; i < x + w && i < FW; i++) fb[j * FW + i] = rgb;
}
void gfx_draw_glyph8x16(uint32_t x, uint32_t y, const uint8_t rows[16], uint32_t fg, uint32_t bg)
{
    for (int r = 0; r < 16; r++) for (int c = 0; c < 8; c++) fb[(y + r) * FW + x + c] = (rows[r] & (0x80 >> c)) ? fg : bg;
}
static uint64_t fake_ms = 0;
uint64_t pit_get_millis(void) { return fake_ms; }
void *kmalloc(size_t n) { return malloc(n); }
void  kfree(void *p) { free(p); }

static int shape = CURSOR_ARROW;
void cursor_set_shape(cursor_shape_t s) { shape = s; }
void tty_set_deferred(int on) { (void)on; }
void keyboard_set_grab(int on) { (void)on; }

static int (*khook)(const key_event_t *) = 0;
static void (*ihook)(void) = 0;
void keyboard_set_key_hook(int (*h)(const key_event_t *)) { khook = h; }
void keyboard_set_idle_hook(void (*h)(void)) { ihook = h; }

static key_event_t   kq[256]; static int kq_h = 0, kq_t = 0;
static mouse_event_t mq[256]; static int mq_h = 0, mq_t = 0;
int keyboard_poll_event(key_event_t *o) { if (kq_t == kq_h) return 0; *o = kq[kq_t++]; return 1; }
int mouse_poll_event(mouse_event_t *o)  { if (mq_t == mq_h) return 0; *o = mq[mq_t++]; return 1; }

static char last_line[200]; static int last_mode = -1, runs = 0;
static void fake_shell(const char *text, int mode) { strncpy(last_line, text, sizeof last_line - 1); last_mode = mode; runs++; }
static int exists_cb(const char *n) { return strcmp(n, "hello") == 0; }

static uint8_t held = 0;
static void mouse_at(int type, int col, int row, uint8_t buttons, uint8_t changed)
{
    mouse_event_t e; memset(&e, 0, sizeof e);
    e.type = (uint8_t)type; e.x = (int16_t)(col * 8 + 3); e.y = (int16_t)(row * 16 + 5);
    e.buttons = buttons; e.changed = changed;
    mq[mq_h++ & 255] = e;
}
static void move(int col, int row)  { mouse_at(MOUSE_EV_MOVE, col, row, held, 0); }
static void lpress(int col, int row)   { held |= MOUSE_BTN_LEFT;  mouse_at(MOUSE_EV_BUTTON, col, row, held, MOUSE_BTN_LEFT); }
static void lrelease(int col, int row) { held &= (uint8_t)~MOUSE_BTN_LEFT;  mouse_at(MOUSE_EV_BUTTON, col, row, held, MOUSE_BTN_LEFT); }
static void rpress(int col, int row)   { held |= MOUSE_BTN_RIGHT; mouse_at(MOUSE_EV_BUTTON, col, row, held, MOUSE_BTN_RIGHT); }
static void rrelease(int col, int row) { held &= (uint8_t)~MOUSE_BTN_RIGHT; mouse_at(MOUSE_EV_BUTTON, col, row, held, MOUSE_BTN_RIGHT); }
static void click(int col, int row) { lpress(col, row); lrelease(col, row); }

static int key(uint16_t k, uint8_t mods)
{
    key_event_t e; memset(&e, 0, sizeof e);
    e.key = k; e.mods = mods; e.pressed = 1;
    if (!(mods & (MOD_CTRL | MOD_ALT)) && k >= 0x20 && k < 0x7F) e.text = (char)k;
    return khook ? khook(&e) : 0;
}

static void service(void) { point_service(); }

static cell_t blank(void) { return cell_make(' ', 0xAAAAAA, 0, 0); }
static void fresh(void)
{
    screen_clear(blank());
    screen_puts(3, 0, "  notes.txt (120 bytes)", 0xAAAAAA, 0, 0);
    screen_puts(4, 0, "  hello (5 bytes)", 0xAAAAAA, 0, 0);
    screen_puts(6, 2, "kernel/win.c:210: error: oops", 0xAAAAAA, 0, 0);
    screen_present();
}
static int underlined(int r, int c) { return (CELL_STYLE(screen_get((uint32_t)r, (uint32_t)c)) & STYLE_UNDERLINE) != 0; }
static int reversed(int r, int c)   { return (CELL_STYLE(screen_get((uint32_t)r, (uint32_t)c)) & STYLE_REVERSE) != 0; }
static int plain(int r, int c)      { cell_t k = screen_get((uint32_t)r, (uint32_t)c); return CELL_STYLE(k) == 0 && CELL_RGB(k.fg) == 0xAAAAAA; }
static int row_is_plain(int r, int from, int to) { for (int c = from; c <= to; c++) if (!plain(r, c)) return 0; return 1; }

static void clipstr(char *out, size_t n) { clip_get(out, (uint32_t)n); }

int main(void)
{
    CHECK(screen_init());
    CHECK(screen_cols() == 80 && screen_rows() == 25);

    CHECK(khook == 0 && ihook == 0);
    point_init(fake_shell, 0);
    CHECK(khook != 0 && ihook != 0);

    printf("console: hover\n");
    fresh();
    move(5, 3); service();
    CHECK(shape == CURSOR_HAND);
    CHECK(underlined(3, 2) && underlined(3, 10) && !underlined(3, 1) && !underlined(3, 11));
    CHECK(CELL_RGB(screen_get(3, 4).fg) == 0x55FFFF);
    CHECK(screen_get(3, 4).cp == 't');
    move(7, 3); service();
    CHECK(underlined(3, 2) && shape == CURSOR_HAND);
    move(14, 3); service();
    CHECK(shape == CURSOR_ARROW && row_is_plain(3, 0, 24));
    move(5, 3); service();
    move(40, 10); service();
    CHECK(shape == CURSOR_ARROW && row_is_plain(3, 0, 24));

    printf("console: click runs the default action\n");
    runs = 0;
    click(5, 3); service();
    CHECK(runs == 1 && strcmp(last_line, "edit notes.txt") == 0 && last_mode == PT_RUN);
    CHECK(row_is_plain(3, 0, 24));
    click(30, 10); service();
    CHECK(runs == 1);
    click(8, 6); service();
    CHECK(runs == 2 && strcmp(last_line, "edit kernel/win.c +210") == 0 && last_mode == PT_RUN);

    printf("console: words and numbers select and copy\n");
    char c[64];
    click(14, 3); service();
    clipstr(c, sizeof c);
    CHECK(strcmp(c, "120") == 0 && runs == 2);
    CHECK(point_selection_active());
    CHECK(reversed(3, 13) && reversed(3, 15) && !reversed(3, 16) && !reversed(3, 12));
    click(19, 3); service();
    clipstr(c, sizeof c);
    CHECK(strcmp(c, "bytes") == 0 && !reversed(3, 14) && reversed(3, 20));
    CHECK(key('x', 0) == 0);
    service();
    CHECK(!point_selection_active() && row_is_plain(3, 0, 24));
    click(5, 3); service();
    CHECK(!point_selection_active());

    printf("console: drag selects\n");
    fresh(); runs = 0;
    lpress(2, 3); move(5, 3); move(10, 3); lrelease(10, 3); service();
    clipstr(c, sizeof c);
    CHECK(strcmp(c, "notes.txt") == 0 && runs == 0);
    CHECK(reversed(3, 2) && reversed(3, 10) && !reversed(3, 11));
    CHECK(key(KEY_ESC, 0) == 1); service();
    CHECK(!point_selection_active() && row_is_plain(3, 0, 24));

    fresh();
    lpress(2, 3); move(6, 4); lrelease(6, 4); service();
    clipstr(c, sizeof c);
    CHECK(strcmp(c, "notes.txt (120 bytes)\n  hello") == 0);

    fresh();
    lpress(10, 3); move(2, 3); lrelease(2, 3); service();
    clipstr(c, sizeof c);
    CHECK(strcmp(c, "notes.txt") == 0);
    key(KEY_ESC, 0); service();

    fresh(); runs = 0;
    lpress(2, 3); lrelease(10, 3); service();
    clipstr(c, sizeof c);
    CHECK(strcmp(c, "notes.txt") == 0 && runs == 0);
    key(KEY_ESC, 0); service();

    printf("console: context menu\n");
    fresh(); runs = 0;
    rpress(5, 3); rrelease(5, 3); service();
    CHECK(point_menu_open());
    CHECK(screen_get(3, 5).cp == 0x250C);
    CHECK(screen_get(4, 7).cp == 'O' && screen_get(5, 7).cp == 'C' && screen_get(6, 7).cp == 'I' && screen_get(9, 7).cp == 'D');
    CHECK(screen_get(10, 5).cp == 0x2514);
    move(8, 5); service();
    CHECK(reversed(5, 8) && !reversed(4, 8));
    lpress(8, 5); lrelease(8, 5); service();
    clipstr(c, sizeof c);
    CHECK(strcmp(c, "notes.txt") == 0 && runs == 0 && !point_menu_open());
    key(KEY_ESC, 0); service();
    CHECK(row_is_plain(3, 0, 24) && row_is_plain(4, 0, 15) && row_is_plain(6, 2, 30));

    rpress(5, 3); rrelease(5, 3); service();
    lpress(8, 4); lrelease(8, 4); service();
    CHECK(runs == 1 && strcmp(last_line, "edit notes.txt") == 0 && last_mode == PT_RUN && !point_menu_open());
    rpress(5, 3); rrelease(5, 3); service();
    lpress(8, 9); lrelease(8, 9); service();
    CHECK(runs == 2 && strcmp(last_line, "rm notes.txt") == 0 && last_mode == PT_RUN);

    runs = 0;
    rpress(5, 3); rrelease(5, 3); service();
    CHECK(point_menu_open());
    lpress(60, 15); lrelease(60, 15); service();
    CHECK(!point_menu_open() && runs == 0 && row_is_plain(3, 0, 24));

    rpress(5, 3); rrelease(5, 3); service();
    CHECK(key(KEY_ESC, 0) == 1); service();
    CHECK(!point_menu_open() && row_is_plain(3, 0, 24));

    rpress(5, 3); rrelease(5, 3); service();
    rpress(30, 20); rrelease(30, 20); service();
    CHECK(!point_menu_open());

    rpress(60, 20); rrelease(60, 20); service();
    CHECK(point_menu_open());
    key(KEY_ESC, 0); service();
    CHECK(!point_menu_open());

    screen_puts(24, 70, "a.txt", 0xAAAAAA, 0, 0); screen_present();
    rpress(72, 24); rrelease(72, 24); service();
    CHECK(point_menu_open());
    CHECK(screen_get(24, 79).cp == 0x2518 || screen_get(24, 79).cp == 0x2502);
    CHECK(screen_get(24 - 4, 80 - 15).cp != 0 );
    key(KEY_ESC, 0); service();

    printf("console: overlays never overwrite newer text\n");
    fresh();
    move(5, 3); service();
    CHECK(underlined(3, 3));
    screen_puts(3, 0, "  CHANGED!!", 0x00FF00, 0, 0); screen_present();
    move(40, 12); service();
    CHECK(screen_get(3, 3).cp == 'H' && CELL_RGB(screen_get(3, 3).fg) == 0x00FF00 && !underlined(3, 3));

    printf("console: bare names count as files when the filesystem says so\n");
    fresh();
    move(4, 4); service();
    CHECK(!underlined(4, 3));
    point_init(fake_shell, exists_cb);
    fresh(); runs = 0;
    move(4, 4); service();
    CHECK(underlined(4, 2) && underlined(4, 6) && shape == CURSOR_HAND);
    click(4, 4); service();
    CHECK(runs == 1 && strcmp(last_line, "edit hello") == 0);

    printf("console: hint mode\n");
    fresh(); runs = 0;
    CHECK(key('h', MOD_ALT) == 1); service();
    CHECK(point_hint_active());
    CHECK(screen_get(3, 2).cp == 'a');
    CHECK(screen_get(4, 2).cp == 'h');
    CHECK(screen_get(6, 2).cp == 'b');
    CHECK(screen_get(3, 3).cp == 'o' && underlined(3, 3));
    CHECK(key('z', 0) == 1);
    service();
    CHECK(!point_hint_active() && runs == 0 && screen_get(3, 2).cp == 'n' && row_is_plain(3, 0, 24));
    key('h', MOD_ALT); service();
    key('b', 0); service();
    CHECK(!point_hint_active() && runs == 1 && strcmp(last_line, "edit kernel/win.c +210") == 0 && last_mode == PT_RUN);
    CHECK(row_is_plain(6, 2, 30));
    key('h', MOD_ALT); service();
    key('h', MOD_ALT); service();
    CHECK(!point_hint_active());
    key('h', MOD_ALT); service();
    CHECK(key(KEY_ESC, 0) == 1); service();
    CHECK(!point_hint_active() && row_is_plain(3, 0, 24));

    printf("console: paste\n");
    clip_set("echo hi\nthere\t!", 15);
    runs = 0;
    CHECK(key('v', MOD_CTRL) == 1); service();
    CHECK(runs == 1 && strcmp(last_line, "echo hi there !") == 0 && last_mode == PT_APPEND);

    printf("windows: hover, copy-only menu, clicks stay with the app\n");
    fresh();
    int T = 7;
    int h = win_create(T, "demo", 0);
    CHECK(h > 0 && win_count() == 1);
    win_event_t ev;
    CHECK(win_event_next(T, &ev) == 1 && ev.type == WIN_EV_FOCUS);
    {
        win_put_t p; memset(&p, 0, sizeof p);

        const char *line = "open notes.txt now";
        p.row = 1; p.col = 0; p.fg = 0xAAAAAA; p.flags = WIN_PUT_TEXT; p.len = (uint32_t)strlen(line);
        CHECK(win_put(T, h, &p, line) == 18);
        const char *itm = "item one";
        p.row = 4; p.len = (uint32_t)strlen(itm);
        CHECK(win_put(T, h, &p, itm) == 8);
        win_tag_t tg; memset(&tg, 0, sizeof tg);
        tg.row = 4; tg.col = 0; tg.len = 8; tg.type = WIN_TAG_CUSTOM; tg.id = 99;
        CHECK(win_tag(T, h, &tg, 0) == 0);
        win_flush(T, h);
    }
    while (win_event_next(T, &ev) == 1) {}
    runs = 0;

    move(8, 2); (void)win_event_next(T, &ev);
    CHECK(underlined(2, 6) && shape == CURSOR_HAND);
    while (win_event_next(T, &ev) == 1) {}
    move(30, 12); (void)win_event_next(T, &ev);
    CHECK(!underlined(2, 6) && shape == CURSOR_ARROW);
    while (win_event_next(T, &ev) == 1) {}
    move(3, 5); (void)win_event_next(T, &ev);
    CHECK(shape == CURSOR_HAND);
    while (win_event_next(T, &ev) == 1) {}

    int got_btn = 0, got_tag = 0;
    click(3, 5);
    while (win_event_next(T, &ev) == 1) if (ev.type == WIN_EV_MOUSE && ev.kind == MOUSE_EV_BUTTON) { got_btn++; if (ev.tag == 99) got_tag++; }
    CHECK(got_btn == 2 && got_tag == 2 && runs == 0);
    click(8, 2);
    got_btn = 0;
    while (win_event_next(T, &ev) == 1) if (ev.type == WIN_EV_MOUSE && ev.kind == MOUSE_EV_BUTTON) got_btn++;
    CHECK(got_btn == 2 && runs == 0);

    rpress(8, 2); rrelease(8, 2);
    int got_any = 0;
    while (win_event_next(T, &ev) == 1) if (ev.type == WIN_EV_MOUSE && ev.kind == MOUSE_EV_BUTTON) got_any++;
    CHECK(got_any == 0 && point_menu_open());
    CHECK(screen_get(3, 10).cp == 'C');
    CHECK(screen_get(4, 8).cp == 0x2514);
    move(10, 3); (void)win_event_next(T, &ev);
    lpress(10, 3); lrelease(10, 3);
    while (win_event_next(T, &ev) == 1) if (ev.type == WIN_EV_MOUSE && ev.kind == MOUSE_EV_BUTTON) got_any++;
    clipstr(c, sizeof c);
    CHECK(strcmp(c, "notes.txt") == 0 && runs == 0 && !point_menu_open() && got_any == 0);

    key(KEY_ESC, 0);
    while (win_event_next(T, &ev) == 1) {}
    CHECK(screen_get(3, 10).cp == ' ' && screen_get(2, 6).cp == 'n');

    rpress(30, 12); rrelease(30, 12);
    got_btn = 0;
    while (win_event_next(T, &ev) == 1) if (ev.type == WIN_EV_MOUSE && ev.kind == MOUSE_EV_BUTTON) got_btn++;
    CHECK(got_btn == 2 && !point_menu_open());

    key('h', MOD_ALT);
    while (win_event_next(T, &ev) == 1) {}
    CHECK(point_hint_active() && screen_get(2, 6).cp == 'a');
    key('a', 0);
    while (win_event_next(T, &ev) == 1) {}
    clip_set("x", 1);
    key('h', MOD_ALT); while (win_event_next(T, &ev) == 1) {}
    key('a', 0);        while (win_event_next(T, &ev) == 1) {}
    clipstr(c, sizeof c);
    CHECK(strcmp(c, "notes.txt") == 0 && runs == 0 && !point_hint_active());

    int app_keys = 0;
    key('h', MOD_ALT); while (win_event_next(T, &ev) == 1) if (ev.type == WIN_EV_KEY) app_keys++;
    key('q', 0);        while (win_event_next(T, &ev) == 1) if (ev.type == WIN_EV_KEY) app_keys++;
    CHECK(app_keys == 0);

    CHECK(key('v', MOD_CTRL) == 0);

    move(8, 2); (void)win_event_next(T, &ev);
    CHECK(underlined(2, 6));
    CHECK(win_close(T, h) == 0);
    CHECK(win_count() == 0);
    CHECK(row_is_plain(3, 0, 24) && row_is_plain(4, 0, 15) && !underlined(2, 6));

    printf("point_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
