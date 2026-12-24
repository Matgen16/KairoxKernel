#include "gfx.h"
#include "bootinfo.h"
#include "vmm.h"
#include "cursor.h"

#pragma GCC optimize ("O2", "no-tree-vectorize", "no-tree-slp-vectorize", "no-tree-loop-distribute-patterns")

static volatile uint8_t *fb_mem = 0;
static uint32_t fb_pitch  = 0;
static uint32_t fb_width  = 0;
static uint32_t fb_height = 0;
static uint8_t  fb_bpp    = 0;
static uint8_t  fb_r_pos  = 16, fb_r_size  = 8;
static uint8_t  fb_g_pos  = 8,  fb_g_size  = 8;
static uint8_t  fb_b_pos  = 0,  fb_b_size  = 8;
static int      fb_ok     = 0;

void gfx_init(void)
{
    const bootinfo_t *bi = bootinfo_get();
    if (bi->fb_type != BOOT_FB_RGB || bi->fb_addr == 0 ||
        bi->fb_width == 0 || bi->fb_height == 0) {
        fb_ok = 0;
        return;
    }
    fb_mem    = (volatile uint8_t *)(uintptr_t)bi->fb_addr;
    fb_pitch  = bi->fb_pitch;
    fb_width  = bi->fb_width;
    fb_height = bi->fb_height;
    fb_bpp    = bi->fb_bpp;
    fb_r_pos  = bi->fb_red_pos;   fb_r_size  = bi->fb_red_size;
    fb_g_pos  = bi->fb_green_pos; fb_g_size  = bi->fb_green_size;
    fb_b_pos  = bi->fb_blue_pos;  fb_b_size  = bi->fb_blue_size;
    fb_ok = 1;
}

int gfx_available(void) { return fb_ok; }

void gfx_get_info(gfx_info_t *out)
{
    out->width      = fb_width;
    out->height     = fb_height;
    out->pitch      = fb_pitch;
    out->bpp        = fb_bpp;
    out->red_pos    = fb_r_pos;    out->red_size    = fb_r_size;
    out->green_pos  = fb_g_pos;    out->green_size  = fb_g_size;
    out->blue_pos   = fb_b_pos;    out->blue_size   = fb_b_size;
}

static inline uint32_t rgb_to_fb(uint32_t rgb)
{
    uint32_t r = (rgb >> 16) & 0xFF;
    uint32_t g = (rgb >> 8)  & 0xFF;
    uint32_t b =  rgb        & 0xFF;
    if (fb_r_size == 0) r = 0; else if (fb_r_size < 8) r >>= (8 - fb_r_size);
    if (fb_g_size == 0) g = 0; else if (fb_g_size < 8) g >>= (8 - fb_g_size);
    if (fb_b_size == 0) b = 0; else if (fb_b_size < 8) b >>= (8 - fb_b_size);
    return (r << fb_r_pos) | (g << fb_g_pos) | (b << fb_b_pos);
}

uint32_t gfx_rgb_to_raw(uint32_t rgb) { return rgb_to_fb(rgb); }

uint32_t gfx_read_raw(uint32_t x, uint32_t y)
{
    if (!fb_ok || x >= fb_width || y >= fb_height) return 0;
    const volatile uint8_t *p = fb_mem + (uint64_t)y * fb_pitch + (uint64_t)x * (fb_bpp / 8);
    if (fb_bpp == 32) return *(const volatile uint32_t *)p;
    if (fb_bpp == 24) return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
    return *(const volatile uint16_t *)p;
}

void gfx_write_raw(uint32_t x, uint32_t y, uint32_t raw)
{
    if (!fb_ok || x >= fb_width || y >= fb_height) return;
    volatile uint8_t *p = fb_mem + (uint64_t)y * fb_pitch + (uint64_t)x * (fb_bpp / 8);
    if (fb_bpp == 32) {
        *(volatile uint32_t *)p = raw;
    } else if (fb_bpp == 24) {
        p[0] = (uint8_t)(raw & 0xFF);
        p[1] = (uint8_t)((raw >> 8) & 0xFF);
        p[2] = (uint8_t)((raw >> 16) & 0xFF);
    } else {
        *(volatile uint16_t *)p = (uint16_t)raw;
    }
}

static void putpixel_impl(uint32_t x, uint32_t y, uint32_t rgb)
{
    if (!fb_ok || x >= fb_width || y >= fb_height) return;
    uint32_t color = rgb_to_fb(rgb);
    uint8_t *p = (uint8_t *)fb_mem + (uint64_t)y * fb_pitch + (uint64_t)x * (fb_bpp / 8);
    if (fb_bpp == 32) {
        *(volatile uint32_t *)p = color;
    } else if (fb_bpp == 24) {
        p[0] = (uint8_t)( color        & 0xFF);
        p[1] = (uint8_t)((color >> 8)  & 0xFF);
        p[2] = (uint8_t)((color >> 16) & 0xFF);
    } else if (fb_bpp == 16) {
        *(volatile uint16_t *)p = (uint16_t)color;
    }
}

