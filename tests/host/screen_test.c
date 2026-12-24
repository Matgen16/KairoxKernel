#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "screen.h"
#include "glyph.h"
#include "font8x16.h"
#include "gfx.h"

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

static int cur_r = -1, cur_c = -1, cur_vis = 0;

static void ref_cell(const cell_t *c, int cursor_here, uint32_t out[16][8])
{
    uint8_t st = CELL_STYLE(*c);
    uint32_t fg = CELL_RGB(c->fg), bg = CELL_RGB(c->bg);
    if (st & STYLE_REVERSE) { uint32_t t = fg; fg = bg; bg = t; }
    const uint8_t *g = glyph_for(c->cp);
    for (int y = 0; y < 16; y++) {
        uint8_t b = g[y];
        if (st & STYLE_BOLD) b |= (uint8_t)(b >> 1);
        if (y == 15 && ((st & STYLE_UNDERLINE) || cursor_here)) b = 0xFF;
        for (int x = 0; x < 8; x++) out[y][x] = (b & (0x80 >> x)) ? fg : bg;
    }
}

static int cell_pixels_equal(uint32_t r, uint32_t c, const cell_t *cell, int cursor_here)
{
    uint32_t px[16][8];
    ref_cell(cell, cursor_here, px);
    for (int y = 0; y < 16; y++) for (int x = 0; x < 8; x++)
        if (fb[(r * 16 + y) * FW + c * 8 + x] != px[y][x]) return 0;
    return 1;
}

static int wrong_cells(void)
{
    int n = 0;
    for (uint32_t r = 0; r < screen_rows(); r++)
        for (uint32_t c = 0; c < screen_cols(); c++) {
            cell_t cell = screen_get(r, c);
            if (!cell_pixels_equal(r, c, &cell, cur_vis && (int)r == cur_r && (int)c == cur_c)) n++;
        }
    return n;
}

static int sliver_is_bg(void)
{
    uint32_t bg = theme_get()->bg;
    for (uint32_t y = 0; y < FH; y++) for (uint32_t x = 0; x < FW; x++) {
        if (x >= screen_cols() * 8 || y >= screen_rows() * 16) { if (fb[y * FW + x] != bg) return 0; }
    }
    return 1;
}

static const theme_t *T;
static cell_t blank(void) { return cell_make(' ', T->fg, T->bg, 0); }
static cell_t txt(uint32_t cp) { return cell_make(cp, 0xFFFFFF, 0x000000, 0); }

static void cursor(int r, int c, int v) { cur_r = r; cur_c = c; cur_vis = v; screen_set_cursor(r, c, v); }

