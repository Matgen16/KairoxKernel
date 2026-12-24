#include "tty.h"
#include "io.h"
#include "bootinfo.h"
#include "screen.h"
#include "glyph.h"

static int using_fb = 0;

static size_t cursor_row = 0;
static size_t cursor_col = 0;
static uint8_t current_fg = VGA_COLOR_LIGHT_GREY;
static uint8_t current_bg = VGA_COLOR_BLACK;

static size_t grid_cols = VGA_COLS;
static size_t grid_rows = VGA_ROWS;

static inline uint8_t cur_color(void) { return (uint8_t)(current_fg | (current_bg << 4)); }

static volatile uint16_t *const vga = VGA_BUFFER;

static inline uint16_t vga_entry(unsigned char uc, uint8_t color) {

    return (uint16_t)uc | ((uint16_t)color << 8);
}

static void cell_draw(size_t row, size_t col, char ch, uint8_t fg, uint8_t bg)
{
    if (row >= grid_rows || col >= grid_cols) return;
    if (using_fb) {
        const theme_t *t = theme_get();
        screen_put((uint32_t)row, (uint32_t)col,
                   cell_make(cp437_to_unicode((uint8_t)ch), t->ansi[fg & 15], t->ansi[bg & 15], 0));
    } else {
        vga[row * grid_cols + col] = vga_entry((unsigned char)ch, (uint8_t)(fg | (bg << 4)));
    }
}

enum { ANSI_NONE, ANSI_ESC, ANSI_CSI };
static int ansi_state = ANSI_NONE;
static int ansi_param[4];
static int ansi_nparam;
static int ansi_cur;
static int ansi_have_digit;

void tty_set_color(enum vga_color fg, enum vga_color bg) {
    current_fg = (uint8_t)fg;
    current_bg = (uint8_t)bg;
}

static void tty_set_bg_only(enum vga_color bg) {
    current_bg = (uint8_t)bg;
}

void tty_enable_cursor(uint8_t cursor_start, uint8_t cursor_end) {
    if (using_fb) return;

    outb(0x3D4, 0x0A);
    outb(0x3D5, (inb(0x3D5) & 0xC0) | cursor_start);
    outb(0x3D4, 0x0B);
    outb(0x3D5, (inb(0x3D5) & 0xE0) | cursor_end);
}