static void fillrect_impl(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb)
{
    if (!fb_ok) return;
    if (x >= fb_width || y >= fb_height) return;
    if (x + w > fb_width)  w = fb_width  - x;
    if (y + h > fb_height) h = fb_height - y;
    uint32_t color = rgb_to_fb(rgb);
    for (uint32_t yy = 0; yy < h; yy++) {
        uint8_t *p = (uint8_t *)fb_mem + (uint64_t)(y + yy) * fb_pitch
                                       + (uint64_t)x * (fb_bpp / 8);
        if (fb_bpp == 32) {
            volatile uint32_t *q = (volatile uint32_t *)p;
            for (uint32_t xx = 0; xx < w; xx++) q[xx] = color;
        } else if (fb_bpp == 24) {
            for (uint32_t xx = 0; xx < w; xx++) {
                p[xx*3+0] = (uint8_t)( color        & 0xFF);
                p[xx*3+1] = (uint8_t)((color >> 8)  & 0xFF);
                p[xx*3+2] = (uint8_t)((color >> 16) & 0xFF);
            }
        } else if (fb_bpp == 16) {
            volatile uint16_t *q = (volatile uint16_t *)p;
            for (uint32_t xx = 0; xx < w; xx++) q[xx] = (uint16_t)color;
        }
    }
}

static int blit_impl(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint32_t *buf)
{
    if (!fb_ok) return -1;
    if (x >= fb_width || y >= fb_height) return -1;
    if (x + w > fb_width)  w = fb_width  - x;
    if (y + h > fb_height) h = fb_height - y;
    for (uint32_t yy = 0; yy < h; yy++) {
        const uint32_t *src = buf + (uint64_t)yy * w;
        uint8_t *p = (uint8_t *)fb_mem + (uint64_t)(y + yy) * fb_pitch
                                       + (uint64_t)x * (fb_bpp / 8);
        if (fb_bpp == 32) {
            volatile uint32_t *q = (volatile uint32_t *)p;
            for (uint32_t xx = 0; xx < w; xx++) q[xx] = rgb_to_fb(src[xx]);
        } else if (fb_bpp == 24) {
            for (uint32_t xx = 0; xx < w; xx++) {
                uint32_t c = rgb_to_fb(src[xx]);
                p[xx*3+0] = (uint8_t)( c        & 0xFF);
                p[xx*3+1] = (uint8_t)((c >> 8)  & 0xFF);
                p[xx*3+2] = (uint8_t)((c >> 16) & 0xFF);
            }
        } else if (fb_bpp == 16) {
            volatile uint16_t *q = (volatile uint16_t *)p;
            for (uint32_t xx = 0; xx < w; xx++) q[xx] = (uint16_t)rgb_to_fb(src[xx]);
        }
    }
    return 0;
}

void gfx_putpixel(uint32_t x, uint32_t y, uint32_t rgb)
{
    cursor_guard_begin((int)x, (int)y, 1, 1);
    putpixel_impl(x, y, rgb);
    cursor_guard_end();
}

void gfx_fillrect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb)
{
    cursor_guard_begin((int)x, (int)y, (int)w, (int)h);
    fillrect_impl(x, y, w, h, rgb);
    cursor_guard_end();
}

int gfx_blit(uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint32_t *buf)
{
    cursor_guard_begin((int)x, (int)y, (int)w, (int)h);
    int r = blit_impl(x, y, w, h, buf);
    cursor_guard_end();
    return r;
}

void gfx_draw_glyph8x16(uint32_t x, uint32_t y, const uint8_t rows[16], uint32_t fg_raw, uint32_t bg_raw)
{
    if (!fb_ok || x + 8 > fb_width || y + 16 > fb_height) return;
    cursor_guard_begin((int)x, (int)y, 8, 16);

    volatile uint8_t *line = fb_mem + (uint64_t)y * fb_pitch + (uint64_t)x * (fb_bpp / 8);
    if (fb_bpp == 32) {
        for (int r = 0; r < 16; r++) {
            volatile uint32_t *p = (volatile uint32_t *)line;
            uint8_t bits = rows[r];
            p[0] = (bits & 0x80) ? fg_raw : bg_raw;
            p[1] = (bits & 0x40) ? fg_raw : bg_raw;
            p[2] = (bits & 0x20) ? fg_raw : bg_raw;
            p[3] = (bits & 0x10) ? fg_raw : bg_raw;
            p[4] = (bits & 0x08) ? fg_raw : bg_raw;
            p[5] = (bits & 0x04) ? fg_raw : bg_raw;
            p[6] = (bits & 0x02) ? fg_raw : bg_raw;
            p[7] = (bits & 0x01) ? fg_raw : bg_raw;
            line += fb_pitch;
        }
    } else {
        for (int r = 0; r < 16; r++) {
            uint8_t bits = rows[r];
            for (int col = 0; col < 8; col++) {
                uint32_t raw = (bits & (0x80u >> col)) ? fg_raw : bg_raw;
                volatile uint8_t *p = line + col * (fb_bpp / 8);
                if (fb_bpp == 24) {
                    p[0] = (uint8_t)(raw & 0xFF);
                    p[1] = (uint8_t)((raw >> 8) & 0xFF);
                    p[2] = (uint8_t)((raw >> 16) & 0xFF);
                } else {
                    *(volatile uint16_t *)p = (uint16_t)raw;
                }
            }
            line += fb_pitch;
        }
    }

    cursor_guard_end();
}

void gfx_map(void)
{
    if (!fb_ok) return;
    const bootinfo_t *bi = bootinfo_get();
    uint64_t start = bi->fb_addr & ~0xFFFULL;
    uint64_t size  = (uint64_t)bi->fb_pitch * bi->fb_height;
    uint64_t end   = (bi->fb_addr + size + 0xFFFULL) & ~0xFFFULL;
    for (uint64_t p = start; p < end; p += 0x1000) {
        vmm_map(p, p, PAGE_WRITE);
    }
}
