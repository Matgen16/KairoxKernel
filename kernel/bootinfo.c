#include "bootinfo.h"
#include "multiboot.h"

static bootinfo_t info;

static void add_mmap(uint64_t addr, uint64_t len, uint32_t type)
{
    if (len == 0) return;
    if (info.mmap_count >= BOOTINFO_MAX_MMAP) return;
    info.mmap[info.mmap_count].addr = addr;
    info.mmap[info.mmap_count].len  = len;
    info.mmap[info.mmap_count].type = type;
    info.mmap_count++;
}

static void parse_mb1(const multiboot_info_t *mbi)
{
    info.proto = BOOT_PROTO_MB1;

    if (mbi->flags & MULTIBOOT_FLAG_MEM) {
        info.have_basic_mem = 1;
        info.mem_lower_kb = mbi->mem_lower;
        info.mem_upper_kb = mbi->mem_upper;
    }

    if (mbi->flags & MULTIBOOT_FLAG_MMAP) {

        const uint8_t *p   = (const uint8_t *)(uintptr_t)mbi->mmap_addr;
        const uint8_t *end = p + mbi->mmap_length;
        while (p < end) {
            const multiboot_mmap_entry_t *e = (const multiboot_mmap_entry_t *)p;
            add_mmap(e->addr, e->len, e->type);
            p += e->size + 4;
        }
    }

    if ((mbi->flags & MULTIBOOT_FLAG_FB) &&
        mbi->framebuffer_type == MB2_FB_TYPE_RGB &&
        mbi->framebuffer_addr != 0 &&
        (mbi->framebuffer_bpp == 32 || mbi->framebuffer_bpp == 24 || mbi->framebuffer_bpp == 16)) {
        info.fb_type   = BOOT_FB_RGB;
        info.fb_addr   = mbi->framebuffer_addr;
        info.fb_pitch  = mbi->framebuffer_pitch;
        info.fb_width  = mbi->framebuffer_width;
        info.fb_height = mbi->framebuffer_height;
        info.fb_bpp    = mbi->framebuffer_bpp;
        info.fb_red_pos   = mbi->red_pos;   info.fb_red_size   = mbi->red_size;
        info.fb_green_pos = mbi->green_pos; info.fb_green_size = mbi->green_size;
        info.fb_blue_pos  = mbi->blue_pos;  info.fb_blue_size  = mbi->blue_size;
        return;
    }

    info.fb_type = BOOT_FB_TEXT;
}

static void parse_mb2(const uint8_t *base)
{
    info.proto = BOOT_PROTO_MB2;

    uint32_t total = *(const uint32_t *)base;
    const uint8_t *p   = base + 8;
    const uint8_t *end = base + total;

    while (p + sizeof(mb2_tag_t) <= end) {
        const mb2_tag_t *tag = (const mb2_tag_t *)p;
        if (tag->type == MB2_TAG_END) break;
        if (tag->size < sizeof(mb2_tag_t)) break;

        switch (tag->type) {
        case MB2_TAG_BASIC_MEMINFO: {
            const mb2_tag_meminfo_t *t = (const mb2_tag_meminfo_t *)tag;
            info.have_basic_mem = 1;
            info.mem_lower_kb = t->mem_lower;
            info.mem_upper_kb = t->mem_upper;
            break;
        }
        case MB2_TAG_MMAP: {
            const mb2_tag_mmap_t *t = (const mb2_tag_mmap_t *)tag;
            if (t->entry_size >= sizeof(mb2_mmap_entry_t)) {
                const uint8_t *e    = (const uint8_t *)t + sizeof(mb2_tag_mmap_t);
                const uint8_t *eend = (const uint8_t *)t + t->size;

                while (e + t->entry_size <= eend) {
                    const mb2_mmap_entry_t *me = (const mb2_mmap_entry_t *)e;
                    add_mmap(me->addr, me->len, me->type);
                    e += t->entry_size;
                }
            }
            break;
        }
        case MB2_TAG_FRAMEBUFFER: {
            const mb2_tag_fb_t *t = (const mb2_tag_fb_t *)tag;
            if (t->fb_type == MB2_FB_TYPE_RGB && (t->bpp == 32 || t->bpp == 24 || t->bpp == 16)) {
                info.fb_type   = BOOT_FB_RGB;
                info.fb_addr   = t->addr;
                info.fb_pitch  = t->pitch;
                info.fb_width  = t->width;
                info.fb_height = t->height;
                info.fb_bpp    = t->bpp;
                info.fb_red_pos   = t->red_pos;   info.fb_red_size   = t->red_size;
                info.fb_green_pos = t->green_pos; info.fb_green_size = t->green_size;
                info.fb_blue_pos  = t->blue_pos;  info.fb_blue_size  = t->blue_size;
            } else if (t->fb_type == MB2_FB_TYPE_EGA_TEXT) {
                info.fb_type = BOOT_FB_TEXT;
            }
            break;
        }
        case MB2_TAG_EFI64:
        case MB2_TAG_EFI32:

            info.uefi = 1;
            break;
        default:
            break;
        }

        p += (tag->size + 7u) & ~7u;
    }
}

void bootinfo_init(uint32_t magic, uint32_t info_ptr)
{

    uint8_t *raw = (uint8_t *)&info;
    for (uint32_t i = 0; i < sizeof(info); i++) raw[i] = 0;

    if (info_ptr == 0) return;

    if (magic == MULTIBOOT2_BOOTLOADER_MAGIC) {
        parse_mb2((const uint8_t *)(uintptr_t)info_ptr);
    } else if (magic == MULTIBOOT_BOOTLOADER_MAGIC) {
        parse_mb1((const multiboot_info_t *)(uintptr_t)info_ptr);
    }

}

const bootinfo_t *bootinfo_get(void)
{
    return &info;
}