void tty_update_cursor(void) {
    if (using_fb) {

        screen_set_cursor((int)cursor_row, (int)cursor_col, 1);
        screen_present();
        return;
    }

    uint16_t pos = (uint16_t)(cursor_row * grid_cols + cursor_col);
    outb(0x3D4, 0x0F);
    outb(0x3D5, (uint8_t)(pos & 0xFF));
    outb(0x3D4, 0x0E);
    outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

static void ansi_reset(void)
{
    ansi_state = ANSI_NONE;
    ansi_nparam = 0;
    ansi_cur = 0;
    ansi_have_digit = 0;
    for (int i = 0; i < 4; i++) ansi_param[i] = 0;
}

static int ansi_to_vga_fg(int code)
{
    if (code >= 30 && code <= 37) {
        static const int fg[8] = {
            VGA_COLOR_BLACK, VGA_COLOR_RED, VGA_COLOR_GREEN, VGA_COLOR_BROWN,
            VGA_COLOR_BLUE, VGA_COLOR_MAGENTA, VGA_COLOR_CYAN, VGA_COLOR_LIGHT_GREY,
        };
        return fg[code - 30];
    }
    if (code >= 90 && code <= 97) {
        static const int fg[8] = {
            VGA_COLOR_DARK_GREY, VGA_COLOR_LIGHT_RED, VGA_COLOR_LIGHT_GREEN, VGA_COLOR_LIGHT_BROWN,
            VGA_COLOR_LIGHT_BLUE, VGA_COLOR_LIGHT_MAGENTA, VGA_COLOR_LIGHT_CYAN, VGA_COLOR_WHITE,
        };
        return fg[code - 90];
    }
    return -1;
}

static int ansi_to_vga_bg(int code)
{
    if (code >= 40 && code <= 47) {
        static const int bg[8] = {
            VGA_COLOR_BLACK, VGA_COLOR_RED, VGA_COLOR_GREEN, VGA_COLOR_BROWN,
            VGA_COLOR_BLUE, VGA_COLOR_MAGENTA, VGA_COLOR_CYAN, VGA_COLOR_LIGHT_GREY,
        };
        return bg[code - 40];
    }
    if (code >= 100 && code <= 107) {
        static const int bg[8] = {
            VGA_COLOR_DARK_GREY, VGA_COLOR_LIGHT_RED, VGA_COLOR_LIGHT_GREEN, VGA_COLOR_LIGHT_BROWN,
            VGA_COLOR_LIGHT_BLUE, VGA_COLOR_LIGHT_MAGENTA, VGA_COLOR_LIGHT_CYAN, VGA_COLOR_WHITE,
        };
        return bg[code - 100];
    }
    return -1;
}

static void ansi_clear_screen(void)
{
    uint8_t fg = current_fg, bg = current_bg;
    for (size_t r = 0; r < grid_rows; r++)
        for (size_t c = 0; c < grid_cols; c++)
            cell_draw(r, c, ' ', fg, bg);
    cursor_row = 0;
    cursor_col = 0;
}

static void ansi_apply(char final)
{
    switch (final) {
        case 'H':
        case 'f': {
            int row = ansi_param[0] ? ansi_param[0] : 1;
            int col = ansi_param[1] ? ansi_param[1] : 1;
            if (row < 1) row = 1;
            if (col < 1) col = 1;
            if ((size_t)row > grid_rows) row = (int)grid_rows;
            if ((size_t)col > grid_cols) col = (int)grid_cols;
            cursor_row = (size_t)(row - 1);
            cursor_col = (size_t)(col - 1);
            break;
        }
        case 'J':
            if (ansi_param[0] == 2) {
                ansi_clear_screen();
            }
            break;
        case 'K':
            for (size_t c = cursor_col; c < grid_cols; c++)
                cell_draw(cursor_row, c, ' ', current_fg, current_bg);
            break;
        case 'm':

            for (int i = 0; i <= ansi_nparam; i++) {
                int p = ansi_param[i];
                if (p == 0) {
                    tty_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);
                } else {
                    int fg = ansi_to_vga_fg(p);
                    if (fg >= 0) current_fg = (uint8_t)fg;
                    int bg = ansi_to_vga_bg(p);
                    if (bg >= 0) tty_set_bg_only((enum vga_color)bg);
                }
            }
            break;
        default:
            break;
    }
}

void tty_init(void) {
    const bootinfo_t *bi = bootinfo_get();

    if (bi->fb_type == BOOT_FB_RGB && bi->fb_addr != 0 && (screen_active() || screen_init())) {
        using_fb = 1;
        grid_cols = screen_cols();
        grid_rows = screen_rows();
    } else {
        using_fb = 0;
        grid_cols = VGA_COLS;
        grid_rows = VGA_ROWS;
    }

    cursor_row = 0;
    cursor_col = 0;
    ansi_reset();

    if (using_fb) {
        const theme_t *t = theme_get();
        screen_clear(cell_make(' ', t->ansi[current_fg & 15], t->ansi[current_bg & 15], 0));
    } else {
        for (size_t row = 0; row < VGA_ROWS; row++) {
            for (size_t col = 0; col < VGA_COLS; col++) {
                vga[row * VGA_COLS + col] = vga_entry(' ', cur_color());
            }
        }
        tty_enable_cursor(14, 15);
    }
    tty_update_cursor();
}

void tty_scroll(void) {
    if (using_fb) {

        const theme_t *t = theme_get();
        screen_scroll_up(0, (uint32_t)grid_rows, 1,
                         cell_make(' ', t->ansi[current_fg & 15], t->ansi[current_bg & 15], 0));
        cursor_row = grid_rows - 1;
    } else {

        for (size_t row = 1; row < VGA_ROWS; row++) {
            for (size_t col = 0; col < VGA_COLS; col++) {
                vga[(row - 1) * VGA_COLS + col] = vga[row * VGA_COLS + col];
            }
        }

        for (size_t col = 0; col < VGA_COLS; col++) {
            vga[(VGA_ROWS - 1) * VGA_COLS + col] = vga_entry(' ', cur_color());
        }
        cursor_row = VGA_ROWS - 1;
    }
}

