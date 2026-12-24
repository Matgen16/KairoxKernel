#include "tss.h"
#include "gdt.h"

typedef struct __attribute__((packed)) {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist1;
    uint64_t ist2;
    uint64_t ist3;
    uint64_t ist4;
    uint64_t ist5;
    uint64_t ist6;
    uint64_t ist7;
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t io_map_base;
} tss_t;

static tss_t tss;

void tss_init(uint64_t kernel_stack_top)
{

    uint8_t *raw = (uint8_t *)&tss;
    for (uint32_t i = 0; i < sizeof(tss_t); i++) {
        raw[i] = 0;
    }

    tss.rsp0 = kernel_stack_top;
    tss.io_map_base = sizeof(tss_t);

    gdt_set_tss((uint64_t)(uintptr_t)&tss, sizeof(tss_t) - 1);
}

void tss_set_kernel_stack(uint64_t rsp0)
{
    tss.rsp0 = rsp0;
}
