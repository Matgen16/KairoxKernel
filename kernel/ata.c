#include <stddef.h>
#include "ata.h"
#include "io.h"

#define ATA_DATA        0x1F0
#define ATA_ERROR       0x1F1
#define ATA_SECCOUNT    0x1F2
#define ATA_LBA_LOW     0x1F3
#define ATA_LBA_MID     0x1F4
#define ATA_LBA_HIGH    0x1F5
#define ATA_DRIVE_HEAD  0x1F6
#define ATA_STATUS      0x1F7
#define ATA_COMMAND     0x1F7
#define ATA_ALT_STATUS  0x3F6

#define ATA_CMD_IDENTIFY      0xEC
#define ATA_CMD_READ_SECTORS  0x20
#define ATA_CMD_WRITE_SECTORS 0x30
#define ATA_CMD_CACHE_FLUSH   0xE7

#define ATA_SR_ERR 0x01
#define ATA_SR_DRQ 0x08
#define ATA_SR_DF  0x20
#define ATA_SR_BSY 0x80

#define ATA_MASTER_LBA 0xE0
#define ATA_TIMEOUT_ITERS 1000000

static int disk_present = 0;
static uint32_t total_sectors = 0;

static void ata_io_wait(void)
{

    inb(ATA_ALT_STATUS);
    inb(ATA_ALT_STATUS);
    inb(ATA_ALT_STATUS);
    inb(ATA_ALT_STATUS);
}

static int wait_while_busy(void)
{
    for (int i = 0; i < ATA_TIMEOUT_ITERS; i++) {
        uint8_t status = inb(ATA_STATUS);
        if (status == 0xFF) return -1;
        if (!(status & ATA_SR_BSY)) {
            return 0;
        }
    }
    return -1;
}

static int wait_for_drq(void)
{
    for (int i = 0; i < ATA_TIMEOUT_ITERS; i++) {
        uint8_t status = inb(ATA_STATUS);
        if (status == 0xFF) return -1;
        if (status & (ATA_SR_ERR | ATA_SR_DF)) {
            return -1;
        }
        if (status & ATA_SR_DRQ) {
            return 0;
        }
    }
    return -1;
}

static void select_lba(uint32_t lba, uint8_t sector_count)
{

    outb(ATA_DRIVE_HEAD, (uint8_t)(ATA_MASTER_LBA | ((lba >> 24) & 0x0F)));
    ata_io_wait();
    outb(ATA_SECCOUNT, sector_count);
    outb(ATA_LBA_LOW,  (uint8_t)(lba & 0xFF));
    outb(ATA_LBA_MID,  (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_LBA_HIGH, (uint8_t)((lba >> 16) & 0xFF));
}

int ata_init(void)
{
    disk_present = 0;
    total_sectors = 0;

    outb(ATA_DRIVE_HEAD, ATA_MASTER_LBA);
    ata_io_wait();

    outb(ATA_SECCOUNT, 0);
    outb(ATA_LBA_LOW, 0);
    outb(ATA_LBA_MID, 0);
    outb(ATA_LBA_HIGH, 0);

    outb(ATA_COMMAND, ATA_CMD_IDENTIFY);
    ata_io_wait();

    uint8_t status = inb(ATA_STATUS);
    if (status == 0x00 || status == 0xFF) {

        return -1;
    }

    if (wait_while_busy() != 0) {
        return -1;
    }

    uint8_t mid = inb(ATA_LBA_MID);
    uint8_t high = inb(ATA_LBA_HIGH);
    if (mid != 0x00 || high != 0x00) {
        return -1;
    }

    if (wait_for_drq() != 0) {
        return -1;
    }

    uint16_t identify[256];
    for (int i = 0; i < 256; i++) {
        identify[i] = inw(ATA_DATA);
    }

    total_sectors = ((uint32_t)identify[61] << 16) | identify[60];
    disk_present = (total_sectors > 0);

    return disk_present ? 0 : -1;
}

uint32_t ata_sector_count(void)
{
    return total_sectors;
}

int ata_read_sector(uint32_t lba, void *buffer)
{
    if (!disk_present || buffer == NULL) {
        return -1;
    }

    if (wait_while_busy() != 0) {
        return -1;
    }

    select_lba(lba, 1);
    outb(ATA_COMMAND, ATA_CMD_READ_SECTORS);
    ata_io_wait();

    if (wait_while_busy() != 0 || wait_for_drq() != 0) {
        return -1;
    }

    uint16_t *out = (uint16_t *)buffer;
    for (int i = 0; i < 256; i++) {
        out[i] = inw(ATA_DATA);
    }

    return 0;
}

int ata_write_sector(uint32_t lba, const void *buffer)
{
    if (!disk_present || buffer == NULL) {
        return -1;
    }

    if (wait_while_busy() != 0) {
        return -1;
    }

    select_lba(lba, 1);
    outb(ATA_COMMAND, ATA_CMD_WRITE_SECTORS);
    ata_io_wait();

    if (wait_while_busy() != 0 || wait_for_drq() != 0) {
        return -1;
    }

    const uint16_t *in = (const uint16_t *)buffer;
    for (int i = 0; i < 256; i++) {
        outw(ATA_DATA, in[i]);
    }

    outb(ATA_COMMAND, ATA_CMD_CACHE_FLUSH);
    ata_io_wait();

    if (wait_while_busy() != 0) {
        return -1;
    }

    return 0;
}
