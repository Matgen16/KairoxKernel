#include <stdio.h>
#include <string.h>
#include "tty.h"
#include "screen.h"
#include "glyph.h"
#include "bootinfo.h"
#include "gfx.h"

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

#define FW 640
#define FH 400
static uint32_t fb[FW * FH];
static int draw_calls = 0;

int  gfx_available(void) { return 1; }
void gfx_get_info(gfx_info_t *o) { memset(o, 0, sizeof *o); o->width = FW; o->height = FH; o->bpp = 32; }
uint32_t gfx_rgb_to_raw(uint32_t rgb) { return rgb; }
void gfx_fillrect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb)
{ for (uint32_t j = y; j < y + h && j < FH; j++) for (uint32_t i = x; i < x + w && i < FW; i++) fb[j * FW + i] = rgb; }
void gfx_draw_glyph8x16(uint32_t x, uint32_t y, const uint8_t rows[16], uint32_t fg, uint32_t bg)
{
    draw_calls++;
    for (int r = 0; r < 16; r++) for (int c = 0; c < 8; c++)
        fb[(y + r) * FW + x + c] = (rows[r] & (0x80 >> c)) ? fg : bg;
}

uint8_t fake_inb(uint16_t p) { (void)p; return 0; }
void fake_outb(uint16_t p, uint8_t v) { (void)p; (void)v; }

static bootinfo_t fake_bi;
const bootinfo_t *bootinfo_get(void) { return &fake_bi; }
int vmm_map(uint64_t p, uint64_t v, uint32_t f) { (void)p; (void)v; (void)f; return 0; }

static char at(uint32_t r, uint32_t c) { return (char)screen_get(r, c).cp; }
static int row_is(uint32_t r, const char *s)
{
    for (uint32_t i = 0; s[i]; i++) if (at(r, i) != s[i]) return 0;
    return 1;
}

static int wrong_cells(int cur_r, int cur_c)
{
    int n = 0;
    for (uint32_t r = 0; r < screen_rows(); r++) for (uint32_t c = 0; c < screen_cols(); c++) {
        cell_t cell = screen_get(r, c);
        uint8_t st = CELL_STYLE(cell);
        uint32_t fg = CELL_RGB(cell.fg), bg = CELL_RGB(cell.bg);
        if (st & STYLE_REVERSE) { uint32_t t = fg; fg = bg; bg = t; }
        const uint8_t *g = glyph_for(cell.cp);
        int bad = 0;
        for (int y = 0; y < 16; y++) {
            uint8_t b = g[y];
            if (y == 15 && (int)r == cur_r && (int)c == cur_c) b = 0xFF;
            for (int x = 0; x < 8; x++) {
                uint32_t want = (b & (0x80 >> x)) ? fg : bg;
                if (fb[(r * 16 + y) * FW + c * 8 + x] != want) bad = 1;
            }
        }
        n += bad;
    }
    return n;
}

static char sink_buf[64]; static int sink_n = 0, sink_take = 0;
static int test_sink(char c) { if (sink_n < 64) sink_buf[sink_n] = c; sink_n++; return sink_take; }