static void test_glyph(void)
{
    printf("glyph\n");
    CHECK(glyph_for('A') == font8x16['A']);
    CHECK(glyph_for(0x2500) == font8x16[0xC4]);
    CHECK(glyph_for(0x2588) == font8x16[0xDB]);
    CHECK(glyph_for(0x00E9) == font8x16[0x82]);
    CHECK(glyph_for(0x263A) == font8x16[0x01]);
    CHECK(glyph_for(0x2302) == font8x16[0x7F]);
    CHECK(glyph_for(0x256D) == font8x16[0xDA]);
    CHECK(glyph_for(0x03BC) == font8x16[0xE6]);

    int bad = 0;
    for (int b = 1; b < 256; b++) if (glyph_for(cp437_to_unicode((uint8_t)b)) != font8x16[b]) bad++;
    CHECK(bad == 0);
    CHECK(glyph_is_blank(glyph_for(cp437_to_unicode(0))));
    CHECK(glyph_is_blank(glyph_for(0x01)));

    const uint8_t *g = glyph_for(0x2581);
    int ok = 1; for (int y = 0; y < 16; y++) if (g[y] != (y >= 14 ? 0xFF : 0)) ok = 0; CHECK(ok);
    g = glyph_for(0x2587);
    ok = 1; for (int y = 0; y < 16; y++) if (g[y] != (y >= 2 ? 0xFF : 0)) ok = 0; CHECK(ok);
    g = glyph_for(0x258F);
    ok = 1; for (int y = 0; y < 16; y++) if (g[y] != 0x80) ok = 0; CHECK(ok);
    g = glyph_for(0x2595);
    ok = 1; for (int y = 0; y < 16; y++) if (g[y] != 0x01) ok = 0; CHECK(ok);
    g = glyph_for(0x2596);
    ok = 1; for (int y = 0; y < 16; y++) if (g[y] != (y >= 8 ? 0xF0 : 0)) ok = 0; CHECK(ok);
    g = glyph_for(0x259A);
    ok = 1; for (int y = 0; y < 16; y++) if (g[y] != (y < 8 ? 0xF0 : 0x0F)) ok = 0; CHECK(ok);
    g = glyph_for(0x259F);
    ok = 1; for (int y = 0; y < 16; y++) if (g[y] != (y < 8 ? 0x0F : 0xFF)) ok = 0; CHECK(ok);

    int prev = 0, mono = 1;
    uint32_t lower[] = { 0x2581, 0x2582, 0x2583, 0x2584, 0x2585, 0x2586, 0x2587, 0x2588 };
    for (int i = 0; i < 8; i++) {
        int ink = 0; for (int y = 0; y < 16; y++) if (glyph_for(lower[i])[y]) ink++;
        if (ink != (i + 1) * 2) mono = 0;
        prev = ink;
    }
    CHECK(mono && prev == 16);

    CHECK(glyph_for(0x4E2D) == glyph_for(0x1F600) && !glyph_is_blank(glyph_for(0x4E2D)));
    CHECK(glyph_for(0x4E2D) != glyph_for('?'));

    const char *s = "A\xC3\xA9\xE2\x94\x80\xF0\x9F\x98\x80";
    CHECK(utf8_next(&s) == 'A'); CHECK(utf8_next(&s) == 0xE9); CHECK(utf8_next(&s) == 0x2500);
    CHECK(utf8_next(&s) == 0x1F600); CHECK(utf8_next(&s) == 0); CHECK(*s == 0);
    s = "\x80z";                 CHECK(utf8_next(&s) == 0xFFFD && *s == 'z');
    s = "\xE2\x94" "A";          CHECK(utf8_next(&s) == 0xFFFD && *s == 'A');
    s = "\xC0\x80";              CHECK(utf8_next(&s) == 0xFFFD && *s == 0);
    s = "\xED\xA0\x80";          CHECK(utf8_next(&s) == 0xFFFD);
    s = "\xF4\x90\x80\x80";      CHECK(utf8_next(&s) == 0xFFFD);
    s = "\xFF";                  CHECK(utf8_next(&s) == 0xFFFD && *s == 0);
}

