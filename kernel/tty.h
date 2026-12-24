#ifndef TTY_H
#define TTY_H

#include <stddef.h>
#include <stdint.h>

#define VGA_COLS 80
#define VGA_ROWS 25
#define VGA_BUFFER ((uint16_t*)0xB8000)

enum vga_color {
    VGA_COLOR_BLACK = 0,
    VGA_COLOR_BLUE = 1,
    VGA_COLOR_GREEN = 2,
    VGA_COLOR_CYAN = 3,
    VGA_COLOR_RED = 4,
    VGA_COLOR_MAGENTA = 5,
    VGA_COLOR_BROWN = 6,
    VGA_COLOR_LIGHT_GREY = 7,
    VGA_COLOR_DARK_GREY = 8,
    VGA_COLOR_LIGHT_BLUE = 9,
    VGA_COLOR_LIGHT_GREEN = 10,
    VGA_COLOR_LIGHT_CYAN = 11,
    VGA_COLOR_LIGHT_RED = 12,
    VGA_COLOR_LIGHT_MAGENTA = 13,
    VGA_COLOR_LIGHT_BROWN = 14,
    VGA_COLOR_WHITE = 15,
};

void tty_init(void);
void tty_putchar(char c);
void tty_print(const char *str);
void tty_write(const char *buf, size_t len);
void tty_scroll(void);
void tty_update_cursor(void);
void tty_set_color(enum vga_color fg, enum vga_color bg);
void tty_enable_cursor(uint8_t cursor_start, uint8_t cursor_end);

void tty_set_deferred(int on);

void tty_set_sink(int (*fn)(char c));
int  tty_deferred(void);

size_t tty_cols(void);
size_t tty_rows(void);

void tty_fb_map(void);

#endif
