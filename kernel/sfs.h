#ifndef SFS_H
#define SFS_H

#include <stdint.h>

#define SFS_BLOCK_SIZE   512u
#define SFS_NAME_MAX     27u
#define SFS_MAGIC        0x31534653u

#define SFS_TYPE_FREE 0u
#define SFS_TYPE_FILE 1u

typedef struct {
    uint32_t start_block;
    uint32_t size;
    uint32_t dirent_block;
    uint32_t dirent_index;
} sfs_file_t;

int sfs_mount(void);

int sfs_format(uint32_t total_disk_blocks);

int sfs_create(const char *name);

int sfs_open(const char *name, sfs_file_t *out);

uint32_t sfs_read(sfs_file_t *file, void *buf, uint32_t len);

uint32_t sfs_read_at(sfs_file_t *file, uint32_t offset, void *buf, uint32_t len);

int sfs_write(sfs_file_t *file, const void *buf, uint32_t len);

int sfs_append(sfs_file_t *file, const void *buf, uint32_t len);

int sfs_delete(const char *name);

void sfs_list(void);

typedef struct {
    char     name[SFS_NAME_MAX];
    uint32_t size;
} sfs_info_t;
int sfs_list_into(sfs_info_t *out, int max);

#endif
