#include "sfs.h"
#include "blockdev.h"
#include "kprintf.h"
#include "kstring.h"

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t total_blocks;
    uint32_t bitmap_start_block;
    uint32_t bitmap_blocks;
    uint32_t root_dir_block;
} sfs_superblock_t;

typedef struct __attribute__((packed)) {
    uint8_t  type;
    char     name[SFS_NAME_MAX];
    uint32_t start_block;
    uint32_t size;
} sfs_dirent_t;

#define SFS_ENTRIES_PER_BLOCK ((SFS_BLOCK_SIZE - 4u) / sizeof(sfs_dirent_t))
#define SFS_PAYLOAD_PER_BLOCK (SFS_BLOCK_SIZE - 4u)

#define SFS_MAX_DISK_BLOCKS   65536u
#define SFS_MAX_BITMAP_BYTES  (SFS_MAX_DISK_BLOCKS / 8u)

static sfs_superblock_t sb;

static uint8_t bitmap[SFS_MAX_BITMAP_BYTES];
static int mounted = 0;

static inline uint32_t block_next(const uint8_t *buf)
{

    uint32_t next;
    const uint8_t *p = buf + SFS_BLOCK_SIZE - 4;
    next = ((uint32_t)p[0]) | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return next;
}

static inline void block_set_next(uint8_t *buf, uint32_t next)
{
    uint8_t *p = buf + SFS_BLOCK_SIZE - 4;
    p[0] = (uint8_t)(next & 0xFF);
    p[1] = (uint8_t)((next >> 8) & 0xFF);
    p[2] = (uint8_t)((next >> 16) & 0xFF);
    p[3] = (uint8_t)((next >> 24) & 0xFF);
}

static void zero_block(uint8_t *buf)
{
    for (uint32_t i = 0; i < SFS_BLOCK_SIZE; i++) {
        buf[i] = 0;
    }
}

static inline int bitmap_test(uint32_t block)
{
    return (bitmap[block / 8] >> (block % 8)) & 1;
}

static inline void bitmap_set(uint32_t block)
{
    bitmap[block / 8] |= (uint8_t)(1u << (block % 8));
}

static inline void bitmap_clear(uint32_t block)
{
    bitmap[block / 8] &= (uint8_t)~(1u << (block % 8));
}

static void flush_bitmap(void)
{

    for (uint32_t i = 0; i < sb.bitmap_blocks; i++) {
        blk_write_sector(sb.bitmap_start_block + i, bitmap + (uint64_t)i * SFS_BLOCK_SIZE);
    }
}

static uint32_t alloc_block(void)
{

    for (uint32_t b = sb.root_dir_block + 1; b < sb.total_blocks; b++) {
        if (!bitmap_test(b)) {
            bitmap_set(b);
            flush_bitmap();
            return b;
        }
    }
    return 0;
}

static void free_block(uint32_t block)
{
    if (block == 0) return;
    bitmap_clear(block);
    flush_bitmap();
}

static void free_chain(uint32_t start)
{

    uint8_t buf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    uint32_t cur = start;
    while (cur != 0) {
        blk_read_sector(cur, buf);
        uint32_t next = block_next(buf);
        free_block(cur);
        cur = next;
    }
}

static int find_dirent(const char *name, sfs_dirent_t *out_entry, uint32_t *out_block, uint32_t *out_index)
{
    uint8_t buf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    uint32_t block = sb.root_dir_block;

    while (block != 0) {
        blk_read_sector(block, buf);
        sfs_dirent_t *entries = (sfs_dirent_t *)buf;

        for (uint32_t i = 0; i < SFS_ENTRIES_PER_BLOCK; i++) {
            if (entries[i].type == SFS_TYPE_FILE && kstreq(entries[i].name, name)) {
                if (out_entry) *out_entry = entries[i];
                if (out_block) *out_block = block;
                if (out_index) *out_index = i;
                return 0;
            }
        }
        block = block_next(buf);
    }
    return -1;
}

