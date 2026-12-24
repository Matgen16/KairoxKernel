#ifndef CPUID_H
#define CPUID_H

#include <stdint.h>

typedef struct {
    uint32_t eax, ebx, ecx, edx;
} cpuid_regs_t;

static inline void cpuid(uint32_t leaf, uint32_t subleaf, cpuid_regs_t *out)
{
    uint32_t eax = leaf;
    uint32_t ebx = 0;
    uint32_t ecx = subleaf;
    uint32_t edx = 0;

    __asm__ volatile (
        "cpuid"
        : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx)
        : "0"(eax), "2"(ecx)
        : "memory"
    );

    out->eax = eax;
    out->ebx = ebx;
    out->ecx = ecx;
    out->edx = edx;
}

void cpu_get_vendor(char vendor[13]);

void cpu_get_brand(char brand[49]);

int cpu_logical_count(void);

int cpu_core_count(void);

#endif
