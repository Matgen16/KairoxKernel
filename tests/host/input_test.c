#include <stdio.h>
#include <string.h>
#include "input.h"
#include "keyboard.h"
#include "mouse.h"
#include "cursor.h"
#include "gfx.h"

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

typedef struct { uint8_t byte, aux; } ob_t;
static ob_t   ob[512]; static int ob_head, ob_tail;
static int    next_is_mouse_byte, expect_ccb_data, no_mouse;
static uint8_t last_ccb;
static int    unmasked[16];

static void ob_push(uint8_t b, int aux) { ob[ob_tail++ & 511] = (ob_t){ b, (uint8_t)aux }; }

uint8_t fake_inb(uint16_t port)
{
    if (port == 0x64) {
        if (ob_head == ob_tail) return 0;
        return (uint8_t)(0x01 | (ob[ob_head & 511].aux ? 0x20 : 0));
    }
    if (port == 0x60) return ob_head == ob_tail ? 0 : ob[ob_head++ & 511].byte;
    return 0;
}

void fake_outb(uint16_t port, uint8_t v)
{
    if (port == 0x64) {
        if (v == 0xD4) next_is_mouse_byte = 1;
        else if (v == 0x20) ob_push(0x45, 0);
        else if (v == 0x60) expect_ccb_data = 1;
        return;
    }
    if (port == 0x60) {
        if (expect_ccb_data) { last_ccb = v; expect_ccb_data = 0; return; }
        if (next_is_mouse_byte) {
            next_is_mouse_byte = 0;
            if (no_mouse) return;
            ob_push(0xFA, 1);
            if (v == 0xF2) ob_push(3, 1);
        }
    }
}

void pic_unmask_irq(uint8_t irq) { unmasked[irq & 15]++; }
void pic_send_eoi(uint8_t irq)   { (void)irq; }

#define FW 200
#define FH 100
static uint32_t fb[FW * FH], snap[FW * FH];

int  gfx_available(void) { return 1; }
void gfx_get_info(gfx_info_t *o) { memset(o, 0, sizeof *o); o->width = FW; o->height = FH; o->bpp = 32; }
uint32_t gfx_rgb_to_raw(uint32_t rgb) { return rgb; }
uint32_t gfx_read_raw(uint32_t x, uint32_t y) { return (x < FW && y < FH) ? fb[y * FW + x] : 0; }
void gfx_write_raw(uint32_t x, uint32_t y, uint32_t r) { if (x < FW && y < FH) fb[y * FW + x] = r; }

static int fb_diff(void) { int n = 0; for (int i = 0; i < FW * FH; i++) n += fb[i] != snap[i]; return n; }

static int hook_calls = 0, hook_swallow_key = 0;
static int test_key_hook(const key_event_t *ev) { hook_calls++; return ev->key == hook_swallow_key; }
static void kbd(uint8_t sc) { ob_push(sc, 0); keyboard_handler(); }
static int  kev(key_event_t *e) { return keyboard_poll_event(e); }
static void kdrain(void) { key_event_t e; while (kev(&e)) {} }

static void mbyte(uint8_t b) { ob_push(b, 1); mouse_handler(); }

static void mpkt(uint8_t btn, int dx, int dy_up, int wheel, int four)
{
    uint8_t f = (uint8_t)(0x08 | (btn & 7));
    if (dx < 0) f |= 0x10;
    if (dy_up < 0) f |= 0x20;
    mbyte(f); mbyte((uint8_t)(dx & 0xFF)); mbyte((uint8_t)(dy_up & 0xFF));
    if (four) mbyte((uint8_t)(wheel & 0x0F));
}
static void mdrain(void) { mouse_event_t e; while (mouse_poll_event(&e)) {} }

