#include <stdint.h>
#include "ring3_demo.h"
#include "vmm.h"
#include "tss.h"
#include "usermode.h"
#include "kprintf.h"
#include "syscall.h"

static inline __attribute__((always_inline)) long usys(long num, long a1, long a2, long a3)
{
    __asm__ volatile (
        "int $0x80"
        : "+a"(num)
        : "D"(a1), "S"(a2), "d"(a3)
        : "memory"
    );
    return num;
}

static const char ring3_hello_msg[]  = "Hello from ring 3, via SYS_WRITE!\n";
static const char ring3_filename[]   = "ring3.txt";
static const char ring3_file_msg[]   = "written from ring 3!\n";

static void ring3_test_entry(void)
{
    long msg_len = 0;
    while (ring3_hello_msg[msg_len] != '\0') msg_len++;

    usys(SYS_WRITE, SYS_FD_STDOUT, (long)(uintptr_t)ring3_hello_msg, msg_len);

    long fd = usys(SYS_OPEN, (long)(uintptr_t)ring3_filename, 0, 0);
    if (fd >= 0) {
        long filemsg_len = 0;
        while (ring3_file_msg[filemsg_len] != '\0') filemsg_len++;

        usys(SYS_WRITE, fd, (long)(uintptr_t)ring3_file_msg, filemsg_len);
        usys(SYS_CLOSE, fd, 0, 0);

        fd = usys(SYS_OPEN, (long)(uintptr_t)ring3_filename, 0, 0);
        if (fd >= 0) {
            char readback[64];
            long got = usys(SYS_READ, fd, (long)(uintptr_t)readback, (long)sizeof(readback));
            if (got > 0) {
                usys(SYS_WRITE, SYS_FD_STDOUT, (long)(uintptr_t)readback, got);
            }
            usys(SYS_CLOSE, fd, 0, 0);
        }
    }

    usys(SYS_EXIT, 0, 0, 0);

    for (;;) { }
}

#define RING3_STACK_SIZE 4096
static uint8_t ring3_stack[RING3_STACK_SIZE] __attribute__((aligned(16)));

void ring3_demo_task_entry(void)
{

    uint64_t code_page = (uint64_t)(uintptr_t)ring3_test_entry & ~0xFFFULL;
    vmm_map(code_page, code_page, PAGE_PRESENT | PAGE_USER);
    vmm_map(code_page + 0x1000, code_page + 0x1000, PAGE_PRESENT | PAGE_USER);

    const void *ring3_rodata[] = { ring3_hello_msg, ring3_filename, ring3_file_msg };
    for (uint32_t i = 0; i < sizeof(ring3_rodata) / sizeof(ring3_rodata[0]); i++) {
        uint64_t page = (uint64_t)(uintptr_t)ring3_rodata[i] & ~0xFFFULL;
        vmm_map(page, page, PAGE_PRESENT | PAGE_USER);
        vmm_map(page + 0x1000, page + 0x1000, PAGE_PRESENT | PAGE_USER);
    }

    uint64_t stack_page = (uint64_t)(uintptr_t)ring3_stack & ~0xFFFULL;
    for (uint64_t off = 0; off <= RING3_STACK_SIZE; off += 0x1000) {
        vmm_map(stack_page + off, stack_page + off, PAGE_PRESENT | PAGE_WRITE | PAGE_USER);
    }

    kprintf("dropping to ring 3...\n");
    enter_usermode((uint64_t)(uintptr_t)ring3_test_entry,
                   (uint64_t)(uintptr_t)(ring3_stack + RING3_STACK_SIZE));

}
