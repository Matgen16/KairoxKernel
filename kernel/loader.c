#include <stdint.h>
#include "loader.h"
#include "sfs.h"
#include "vmm.h"
#include "usermode.h"
#include "kprintf.h"

#define PROGRAM_MAX_SIZE   (64u * 1024u)
#define PROGRAM_STACK_SIZE 8192u

static uint8_t program_buf[PROGRAM_MAX_SIZE] __attribute__((aligned(4096)));
static uint8_t program_stack[PROGRAM_STACK_SIZE] __attribute__((aligned(4096)));
static uint32_t program_size = 0;

int program_load(const char *filename)
{
    sfs_file_t f;
    if (sfs_open(filename, &f) != 0) {
        kprintf("run: %s: no such file\n", filename);
        return -1;
    }

    if (f.size == 0) {
        kprintf("run: %s is empty\n", filename);
        return -1;
    }

    if (f.size > PROGRAM_MAX_SIZE) {
        kprintf("run: %s is %u bytes, max is %u\n",
                filename, (unsigned int)f.size, (unsigned int)PROGRAM_MAX_SIZE);
        return -1;
    }

    uint32_t got = sfs_read(&f, program_buf, f.size);
    if (got != f.size) {
        kprintf("run: short read loading %s (got %u of %u bytes)\n",
                filename, (unsigned int)got, (unsigned int)f.size);
        return -1;
    }

    program_size = f.size;
    return 0;
}

void program_task_entry(void)
{

    uint64_t phys_start = (uint64_t)(uintptr_t)program_buf;
    uint32_t num_pages   = (program_size + 0xFFF) / 0x1000;

    for (uint32_t i = 0; i < num_pages; i++) {
        vmm_map(phys_start + (uint64_t)i * 0x1000,
                PROGRAM_LOAD_ADDR + (uint64_t)i * 0x1000,
                PAGE_PRESENT | PAGE_WRITE | PAGE_USER);
    }

    uint64_t stack_phys = (uint64_t)(uintptr_t)program_stack;
    for (uint32_t off = 0; off < PROGRAM_STACK_SIZE; off += 0x1000) {
        vmm_map(stack_phys + off, PROGRAM_STACK_BASE + off, PAGE_PRESENT | PAGE_WRITE | PAGE_USER);
    }

    kprintf("running loaded program at 0x%x...\n", (unsigned int)PROGRAM_LOAD_ADDR);
    enter_usermode(PROGRAM_LOAD_ADDR, PROGRAM_STACK_BASE + PROGRAM_STACK_SIZE);

}
