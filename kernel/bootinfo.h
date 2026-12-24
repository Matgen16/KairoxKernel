#ifndef BOOTINFO_H
#define BOOTINFO_H

#include <stdint.h>

#define BOOTINFO_MAX_MMAP 256

#define BOOT_PROTO_NONE 0
#define BOOT_PROTO_MB1  1
#define BOOT_PROTO_MB2  2

#define BOOT_MEM_AVAILABLE 1

typedef struct {
    uint64_t addr;
    uint64_t len;
    uint32_t type;
} bootinfo_mmap_t;

#define BOOT_FB_NONE 0
#define BOOT_FB_RGB  1
#define BOOT_FB_TEXT 2

typedef struct {
    int      proto;
    int      uefi;

    int      mmap_count;
    bootinfo_mmap_t mmap[BOOTINFO_MAX_MMAP];

    int      have_basic_mem;
    uint32_t mem_lower_kb;
    uint32_t mem_upper_kb;

    int      fb_type;
    uint64_t fb_addr;
    uint32_t fb_pitch;
    uint32_t fb_width;
    uint32_t fb_height;
    uint8_t  fb_bpp;
    uint8_t  fb_red_pos,   fb_red_size;
    uint8_t  fb_green_pos, fb_green_size;
    uint8_t  fb_blue_pos,  fb_blue_size;
} bootinfo_t;

void bootinfo_init(uint32_t magic, uint32_t info_ptr);

const bootinfo_t *bootinfo_get(void);

#endif