static int find_free_slot(uint32_t *out_block, uint32_t *out_index)
{
    uint8_t buf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));

    uint8_t prev_buf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    uint32_t block = sb.root_dir_block;
    uint32_t prev_block = 0;

    while (block != 0) {
        blk_read_sector(block, buf);
        sfs_dirent_t *entries = (sfs_dirent_t *)buf;

        for (uint32_t i = 0; i < SFS_ENTRIES_PER_BLOCK; i++) {
            if (entries[i].type == SFS_TYPE_FREE) {
                *out_block = block;
                *out_index = i;
                return 0;
            }
        }

        prev_block = block;
        for (uint32_t i = 0; i < SFS_BLOCK_SIZE; i++) prev_buf[i] = buf[i];
        block = block_next(buf);
    }

    uint32_t new_block = alloc_block();
    if (new_block == 0) {
        return -1;
    }

    uint8_t new_buf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    zero_block(new_buf);
    block_set_next(new_buf, 0);
    blk_write_sector(new_block, new_buf);

    block_set_next(prev_buf, new_block);
    blk_write_sector(prev_block, prev_buf);

    *out_block = new_block;
    *out_index = 0;
    return 0;
}

static void write_dirent(uint32_t block, uint32_t index, const sfs_dirent_t *entry)
{

    uint8_t buf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    blk_read_sector(block, buf);
    sfs_dirent_t *entries = (sfs_dirent_t *)buf;
    entries[index] = *entry;
    blk_write_sector(block, buf);
}

int sfs_mount(void)
{
    uint8_t buf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    if (blk_read_sector(0, buf) != 0) {
        return -1;
    }

    sfs_superblock_t *disk_sb = (sfs_superblock_t *)buf;
    if (disk_sb->magic != SFS_MAGIC) {
        return -1;
    }
    if ((uint64_t)disk_sb->bitmap_blocks * SFS_BLOCK_SIZE > SFS_MAX_BITMAP_BYTES) {
        return -1;
    }

    sb = *disk_sb;

    for (uint32_t i = 0; i < sb.bitmap_blocks; i++) {
        blk_read_sector(sb.bitmap_start_block + i, bitmap + (uint64_t)i * SFS_BLOCK_SIZE);
    }

    mounted = 1;
    return 0;
}

int sfs_format(uint32_t total_disk_blocks)
{
    if (total_disk_blocks > SFS_MAX_DISK_BLOCKS) {
        total_disk_blocks = SFS_MAX_DISK_BLOCKS;
    }
    if (total_disk_blocks < 16) {
        return -1;
    }

    uint32_t bitmap_bytes  = (total_disk_blocks + 7u) / 8u;
    uint32_t bitmap_blocks = (bitmap_bytes + SFS_BLOCK_SIZE - 1u) / SFS_BLOCK_SIZE;

    sb.magic              = SFS_MAGIC;
    sb.total_blocks       = total_disk_blocks;
    sb.bitmap_start_block = 1;
    sb.bitmap_blocks      = bitmap_blocks;
    sb.root_dir_block     = 1 + bitmap_blocks;

    for (uint32_t i = 0; i < SFS_MAX_BITMAP_BYTES; i++) {
        bitmap[i] = 0;
    }

    uint32_t reserved = sb.root_dir_block + 1;
    for (uint32_t b = 0; b < reserved && b < total_disk_blocks; b++) {
        bitmap_set(b);
    }

    flush_bitmap();

    uint8_t root_buf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    zero_block(root_buf);
    block_set_next(root_buf, 0);
    blk_write_sector(sb.root_dir_block, root_buf);

    uint8_t sb_buf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    zero_block(sb_buf);
    *(sfs_superblock_t *)sb_buf = sb;
    blk_write_sector(0, sb_buf);

    mounted = 1;
    return 0;
}

int sfs_create(const char *name)
{
    if (!mounted) return -1;
    if (find_dirent(name, 0, 0, 0) == 0) return -1;

    uint32_t block, index;
    if (find_free_slot(&block, &index) != 0) return -1;

    sfs_dirent_t entry;
    entry.type = SFS_TYPE_FILE;
    kstrcopy(entry.name, name, SFS_NAME_MAX);
    entry.start_block = 0;
    entry.size = 0;

    write_dirent(block, index, &entry);
    return 0;
}

