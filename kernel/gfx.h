#ifndef GFX_H
#define GFX_H

#include <stdint.h>

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t bpp;
    uint32_t red_pos,   red_size;
    uint32_t green_pos, green_size;
    uint32_t blue_pos,  blue_size;
} gfx_info_t;

void gfx_init(void);

void gfx_map(void);

int  gfx_available(void);

void gfx_get_info(gfx_info_t *out);

void gfx_putpixel(uint32_t x, uint32_t y, uint32_t rgb);
void gfx_fillrect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb);

int  gfx_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint32_t *buf);

uint32_t gfx_rgb_to_raw(uint32_t rgb);

void gfx_draw_glyph8x16(uint32_t x, uint32_t y, const uint8_t rows[16], uint32_t fg_raw, uint32_t bg_raw);
uint32_t gfx_read_raw(uint32_t x, uint32_t y);
void     gfx_write_raw(uint32_t x, uint32_t y, uint32_t raw);

#endif