static void test_damage(void)
{
    printf("damage tracking\n");
    screen_stats_t st;

    for (int i = 0; i < FW * FH; i++) fb[i] = 0xDEADBEEFu ^ (uint32_t)i;

    CHECK(screen_init() == 1);
    CHECK(screen_cols() == 80 && screen_rows() == 25);
    CHECK(wrong_cells() == 0 && sliver_is_bg());
    screen_get_stats(&st);

    int calls = draw_calls;
    CHECK(screen_present() == 0 && draw_calls == calls);
    screen_get_stats(&st); CHECK(st.rows_scanned == 0 && st.cells_compared == 0);

    screen_put(3, 7, txt('A'));
    CHECK(screen_present() == 1);
    screen_get_stats(&st); CHECK(st.rows_scanned == 1 && st.cells_compared == 80 && st.cells_painted == 1);
    CHECK(wrong_cells() == 0);

    screen_put(3, 7, txt('A'));
    CHECK(screen_present() == 0);
    screen_put(3, 7, cell_make('A', 0xFF0000, 0x000000, 0));
    CHECK(screen_present() == 1 && wrong_cells() == 0);

    screen_put(4, 4, cell_make(' ', 0x123456, 0x000000, 0));
    CHECK(screen_present() == 0);
    screen_put(4, 4, cell_make(' ', 0x654321, 0x000000, STYLE_BOLD));
    CHECK(screen_present() == 0);
    screen_put(4, 4, cell_make(' ', 0x654321, 0x000000, STYLE_UNDERLINE));
    CHECK(screen_present() == 1 && wrong_cells() == 0);
    screen_put(4, 4, cell_make(' ', 0x111111, 0x000000, STYLE_UNDERLINE));
    CHECK(screen_present() == 1 && wrong_cells() == 0);
    screen_put(4, 4, blank());
    CHECK(screen_present() == 1 && wrong_cells() == 0);

    screen_put(5, 5, cell_make(0x00B5, 0xFFFFFF, 0, 0));
    screen_present();
    screen_put(5, 5, cell_make(0x03BC, 0xFFFFFF, 0, 0));
    CHECK(screen_present() == 0 && wrong_cells() == 0);

    screen_put(6, 6, cell_make('x', 0xFFFFFF, 0x000000, STYLE_REVERSE));
    screen_present();
    screen_put(6, 6, cell_make('x', 0x000000, 0xFFFFFF, 0));
    CHECK(screen_present() == 0 && wrong_cells() == 0);

    screen_put(3, 1, txt('q')); screen_put(10, 1, txt('q')); screen_put(20, 1, txt('q'));
    screen_put(20, 2, txt('q'));
    CHECK(screen_present() == 4);
    screen_get_stats(&st); CHECK(st.rows_scanned == 3 && st.cells_compared == 240);

    cell_t forged = txt('Z'); forged.fg |= 0x80000000u; forged.bg |= 0x80000000u;
    screen_put(8, 8, forged);
    cell_t got = screen_get(8, 8);
    CHECK((got.fg & 0x80000000u) == 0 && (got.bg & 0xFF000000u) == 0);
    screen_present();
    CHECK(wrong_cells() == 0);

    screen_put(99, 0, txt('x')); screen_put(0, 999, txt('x')); screen_fill(90, 90, 5, 5, txt('x'));
    CHECK(screen_present() == 0);
    CHECK(screen_get(99, 0).cp == ' ');

    CHECK(screen_present() == 0);
    screen_invalidate();
    CHECK(screen_present() == 80 * 25 && wrong_cells() == 0);
}

static void test_cursor_overlay(void)
{
    printf("text cursor\n");
    screen_init(); cur_vis = 0;
    cursor(5, 5, 1);
    CHECK(screen_present() == 1 && wrong_cells() == 0);
    cursor(5, 6, 1);
    CHECK(screen_present() == 2 && wrong_cells() == 0);
    cursor(9, 6, 1);
    screen_present();
    cursor(9, 6, 1);
    CHECK(screen_present() == 0);
    cursor(9, 6, 0);
    CHECK(screen_present() == 1 && wrong_cells() == 0);
    cursor(-1, -1, 1);
    CHECK(screen_present() == 0);

    cursor(2, 2, 1); screen_present();
    screen_put(2, 2, txt('Q'));
    CHECK(screen_present() == 1 && wrong_cells() == 0);
    cursor(-1, -1, 0); screen_present();
}

static void test_scroll(void)
{
    printf("scrolling\n");
    screen_init(); cur_vis = 0;

    for (uint32_t r = 0; r < 25; r++) {
        char line[96];
        snprintf(line, sizeof line, "line %02u: the quick brown fox jumps over the lazy dog 0123456789", r);
        screen_puts(r, 0, line, 0xFFFFFF, 0, 0);
    }
    screen_present();
    CHECK(wrong_cells() == 0);

    screen_scroll_up(0, 25, 1, blank());
    CHECK(strlen("x") == 1);
    CHECK(screen_get(0, 5).cp == '0' && screen_get(0, 6).cp == '1');
    CHECK(screen_get(24, 0).cp == ' ' && screen_get(24, 40).cp == ' ');

    int must_change = 0;
    for (uint32_t r = 0; r < 25; r++) for (uint32_t c = 0; c < 80; c++) {
        cell_t now = screen_get(r, c);
        if (!cell_pixels_equal(r, c, &now, 0)) must_change++;
    }
    uint32_t painted = screen_present();
    CHECK((int)painted == must_change);
    CHECK(wrong_cells() == 0);
    CHECK(painted < 80 * 25);

    screen_init();
    screen_puts(0, 0, "hello", 0xFFFFFF, 0, 0);
    screen_puts(1, 0, "world", 0xFFFFFF, 0, 0);
    screen_present();
    screen_scroll_up(0, 25, 1, blank());
    must_change = wrong_cells();
    painted = screen_present();

    CHECK(painted == 9 && (int)painted == must_change && wrong_cells() == 0);

    screen_init();
    for (uint32_t r = 0; r < 25; r++) screen_put(r, 0, txt('a' + r));
    screen_present();
    screen_scroll_up(5, 10, 2, blank());
    CHECK(screen_get(4, 0).cp == 'e');
    CHECK(screen_get(5, 0).cp == 'h' && screen_get(6, 0).cp == 'i' && screen_get(7, 0).cp == 'j');
    CHECK(screen_get(8, 0).cp == ' ' && screen_get(9, 0).cp == ' ');
    CHECK(screen_get(10, 0).cp == 'k');
    screen_present();
    CHECK(wrong_cells() == 0);
    screen_scroll_up(0, 25, 99, blank());
    screen_present();
    CHECK(screen_get(0, 0).cp == ' ' && wrong_cells() == 0);
}

