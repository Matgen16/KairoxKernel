#ifndef BLOCKDEV_H
#define BLOCKDEV_H

#include <stdint.h>

#define BLK_SECTOR_SIZE 512u

typedef enum {
    BLK_BACKEND_NONE = 0,
    BLK_BACKEND_ATA  = 1,
    BLK_BACKEND_USB  = 2,
} blk_backend_t;

int blk_init(void);

blk_backend_t blk_active_backend(void);

uint32_t blk_sector_count(void);

int blk_read_sector(uint32_t lba, void *buffer);
int blk_write_sector(uint32_t lba, const void *buffer);

#endif