static void test_keyboard(void)
{
    printf("keyboard\n");
    key_event_t e;

    kbd(0x1E);
    CHECK(kev(&e) && e.key == 'a' && e.text == 'a' && e.pressed && !e.repeat && e.mods == 0);
    kbd(0x9E);
    CHECK(kev(&e) && e.key == 'a' && !e.pressed && e.text == 0);

    kbd(0x2A);
    CHECK(kev(&e) && e.key == KEY_LSHIFT && (e.mods & MOD_SHIFT));
    kbd(0x1E);
    CHECK(kev(&e) && e.key == 'a' && e.text == 'A');
    kbd(0x9E); kbd(0xAA); kdrain();
    kbd(0x02);
    CHECK(kev(&e) && e.text == '1'); kbd(0x82); kdrain();
    kbd(0x2A); kbd(0x02);
    kev(&e); CHECK(kev(&e) && e.key == '1' && e.text == '!'); kbd(0x82); kbd(0xAA); kdrain();

    kbd(0x3A);
    CHECK(kev(&e) && e.key == KEY_CAPSLOCK && (e.mods & MOD_CAPS)); kbd(0xBA); kdrain();
    kbd(0x1E); CHECK(kev(&e) && e.text == 'A'); kbd(0x9E); kdrain();
    kbd(0x02); CHECK(kev(&e) && e.text == '1'); kbd(0x82); kdrain();
    kbd(0x2A); kdrain(); kbd(0x1E);
    CHECK(kev(&e) && e.text == 'a'); kbd(0x9E); kbd(0xAA); kdrain();
    kbd(0x3A); kdrain(); kbd(0xBA); kdrain();
    kbd(0x1E); CHECK(kev(&e) && e.text == 'a'); kbd(0x9E); kdrain();

    kbd(0x1E); kdrain(); kbd(0x1E);
    CHECK(kev(&e) && e.pressed && e.repeat);
    kbd(0x9E); kdrain(); kbd(0x1E);
    CHECK(kev(&e) && !e.repeat); kbd(0x9E); kdrain();

    kbd(0x1D); kdrain(); kbd(0x1E);
    CHECK(kev(&e) && e.key == 'a' && e.text == 0 && (e.mods & MOD_CTRL));
    kbd(0x9E); kbd(0x9D); kdrain();

    kbd(0xE0); kbd(0x48);
    CHECK(kev(&e) && e.key == KEY_UP && e.pressed);
    kbd(0xE0); kbd(0xC8);
    CHECK(kev(&e) && e.key == KEY_UP && !e.pressed);
    kbd(0xE0); kbd(0x4B); CHECK(kev(&e) && e.key == KEY_LEFT);   kbd(0xE0); kbd(0xCB); kdrain();
    kbd(0xE0); kbd(0x53); CHECK(kev(&e) && e.key == KEY_DELETE); kbd(0xE0); kbd(0xD3); kdrain();

    kbd(0xE0); kbd(0x2A); kbd(0xE0); kbd(0x48);
    CHECK(kev(&e) && e.key == KEY_UP && e.mods == 0 && !kev(&e));
    kbd(0xE0); kbd(0xC8); kbd(0xE0); kbd(0xAA); kdrain();
    kbd(0x1E); CHECK(kev(&e) && e.text == 'a'); kbd(0x9E); kdrain();

    uint8_t pause[] = { 0xE1, 0x1D, 0x45, 0xE1, 0x9D, 0xC5 };
    for (unsigned i = 0; i < sizeof pause; i++) kbd(pause[i]);
    CHECK(!kev(&e));
    kbd(0x1E); CHECK(kev(&e) && e.key == 'a'); kbd(0x9E); kdrain();

    kbd(0xE0); kbd(0x1D); CHECK(kev(&e) && e.key == KEY_RCTRL && (e.mods & MOD_CTRL));
    kbd(0xE0); kbd(0x9D); kdrain();

    kbd(0x3B); CHECK(kev(&e) && e.key == KEY_F1);        kbd(0xBB); kdrain();
    kbd(0x44); CHECK(kev(&e) && e.key == KEY_F1 + 9);    kbd(0xC4); kdrain();
    kbd(0x57); CHECK(kev(&e) && e.key == KEY_F1 + 10);   kbd(0xD7); kdrain();
    kbd(0x58); CHECK(kev(&e) && e.key == KEY_F12);       kbd(0xD8); kdrain();

    kbd(0x23); kbd(0xA3);
    kbd(0xE0); kbd(0x48); kbd(0xE0); kbd(0xC8);
    kbd(0x17);
    CHECK(keyboard_available());
    CHECK(keyboard_getchar() == 'h');
    CHECK(keyboard_getchar() == 'i');
    kbd(0x97); CHECK(!keyboard_available());
    keyboard_push_char('x');
    CHECK(keyboard_available() && keyboard_getchar() == 'x');

    keyboard_set_grab(1);
    CHECK(keyboard_grabbed());
    kbd(0x23); kbd(0xA3);
    CHECK(!keyboard_available());
    CHECK(kev(&e) && e.key == 'h' && e.pressed && e.text == 'h');
    CHECK(kev(&e) && e.key == 'h' && !e.pressed);
    kbd(0x17);
    keyboard_set_grab(0);
    CHECK(!keyboard_grabbed());
    CHECK(keyboard_available() && keyboard_getchar() == 'i');

    ob_push(0x1E, 1);
    keyboard_handler();
    CHECK(!kev(&e) && ob_head != ob_tail);
    ob_head = ob_tail;

    for (int i = 0; i < 300; i++) kbd(0x1E);
    int n = 0; while (kev(&e)) n++;
    CHECK(n > 100 && n < 128);

    kdrain();
    hook_calls = 0; hook_swallow_key = 'x';
    keyboard_set_key_hook(test_key_hook);
    kbd(0x2D); kbd(0xAD);
    CHECK(hook_calls == 2 && !kev(&e));
    kbd(0x1E); kbd(0x9E);
    CHECK(hook_calls == 4 && kev(&e) && e.key == 'a' && e.pressed);
    CHECK(kev(&e) && e.key == 'a' && !e.pressed && !kev(&e));
    keyboard_push_char('x');
    CHECK(hook_calls == 5 && !kev(&e));
    keyboard_set_key_hook(0);
    kbd(0x2D);
    CHECK(kev(&e) && e.key == 'x');
    kdrain();
}