static void test_text_api(void)
{
    printf("text helpers\n");
    screen_init(); cur_vis = 0;
    CHECK(screen_puts(0, 0, "\xE2\x94\x8C\xE2\x94\x80\xE2\x94\x90\xC3\xA9", 0xFFFFFF, 0, 0) == 4);
    CHECK(screen_get(0, 0).cp == 0x250C && screen_get(0, 2).cp == 0x2510 && screen_get(0, 3).cp == 0xE9);
    CHECK(screen_puts(1, 78, "abcd", 0xFFFFFF, 0, 0) == 2);
    CHECK(screen_get(1, 79).cp == 'b');
    screen_fill(2, 2, 3, 4, txt('#'));
    CHECK(screen_get(2, 2).cp == '#' && screen_get(4, 5).cp == '#' && screen_get(5, 5).cp == ' ' && screen_get(2, 6).cp == ' ');
    screen_fill(23, 76, 10, 10, txt('%'));
    CHECK(screen_get(24, 79).cp == '%');
    screen_present();
    CHECK(wrong_cells() == 0);
    screen_clear(blank());
    screen_present();
    CHECK(wrong_cells() == 0 && screen_get(2, 2).cp == ' ');
}

static uint32_t rs = 0xC0FFEE;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }

static cell_t rcell(void)
{
    static const uint32_t cps[] = { ' ', 'A', 'x', '#', 0x2588, 0x2581, 0x2596, 0x00E9, 0x00B5, 0x03BC, 0x4E2D, 0x01, 0, 0xA0 };

    static const uint32_t fgs[] = { 0xFFFFFF, 0x00FF00, 0x000000 };
    static const uint32_t bgs[] = { 0x000000, 0x0000AA, 0xFFFFFF };
    return cell_make(cps[rnd() % (sizeof cps / sizeof cps[0])], fgs[rnd() % 3], bgs[rnd() % 3], (uint8_t)(rnd() % 8));
}

static void test_property(void)
{
    printf("property: random ops, then pixels must equal the reference\n");
    screen_init(); cur_vis = 0;
    int bad_present = 0;

    for (int step = 0; step < 6000; step++) {
        switch (rnd() % 12) {
        case 0: case 1: case 2: case 3: case 4: case 5:
            screen_put(rnd() % 25, rnd() % 80, rcell()); break;
        case 6: screen_fill(rnd() % 25, rnd() % 80, rnd() % 6, rnd() % 20, rcell()); break;
        case 7: { uint32_t a = rnd() % 25, b = a + 1 + rnd() % (25 - a); screen_scroll_up(a, b, 1 + rnd() % 3, rcell()); break; }
        case 8: if (rnd() % 8 == 0) screen_clear(rcell()); break;
        case 9: cursor((int)(rnd() % 27) - 1, (int)(rnd() % 82) - 1, (int)(rnd() % 4 != 0)); break;
        case 10: if (rnd() % 40 == 0) screen_invalidate(); break;
        default: break;
        }
        if (rnd() % 7 == 0) {
            screen_present();
            if (wrong_cells() != 0) bad_present++;
        }
    }
    screen_present();
    CHECK(bad_present == 0);
    CHECK(wrong_cells() == 0);
    CHECK(sliver_is_bg());
}

int main(void)
{
    T = theme_get();
    test_glyph();
    test_damage();
    test_cursor_overlay();
    test_scroll();
    test_text_api();
    test_property();
    printf("\n%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
