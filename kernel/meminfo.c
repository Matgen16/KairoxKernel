#include "meminfo.h"
#include "bootinfo.h"

extern uint8_t _kernel_start;
extern uint8_t _kernel_end;

void meminfo_collect(meminfo_t *out)
{
    out->total_bytes = 0;
    out->reserved_bytes = 0;
    out->free_bytes = 0;
    out->mmap_available = 0;

    const bootinfo_t *bi = bootinfo_get();

    if (bi->mmap_count > 0) {
        out->mmap_available = 1;
        for (int i = 0; i < bi->mmap_count; i++) {
            if (bi->mmap[i].type == BOOT_MEM_AVAILABLE) {
                out->total_bytes += bi->mmap[i].len;
            }
        }
    } else if (bi->have_basic_mem) {

        out->total_bytes = ((uint64_t)bi->mem_lower_kb + (uint64_t)bi->mem_upper_kb) * 1024ULL;
    }

    uint64_t kernel_start = (uint64_t)(uintptr_t)&_kernel_start;
    uint64_t kernel_end   = (uint64_t)(uintptr_t)&_kernel_end;
    uint64_t kernel_size  = kernel_end - kernel_start;

    out->reserved_bytes = (1ULL * 1024 * 1024) + kernel_size;

    if (out->total_bytes > out->reserved_bytes) {
        out->free_bytes = out->total_bytes - out->reserved_bytes;
    } else {
        out->free_bytes = 0;
    }
}
