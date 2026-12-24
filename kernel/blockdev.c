#include "blockdev.h"
#include "ata.h"
#include "xhci.h"
#include "pit.h"
#include "scheduler.h"
#include "heap.h"
#include "kprintf.h"

#define BLK_USB_WAIT_TIMEOUT_MS 4000

#define BLK_SFS_PART_TYPE 0xDAu

static blk_backend_t g_backend = BLK_BACKEND_NONE;
static uint32_t g_sector_count = 0;

static uint32_t g_part_lba = 0;

static uint8_t *g_usb_native_buf = 0;
static uint32_t g_usb_native_block_size = 0;

static int raw_read_sector(uint32_t lba, void *buffer);
static int raw_write_sector(uint32_t lba, const void *buffer);

static uint32_t le32(const uint8_t *p)
{
    return ((uint32_t)p[0]) | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void blk_find_sfs_partition(void)
{
    uint8_t mbr[BLK_SECTOR_SIZE] __attribute__((aligned(4)));
    uint32_t dev_sectors = g_sector_count;

    if (raw_read_sector(0, mbr) != 0) {
        kprintf("blockdev: couldn't read sector 0 of USB drive, not using it\n");
        g_backend = BLK_BACKEND_NONE;
        g_sector_count = 0;
        return;
    }

    if (mbr[510] != 0x55 || mbr[511] != 0xAA) {
        return;
    }

    for (int i = 0; i < 4; i++) {
        const uint8_t *e = mbr + 446 + 16 * i;
        uint32_t start = le32(e + 8);
        uint32_t count = le32(e + 12);

        if (e[4] != BLK_SFS_PART_TYPE || count < 16 || start >= dev_sectors) {
            continue;
        }

        if (count > dev_sectors - start) {
            count = dev_sectors - start;
        }

        g_part_lba = start;
        g_sector_count = count;

        kprintf("blockdev: SFS partition %d on USB drive at sector %u (%u sectors)\n",
                i + 1, (unsigned int)start, (unsigned int)count);
        return;
    }

    kprintf("blockdev: USB drive has a partition table but no SFS partition (type 0xDA), disabling USB\n");
    g_backend = BLK_BACKEND_NONE;
    g_sector_count = 0;
}

static void blk_select_usb(void)
{
    g_backend = BLK_BACKEND_USB;
    g_usb_native_block_size = xhci_msc_block_size();

    uint32_t native_sectors = xhci_msc_block_count();
    g_sector_count = (uint32_t)(((uint64_t)native_sectors * g_usb_native_block_size) / BLK_SECTOR_SIZE);

    if (g_usb_native_block_size != BLK_SECTOR_SIZE) {
        g_usb_native_buf = (uint8_t *)kmalloc(g_usb_native_block_size);
        if (!g_usb_native_buf) {
            kprintf("blockdev: out of memory for USB %u-byte native block buffer, USB backend unusable\n",
                    (unsigned int)g_usb_native_block_size);
            g_backend = BLK_BACKEND_NONE;
            g_sector_count = 0;
            return;
        }
    }

    blk_find_sfs_partition();
}

int blk_init(void)
{
    g_backend = BLK_BACKEND_NONE;
    g_sector_count = 0;
    g_part_lba = 0;
    g_usb_native_buf = 0;
    g_usb_native_block_size = 0;

    uint64_t deadline = pit_get_millis() + BLK_USB_WAIT_TIMEOUT_MS;
    while (!xhci_msc_probe_done() && pit_get_millis() < deadline) {
        task_yield();
    }

    if (xhci_msc_ready()) {
        blk_select_usb();
        if (g_backend == BLK_BACKEND_USB) {
            return 0;
        }
    }

    if (ata_init() == 0) {
        g_backend = BLK_BACKEND_ATA;
        g_sector_count = ata_sector_count();
        return 0;
    }

    return -1;
}

blk_backend_t blk_active_backend(void)
{
    return g_backend;
}

uint32_t blk_sector_count(void)
{
    return g_sector_count;
}

static int raw_read_sector(uint32_t lba, void *buffer)
{
    if (g_backend == BLK_BACKEND_ATA) {
        return ata_read_sector(lba, buffer);
    }
    if (g_backend == BLK_BACKEND_USB) {
        if (g_usb_native_block_size == BLK_SECTOR_SIZE) {
            return xhci_msc_read_blocks(lba, 1, buffer);
        }
        uint64_t byte_offset = (uint64_t)lba * BLK_SECTOR_SIZE;
        uint32_t native_lba = (uint32_t)(byte_offset / g_usb_native_block_size);
        uint32_t offset_in_native = (uint32_t)(byte_offset % g_usb_native_block_size);
        if (!g_usb_native_buf || xhci_msc_read_blocks(native_lba, 1, g_usb_native_buf) != 0) {
            return -1;
        }
        uint8_t *dst = (uint8_t *)buffer;
        for (uint32_t i = 0; i < BLK_SECTOR_SIZE; i++) {
            dst[i] = g_usb_native_buf[offset_in_native + i];
        }
        return 0;
    }
    return -1;
}

static int raw_write_sector(uint32_t lba, const void *buffer)
{
    if (g_backend == BLK_BACKEND_ATA) {
        return ata_write_sector(lba, buffer);
    }
    if (g_backend == BLK_BACKEND_USB) {
        if (g_usb_native_block_size == BLK_SECTOR_SIZE) {
            return xhci_msc_write_blocks(lba, 1, buffer);
        }
        uint64_t byte_offset = (uint64_t)lba * BLK_SECTOR_SIZE;
        uint32_t native_lba = (uint32_t)(byte_offset / g_usb_native_block_size);
        uint32_t offset_in_native = (uint32_t)(byte_offset % g_usb_native_block_size);
        if (!g_usb_native_buf || xhci_msc_read_blocks(native_lba, 1, g_usb_native_buf) != 0) {
            return -1;
        }
        const uint8_t *src = (const uint8_t *)buffer;
        for (uint32_t i = 0; i < BLK_SECTOR_SIZE; i++) {
            g_usb_native_buf[offset_in_native + i] = src[i];
        }
        return xhci_msc_write_blocks(native_lba, 1, g_usb_native_buf);
    }
    return -1;
}

int blk_read_sector(uint32_t lba, void *buffer)
{
    if (g_backend == BLK_BACKEND_USB) {
        if (lba >= g_sector_count) return -1;
        return raw_read_sector(lba + g_part_lba, buffer);
    }
    return raw_read_sector(lba, buffer);
}

int blk_write_sector(uint32_t lba, const void *buffer)
{
    if (g_backend == BLK_BACKEND_USB) {
        if (lba >= g_sector_count) return -1;
        return raw_write_sector(lba + g_part_lba, buffer);
    }
    return raw_write_sector(lba, buffer);
}