int sfs_open(const char *name, sfs_file_t *out)
{
    if (!mounted) return -1;

    sfs_dirent_t entry;
    uint32_t block, index;
    if (find_dirent(name, &entry, &block, &index) != 0) {
        return -1;
    }

    out->start_block  = entry.start_block;
    out->size         = entry.size;
    out->dirent_block = block;
    out->dirent_index = index;
    return 0;
}

uint32_t sfs_read_at(sfs_file_t *file, uint32_t offset, void *buf, uint32_t len)
{
    if (!mounted) return 0;
    if (offset >= file->size) return 0;
    if (offset + len > file->size) len = file->size - offset;

    uint8_t *out = (uint8_t *)buf;
    uint8_t blockbuf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    uint32_t block = file->start_block;

    uint32_t blocks_to_skip = offset / SFS_PAYLOAD_PER_BLOCK;
    uint32_t offset_in_block = offset % SFS_PAYLOAD_PER_BLOCK;

    while (blocks_to_skip > 0 && block != 0) {
        blk_read_sector(block, blockbuf);
        block = block_next(blockbuf);
        blocks_to_skip--;
    }

    uint32_t remaining = len;
    int first_block = 1;

    while (remaining > 0 && block != 0) {
        blk_read_sector(block, blockbuf);

        uint32_t start_in_block = first_block ? offset_in_block : 0;
        uint32_t avail_in_block = SFS_PAYLOAD_PER_BLOCK - start_in_block;
        uint32_t chunk = (remaining < avail_in_block) ? remaining : avail_in_block;

        for (uint32_t i = 0; i < chunk; i++) out[i] = blockbuf[start_in_block + i];

        out += chunk;
        remaining -= chunk;
        block = block_next(blockbuf);
        first_block = 0;
    }

    return len - remaining;
}

uint32_t sfs_read(sfs_file_t *file, void *buf, uint32_t len)
{
    return sfs_read_at(file, 0, buf, len);
}

int sfs_write(sfs_file_t *file, const void *buf, uint32_t len)
{
    if (!mounted) return -1;

    if (file->start_block != 0) {
        free_chain(file->start_block);
        file->start_block = 0;
    }

    const uint8_t *in = (const uint8_t *)buf;
    uint32_t remaining = len;
    uint32_t first_block = 0;
    uint32_t prev_block = 0;

    while (remaining > 0) {
        uint32_t block = alloc_block();
        if (block == 0) {

            if (first_block != 0) free_chain(first_block);
            return -1;
        }
        if (first_block == 0) first_block = block;

        uint8_t blockbuf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
        zero_block(blockbuf);

        uint32_t chunk = (remaining < SFS_PAYLOAD_PER_BLOCK) ? remaining : SFS_PAYLOAD_PER_BLOCK;
        for (uint32_t i = 0; i < chunk; i++) blockbuf[i] = in[i];
        block_set_next(blockbuf, 0);
        blk_write_sector(block, blockbuf);

        if (prev_block != 0) {
            uint8_t prevbuf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
            blk_read_sector(prev_block, prevbuf);
            block_set_next(prevbuf, block);
            blk_write_sector(prev_block, prevbuf);
        }

        prev_block = block;
        in += chunk;
        remaining -= chunk;
    }

    file->start_block = first_block;
    file->size = len;

    uint8_t dbuf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    blk_read_sector(file->dirent_block, dbuf);
    sfs_dirent_t *entries = (sfs_dirent_t *)dbuf;
    entries[file->dirent_index].start_block = file->start_block;
    entries[file->dirent_index].size        = file->size;
    blk_write_sector(file->dirent_block, dbuf);

    return 0;
}