int main(void)
{
    fake_bi.fb_type = BOOT_FB_RGB; fake_bi.fb_addr = 0xFD000000u;
    fake_bi.fb_width = FW; fake_bi.fb_height = FH; fake_bi.fb_pitch = FW * 4; fake_bi.fb_bpp = 32;
    for (int i = 0; i < FW * FH; i++) fb[i] = 0xABCDEF01u + (uint32_t)i;

    printf("console on the grid\n");
    tty_init();
    CHECK(tty_cols() == 80 && tty_rows() == 25);
    CHECK(wrong_cells(0, 0) == 0);

    tty_print("Hello");
    CHECK(row_is(0, "Hello") && at(0, 5) == ' ');
    CHECK(wrong_cells(0, 5) == 0);

    tty_putchar('\n'); tty_print("next");
    CHECK(row_is(1, "next") && wrong_cells(1, 4) == 0);

    tty_set_color(VGA_COLOR_LIGHT_RED, VGA_COLOR_BLUE);
    tty_print("C");
    CHECK(screen_get(1, 4).cp == 'C' && CELL_RGB(screen_get(1, 4).fg) == theme_get()->ansi[12] && CELL_RGB(screen_get(1, 4).bg) == theme_get()->ansi[1]);
    tty_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);

    tty_putchar((char)0xDB); tty_putchar((char)0xC4); tty_putchar((char)0x82);
    CHECK(screen_get(1, 5).cp == 0x2588 && screen_get(1, 6).cp == 0x2500 && screen_get(1, 7).cp == 0xE9);
    CHECK(wrong_cells(1, 8) == 0);

    tty_init(); tty_print("ab"); tty_putchar('\b');
    CHECK(at(0, 0) == 'a' && at(0, 1) == ' ' && wrong_cells(0, 1) == 0);

    tty_init();
    for (int i = 0; i < 85; i++) tty_putchar((char)('0' + i % 10));
    CHECK(at(0, 79) == '9' && at(1, 0) == '0' && at(1, 4) == '4' && wrong_cells(1, 5) == 0);

    tty_init();
    for (int i = 0; i < 30; i++) { char l[16]; snprintf(l, sizeof l, "L%02d\n", i); tty_print(l); }
    CHECK(row_is(0, "L06") && row_is(23, "L29") && at(24, 0) == ' ');
    CHECK(wrong_cells(24, 0) == 0);

    tty_init();
    screen_stats_t before, after;
    screen_get_stats(&before);
    tty_write("hello world\nsecond line\n", 24);
    screen_get_stats(&after);
    CHECK(after.frames - before.frames == 1);
    CHECK(row_is(0, "hello world") && row_is(1, "second line") && wrong_cells(2, 0) == 0);

    tty_init();
    char big[4096]; int n = 0;
    for (int i = 0; i < 100; i++) n += snprintf(big + n, sizeof big - n, "line %03d of a long burst\n", i);
    tty_write(big, (size_t)n);
    CHECK(row_is(23, "line 099 of a long burst") && row_is(0, "line 076 of a long burst"));
    CHECK(wrong_cells(24, 0) == 0);

    tty_init();
    tty_print("\x1b[31mR\x1b[0mN");
    CHECK(CELL_RGB(screen_get(0, 0).fg) == theme_get()->ansi[4]);
    CHECK(CELL_RGB(screen_get(0, 1).fg) == theme_get()->ansi[7]);
    tty_print("\x1b[5;10HX");
    CHECK(at(4, 9) == 'X');
    tty_print("\x1b[5;5H\x1b[K");
    CHECK(at(4, 9) == ' ' && wrong_cells(4, 4) == 0);
    tty_print("\x1b[44mB");
    CHECK(CELL_RGB(screen_get(4, 4).bg) == theme_get()->ansi[1]);
    tty_print("\x1b[2J");
    CHECK(at(0, 0) == ' ' && at(4, 4) == ' ' && wrong_cells(0, 0) == 0);

    tty_init();
    const char *frame = " ........ full screen app frame";
    int calls0 = draw_calls;
    for (int r = 0; r < 25; r++) { char l[96]; snprintf(l, sizeof l, "\x1b[%d;1Hrow %02d%s", r + 1, r, frame); tty_print(l); }
    int first_frame = draw_calls - calls0;
    calls0 = draw_calls;
    for (int r = 0; r < 25; r++) { char l[96]; snprintf(l, sizeof l, "\x1b[%d;1Hrow %02d%s", r + 1, r, frame); tty_print(l); }
    int second_frame = draw_calls - calls0;
    CHECK(first_frame >= 25 * 31 && first_frame <= 25 * 31 + 60);
    CHECK(second_frame <= 2 * 25);
    CHECK(wrong_cells(24, 37) == 0);

    printf("deferred output (while windows cover the console)\n");
    tty_init();
    tty_print("one\n");
    CHECK(!tty_deferred());
    tty_set_deferred(1);
    CHECK(tty_deferred());
    tty_print("two\n"); tty_putchar('x'); tty_write("yz\n", 3);
    tty_print("\x1b[31mred\x1b[0m\n");
    CHECK(row_is(0, "one") && at(1, 0) == ' ');
    tty_set_deferred(1);
    tty_set_deferred(0);
    CHECK(!tty_deferred());
    CHECK(row_is(0, "one") && row_is(1, "two") && row_is(2, "xyz") && row_is(3, "red"));
    CHECK(CELL_RGB(screen_get(3, 0).fg) == theme_get()->ansi[4]);
    CHECK(wrong_cells(4, 0) == 0);
    tty_set_deferred(0);
    CHECK(row_is(3, "red") && at(4, 0) == ' ');

    tty_init();
    tty_set_deferred(1);
    for (int i = 0; i < 3000; i++) tty_print("0123456789");
    tty_print("\nEND\n");
    tty_set_deferred(0);
    CHECK(at(tty_rows() - 2, 0) == 'E' && at(tty_rows() - 2, 1) == 'N' && at(tty_rows() - 2, 2) == 'D');

    printf("output sink (the window-hosted shell captures what a task prints)\n");
    tty_init();
    sink_n = 0; sink_take = 1;
    tty_set_sink(test_sink);
    tty_print("ab"); tty_putchar('c'); tty_write("de", 2);
    CHECK(sink_n == 5 && memcmp(sink_buf, "abcde", 5) == 0);
    CHECK(at(0, 0) == ' ');
    tty_set_deferred(1);
    tty_print("zz");
    CHECK(sink_n == 7);
    tty_set_deferred(0);
    CHECK(at(0, 0) == ' ');
    sink_take = 0;
    tty_print("hi\n");
    CHECK(row_is(0, "hi") && sink_n == 10);
    tty_set_sink(0);
    tty_print("yo\n");
    CHECK(row_is(1, "yo") && sink_n == 10);

    printf("\n%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
