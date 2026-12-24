#include<stdint.h>
#include"gdt.h"

struct gdt_entry {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_middle;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
} __attribute__((packed));

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static struct gdt_entry gdt[7];
static struct gdt_ptr   gdtp;

extern void gdt_flush(uint64_t gdt_ptr_addr);

static void gdt_set_entry(int idx, uint32_t base, uint32_t limit,
                           uint8_t access, uint8_t granularity)
{

    gdt[idx].base_low    = (uint16_t)(base & 0xFFFF);
    gdt[idx].base_middle = (uint8_t)((base >> 16) & 0xFF);
    gdt[idx].base_high   = (uint8_t)((base >> 24) & 0xFF);
    gdt[idx].limit_low   = (uint16_t)(limit & 0xFFFF);
    gdt[idx].granularity = (uint8_t)(((limit >> 16) & 0x0F) | (granularity & 0xF0));
    gdt[idx].access      = access;
}

void gdt_set_tss(uint64_t base, uint32_t limit)
{

    gdt_set_entry(5, (uint32_t)(base & 0xFFFFFFFF), limit, 0x89, 0x00);

    uint32_t base_upper = (uint32_t)(base >> 32);
    gdt[6].limit_low   = (uint16_t)(base_upper & 0xFFFF);
    gdt[6].base_low    = (uint16_t)((base_upper >> 16) & 0xFFFF);
    gdt[6].base_middle = 0;
    gdt[6].access      = 0;
    gdt[6].granularity = 0;
    gdt[6].base_high   = 0;

    __asm__ volatile ("ltr %%ax" : : "a"((uint16_t)GDT_TSS));
}

void gdt_init(void)
{
    gdtp.limit = sizeof(gdt) - 1;
    gdtp.base  = (uint64_t)&gdt;

    gdt_set_entry(0, 0, 0, 0x00, 0x00);
    gdt_set_entry(1, 0, 0, 0x9A, 0xA0);
    gdt_set_entry(2, 0, 0, 0x92, 0x80);

    gdt_set_entry(3, 0, 0, 0xFA, 0xA0);
    gdt_set_entry(4, 0, 0, 0xF2, 0x80);

    gdt_flush((uint64_t)&gdtp);
}