int sfs_append(sfs_file_t *file, const void *buf, uint32_t len)
{
    if (!mounted) return -1;
    if (len == 0) return 0;

    if (file->start_block == 0) {
        return sfs_write(file, buf, len);
    }

    const uint8_t *in = (const uint8_t *)buf;
    uint32_t remaining = len;
    uint32_t original_size = file->size;

    uint8_t blockbuf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    uint32_t block = file->start_block;
    uint32_t last_block = block;
    uint32_t next;
    do {
        blk_read_sector(block, blockbuf);
        last_block = block;
        next = block_next(blockbuf);
        if (next != 0) block = next;
    } while (next != 0);

    uint32_t used_in_last = original_size % SFS_PAYLOAD_PER_BLOCK;

    uint32_t space_in_last = (original_size > 0 && used_in_last == 0)
        ? 0
        : (SFS_PAYLOAD_PER_BLOCK - used_in_last);

    uint32_t prev_block = last_block;

    if (space_in_last > 0 && remaining > 0) {
        uint32_t chunk = (remaining < space_in_last) ? remaining : space_in_last;
        for (uint32_t i = 0; i < chunk; i++) blockbuf[used_in_last + i] = in[i];
        blk_write_sector(last_block, blockbuf);
        in += chunk;
        remaining -= chunk;
    }

    while (remaining > 0) {
        uint32_t new_block = alloc_block();
        if (new_block == 0) {

            file->size = original_size + (len - remaining);
            uint8_t dbuf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
            blk_read_sector(file->dirent_block, dbuf);
            ((sfs_dirent_t *)dbuf)[file->dirent_index].size = file->size;
            blk_write_sector(file->dirent_block, dbuf);
            return -1;
        }

        uint8_t newbuf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
        zero_block(newbuf);
        uint32_t chunk = (remaining < SFS_PAYLOAD_PER_BLOCK) ? remaining : SFS_PAYLOAD_PER_BLOCK;
        for (uint32_t i = 0; i < chunk; i++) newbuf[i] = in[i];
        block_set_next(newbuf, 0);
        blk_write_sector(new_block, newbuf);

        uint8_t prevbuf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
        blk_read_sector(prev_block, prevbuf);
        block_set_next(prevbuf, new_block);
        blk_write_sector(prev_block, prevbuf);

        prev_block = new_block;
        in += chunk;
        remaining -= chunk;
    }

    file->size = original_size + len;
    uint8_t dbuf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    blk_read_sector(file->dirent_block, dbuf);
    ((sfs_dirent_t *)dbuf)[file->dirent_index].size = file->size;
    blk_write_sector(file->dirent_block, dbuf);

    return 0;
}

int sfs_delete(const char *name)
{
    if (!mounted) return -1;

    sfs_dirent_t entry;
    uint32_t block, index;
    if (find_dirent(name, &entry, &block, &index) != 0) {
        return -1;
    }

    if (entry.start_block != 0) {
        free_chain(entry.start_block);
    }

    sfs_dirent_t freed;
    freed.type = SFS_TYPE_FREE;
    for (uint32_t i = 0; i < SFS_NAME_MAX; i++) freed.name[i] = '\0';
    freed.start_block = 0;
    freed.size = 0;

    write_dirent(block, index, &freed);
    return 0;
}

int sfs_list_into(sfs_info_t *out, int max)
{
    if (!mounted) return -1;

    uint8_t buf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    uint32_t block = sb.root_dir_block;
    int count = 0;

    while (block != 0 && count < max) {
        blk_read_sector(block, buf);
        sfs_dirent_t *entries = (sfs_dirent_t *)buf;

        for (uint32_t i = 0; i < SFS_ENTRIES_PER_BLOCK && count < max; i++) {
            if (entries[i].type != SFS_TYPE_FILE) continue;
            int n = 0;
            for (; n < (int)SFS_NAME_MAX - 1 && entries[i].name[n]; n++) out[count].name[n] = entries[i].name[n];
            out[count].name[n] = 0;
            out[count].size = entries[i].size;
            count++;
        }
        block = block_next(buf);
    }
    return count;
}

void sfs_list(void)
{
    if (!mounted) {
        kprintf("sfs: not mounted\n");
        return;
    }

    uint8_t buf[SFS_BLOCK_SIZE] __attribute__((aligned(4)));
    uint32_t block = sb.root_dir_block;
    int count = 0;

    while (block != 0) {
        blk_read_sector(block, buf);
        sfs_dirent_t *entries = (sfs_dirent_t *)buf;

        for (uint32_t i = 0; i < SFS_ENTRIES_PER_BLOCK; i++) {
            if (entries[i].type == SFS_TYPE_FILE) {
                kprintf("  %s (%u bytes)\n", entries[i].name, (unsigned int)entries[i].size);
                count++;
            }
        }
        block = block_next(buf);
    }

    if (count == 0) {
        kprintf("  (empty)\n");
    }
}
