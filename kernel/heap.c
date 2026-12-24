#include "heap.h"
#include <stdint.h>

#define HEAP_SIZE  (2u * 1024 * 1024)
#define HEAP_ALIGN 16u

typedef struct block_header {
    size_t size;
    int free;
    struct block_header *next;
    struct block_header *prev;
} block_header_t;

static uint8_t heap_arena[HEAP_SIZE] __attribute__((aligned(HEAP_ALIGN)));
static block_header_t *heap_head = 0;
static int heap_ready = 0;

static inline size_t align_up(size_t n, size_t a)
{
    return (n + (a - 1)) & ~(a - 1);
}

static inline uint64_t heap_lock(void)
{
    uint64_t flags;
    __asm__ volatile ("pushfq; pop %0; cli" : "=r"(flags) :: "memory");
    return flags;
}

static inline void heap_unlock(uint64_t flags)
{

    __asm__ volatile ("push %0; popfq" : : "r"(flags) : "memory", "cc");
}

void heap_init(void)
{
    block_header_t *first = (block_header_t *)(void *)heap_arena;
    first->size = HEAP_SIZE - sizeof(block_header_t);
    first->free = 1;
    first->next = 0;
    first->prev = 0;
    heap_head = first;
    heap_ready = 1;
}

static void split_block(block_header_t *blk, size_t size)
{
    if (blk->size < size + sizeof(block_header_t) + HEAP_ALIGN) {
        return;
    }

    uint8_t *split_at = (uint8_t *)(void *)blk + sizeof(block_header_t) + size;
    block_header_t *new_blk = (block_header_t *)(void *)split_at;

    new_blk->size = blk->size - size - sizeof(block_header_t);
    new_blk->free = 1;
    new_blk->next = blk->next;
    new_blk->prev = blk;
    if (new_blk->next) {
        new_blk->next->prev = new_blk;
    }

    blk->size = size;
    blk->next = new_blk;
}

void *kmalloc(size_t size)
{
    if (!heap_ready) {
        heap_init();
    }
    if (size == 0) {
        return (void *)0;
    }
    size = align_up(size, HEAP_ALIGN);

    uint64_t flags = heap_lock();

    block_header_t *blk = heap_head;
    while (blk) {
        if (blk->free && blk->size >= size) {
            split_block(blk, size);
            blk->free = 0;
            heap_unlock(flags);
            return (void *)((uint8_t *)(void *)blk + sizeof(block_header_t));
        }
        blk = blk->next;
    }

    heap_unlock(flags);
    return (void *)0;
}

void *kcalloc(size_t nmemb, size_t size)
{
    size_t total = nmemb * size;
    void *ptr = kmalloc(total);
    if (!ptr) {
        return ptr;
    }
    uint8_t *bytes = (uint8_t *)ptr;
    for (size_t i = 0; i < total; i++) {
        bytes[i] = 0;
    }
    return ptr;
}

void kfree(void *ptr)
{
    if (!ptr) {
        return;
    }

    uint64_t flags = heap_lock();

    block_header_t *blk = (block_header_t *)(void *)((uint8_t *)ptr - sizeof(block_header_t));
    blk->free = 1;

    if (blk->next && blk->next->free) {
        blk->size += sizeof(block_header_t) + blk->next->size;
        blk->next = blk->next->next;
        if (blk->next) {
            blk->next->prev = blk;
        }
    }

    if (blk->prev && blk->prev->free) {
        blk->prev->size += sizeof(block_header_t) + blk->size;
        blk->prev->next = blk->next;
        if (blk->next) {
            blk->next->prev = blk->prev;
        }
    }

    heap_unlock(flags);
}

size_t heap_used_bytes(void)
{
    if (!heap_ready) {
        return 0;
    }
    size_t used = 0;
    for (block_header_t *blk = heap_head; blk; blk = blk->next) {
        if (!blk->free) {
            used += blk->size;
        }
    }
    return used;
}

size_t heap_free_bytes(void)
{
    if (!heap_ready) {
        return HEAP_SIZE;
    }
    size_t free_bytes = 0;
    for (block_header_t *blk = heap_head; blk; blk = blk->next) {
        if (blk->free) {
            free_bytes += blk->size;
        }
    }
    return free_bytes;
}