static void fill_pattern(void)
{
    for (int y = 0; y < FH; y++) for (int x = 0; x < FW; x++)
        fb[y * FW + x] = (uint32_t)(0x101010 + ((x * 7 + y * 13) & 0xFF) * 0x010203);
    memcpy(snap, fb, sizeof fb);
}

static void test_cursor(void)
{
    printf("cursor\n");
    cursor_init();
    CHECK(cursor_available());
    fill_pattern();

    cursor_show();
    CHECK(fb_diff() > 0);
    cursor_hide();
    CHECK(fb_diff() == 0);

    int pts[][2] = { {0,0}, {199,99}, {-5,-5}, {205,105}, {100,-3}, {-3,50}, {150,98}, {1,1}, {400,400}, {-400,-400}, {100,50} };
    for (unsigned i = 0; i < sizeof pts / sizeof pts[0]; i++) {
        cursor_show(); cursor_move(pts[i][0], pts[i][1]);
        cursor_hide();
        CHECK(fb_diff() == 0);
    }

    cursor_show();
    for (int i = 0; i < 2000; i++) cursor_move((i * 37) % 230 - 15, (i * 53) % 130 - 15);
    cursor_hide();
    CHECK(fb_diff() == 0);

    cursor_show();
    for (int s = 0; s < CURSOR_SHAPE_COUNT; s++) { cursor_set_shape((cursor_shape_t)s); cursor_move(60 + s, 40); }
    cursor_hide();
    CHECK(fb_diff() == 0);
    cursor_set_shape(CURSOR_ARROW);

    cursor_show(); cursor_move(50, 50);
    cursor_guard_begin(48, 48, 20, 20);
    for (int y = 48; y < 68; y++) for (int x = 48; x < 68; x++) { fb[y * FW + x] = 0x123456; snap[y * FW + x] = 0x123456; }
    cursor_guard_end();
    CHECK(fb_diff() > 0);
    cursor_hide();
    CHECK(fb_diff() == 0);

    cursor_show();
    for (int y = 48; y < 68; y++) for (int x = 48; x < 68; x++) { fb[y * FW + x] = 0x654321; snap[y * FW + x] = 0x654321; }
    cursor_hide();
    CHECK(fb_diff() > 0);
    memcpy(fb, snap, sizeof fb);
    fill_pattern();

    cursor_show(); cursor_move(50, 50);
    cursor_guard_begin(150, 10, 5, 5);
    cursor_move(120, 80);
    cursor_guard_end();
    cursor_hide();
    CHECK(fb_diff() == 0);

    cursor_show(); cursor_move(50, 50);
    cursor_guard_begin(40, 40, 30, 30);
    cursor_guard_begin(45, 45, 5, 5);
    cursor_guard_end();
    cursor_move(60, 60);
    cursor_guard_end();
    cursor_hide();
    CHECK(fb_diff() == 0);
}