static void tty_putchar_raw(char c)
{

    switch (ansi_state) {
        case ANSI_NONE:
            if (c == 0x1B) { ansi_reset(); ansi_state = ANSI_ESC; return; }
            break;
        case ANSI_ESC:
            if (c == '[') { ansi_state = ANSI_CSI; return; }
            ansi_reset();
            return;
        case ANSI_CSI:
            if (c >= '0' && c <= '9') {
                ansi_cur = ansi_cur * 10 + (c - '0');
                ansi_have_digit = 1;
                return;
            }
            if (c == ';') {
                if (ansi_nparam < 4) ansi_param[ansi_nparam] = ansi_cur;
                ansi_nparam++;
                ansi_cur = 0;
                ansi_have_digit = 0;
                return;
            }
            if (ansi_have_digit && ansi_nparam < 4) {
                ansi_param[ansi_nparam] = ansi_cur;
            }
            ansi_apply(c);
            ansi_reset();
            return;
    }

    if (c == '\n') {
        cursor_col = 0;
        cursor_row++;
    } else if (c == '\b') {
        if (cursor_col > 0) {
            cursor_col--;
        } else if (cursor_row > 0) {
            cursor_row--;
            cursor_col = grid_cols - 1;
        }
        cell_draw(cursor_row, cursor_col, ' ', current_fg, current_bg);
    } else {
        cell_draw(cursor_row, cursor_col, c, current_fg, current_bg);
        cursor_col++;
        if (cursor_col >= grid_cols) {
            cursor_col = 0;
            cursor_row++;
        }
    }

    if (cursor_row >= grid_rows) {
        tty_scroll();
    }
}

#define DEFER_SIZE 4096
static char     defer_buf[DEFER_SIZE];
static uint32_t defer_head = 0, defer_count = 0;
static volatile int deferred = 0;

static void defer_push(char c)
{
    defer_buf[defer_head] = c;
    defer_head = (defer_head + 1) & (DEFER_SIZE - 1);
    if (defer_count < DEFER_SIZE) defer_count++;
}

int tty_deferred(void) { return deferred; }

void tty_set_deferred(int on)
{
    on = on ? 1 : 0;
    if (on == deferred) return;
    if (on) { deferred = 1; return; }

    deferred = 0;
    uint32_t n = defer_count;
    uint32_t i = (defer_head - n) & (DEFER_SIZE - 1);
    defer_count = 0;
    for (uint32_t k = 0; k < n; k++) {
        tty_putchar_raw(defer_buf[i]);
        i = (i + 1) & (DEFER_SIZE - 1);
    }
    tty_update_cursor();
}

static int (*sink_fn)(char c) = 0;

void tty_set_sink(int (*fn)(char c)) { sink_fn = fn; }

void tty_putchar(char c)
{
    if (sink_fn && sink_fn(c)) return;
    if (deferred) { defer_push(c); return; }
    tty_putchar_raw(c);
    tty_update_cursor();
}

void tty_write(const char *buf, size_t len)
{
    if (sink_fn) {
        for (size_t i = 0; i < len; i++) tty_putchar(buf[i]);
        return;
    }
    if (deferred) { for (size_t i = 0; i < len; i++) defer_push(buf[i]); return; }
    for (size_t i = 0; i < len; i++) {
        tty_putchar_raw(buf[i]);
    }
    tty_update_cursor();
}

void tty_print(const char *str) {
    if (sink_fn) {
        for (size_t i = 0; str[i] != '\0'; i++) tty_putchar(str[i]);
        return;
    }
    if (deferred) { for (size_t i = 0; str[i] != '\0'; i++) defer_push(str[i]); return; }

    for (size_t i = 0; str[i] != '\0'; i++) {
        tty_putchar_raw(str[i]);
    }
    tty_update_cursor();
}

size_t tty_cols(void) { return grid_cols; }
size_t tty_rows(void) { return grid_rows; }

extern int  vmm_map(uint64_t phys, uint64_t virt, uint32_t flags);
#define PAGE_WRITE_LOCAL 0x2u

void tty_fb_map(void)
{
    if (!using_fb) return;
    const bootinfo_t *bi = bootinfo_get();
    uint64_t start = bi->fb_addr & ~0xFFFULL;
    uint64_t size  = (uint64_t)bi->fb_pitch * bi->fb_height;
    uint64_t end   = (bi->fb_addr + size + 0xFFFULL) & ~0xFFFULL;
    for (uint64_t p = start; p < end; p += 0x1000) {
        vmm_map(p, p, PAGE_WRITE_LOCAL);
    }
}