static void test_mouse(void)
{
    printf("mouse\n");
    mouse_event_t e; int x, y; uint8_t b;

    CHECK(mouse_init() == 1);
    CHECK(mouse_present() && mouse_has_wheel());
    CHECK((last_ccb & 0x02) && !(last_ccb & 0x20));
    CHECK(unmasked[2] == 1 && unmasked[12] == 1);
    mouse_get_state(&x, &y, &b);
    CHECK(x == FW / 2 && y == FH / 2 && b == 0);
    cursor_show();

    mpkt(0, 20, -10, 0, 1);
    CHECK(mouse_poll_event(&e) && e.type == MOUSE_EV_MOVE && e.x == 120 && e.y == 60);
    mpkt(0, -50, 30, 0, 1);
    CHECK(mouse_poll_event(&e) && e.x == 70 && e.y == 30);

    mpkt(MOUSE_BTN_LEFT, 0, 0, 0, 1);
    CHECK(mouse_poll_event(&e) && e.type == MOUSE_EV_BUTTON && e.buttons == 1 && e.changed == 1 && e.x == 70 && e.y == 30);
    CHECK(!mouse_poll_event(&e));
    mpkt(MOUSE_BTN_LEFT, 5, 0, 0, 1);
    CHECK(mouse_poll_event(&e) && e.type == MOUSE_EV_MOVE && e.buttons == 1 && e.x == 75);
    CHECK(!mouse_poll_event(&e));
    mpkt(0, 0, 0, 0, 1);
    CHECK(mouse_poll_event(&e) && e.type == MOUSE_EV_BUTTON && e.buttons == 0 && e.changed == 1);
    mpkt(MOUSE_BTN_RIGHT | MOUSE_BTN_MIDDLE, 0, 0, 0, 1);
    CHECK(mouse_poll_event(&e) && e.buttons == 6 && e.changed == 6);
    mpkt(0, 0, 0, 0, 1); mdrain();

    mpkt(0, 0, 0, -1, 1);
    CHECK(mouse_poll_event(&e) && e.type == MOUSE_EV_WHEEL && e.wheel == -1);
    mpkt(0, 0, 0, 3, 1);
    CHECK(mouse_poll_event(&e) && e.type == MOUSE_EV_WHEEL && e.wheel == 3);

    mpkt(0, 1000, 0, 0, 1); mpkt(0, 1000, 0, 0, 1);
    mouse_get_state(&x, &y, &b); CHECK(x == FW - 1);
    mpkt(0, -255, 0, 0, 1); mpkt(0, -255, 0, 0, 1); mpkt(0, -255, 0, 0, 1);
    mouse_get_state(&x, &y, &b); CHECK(x == 0);
    mdrain();

    mouse_get_state(&x, &y, &b);
    mbyte(0x08 | 0x40); mbyte(50); mbyte(50); mbyte(0);
    { int x2, y2; mouse_get_state(&x2, &y2, &b); CHECK(x2 == x && y2 == y && !mouse_poll_event(&e)); }

    mbyte(0x00);
    mpkt(0, 10, 0, 0, 1);
    CHECK(mouse_poll_event(&e) && e.x == x + 10);

    mdrain();
    mpkt(0, 1, 0, 0, 1); mpkt(0, 1, 0, 0, 1); mpkt(0, 1, 0, 0, 1);
    CHECK(mouse_poll_event(&e) && e.type == MOUSE_EV_MOVE && !mouse_poll_event(&e));
    mpkt(0, 1, 0, 0, 1); mpkt(1, 0, 0, 0, 1); mpkt(1, 1, 0, 0, 1);
    CHECK(mouse_poll_event(&e) && e.type == MOUSE_EV_MOVE);
    CHECK(mouse_poll_event(&e) && e.type == MOUSE_EV_BUTTON);
    CHECK(mouse_poll_event(&e) && e.type == MOUSE_EV_MOVE);
    CHECK(!mouse_poll_event(&e));

    mpkt(0, 0, 0, 0, 1); mdrain();
    for (int i = 0; i < 300; i++) mpkt(0, (i % 7) - 3, (i % 5) - 2, 0, 1);
    cursor_hide();
    CHECK(fb_diff() == 0);

    ob_head = ob_tail;
    ob_push(0x1E, 0);
    mouse_handler();
    CHECK(ob_head != ob_tail);
    ob_head = ob_tail;

    no_mouse = 1;
    int u12 = unmasked[12];
    CHECK(mouse_init() == 0 && !mouse_present() && unmasked[12] == u12);
    no_mouse = 0;
}

int main(void)
{
    test_keyboard();
    test_cursor();
    test_mouse();
    printf("\n%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
