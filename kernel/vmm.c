#include "vmm.h"
#include "pmm.h"
#include "kprintf.h"

#define ENTRIES 512

#define IDENTITY_PT_COUNT 8

static uint64_t pml4[ENTRIES]                      __attribute__((aligned(4096)));
static uint64_t pdpt[ENTRIES]                      __attribute__((aligned(4096)));
static uint64_t pd[ENTRIES]                        __attribute__((aligned(4096)));
static uint64_t identity_pts[IDENTITY_PT_COUNT][ENTRIES] __attribute__((aligned(4096)));

static inline uint64_t pml4_index(uint64_t v) { return (v >> 39) & 0x1FF; }
static inline uint64_t pdpt_index(uint64_t v) { return (v >> 30) & 0x1FF; }
static inline uint64_t pd_index(uint64_t v)   { return (v >> 21) & 0x1FF; }
static inline uint64_t pt_index(uint64_t v)   { return (v >> 12) & 0x1FF; }

static inline uint64_t *table_at(uint64_t entry)
{

    return (uint64_t *)(uintptr_t)(entry & ~0xFFFULL);
}

static inline void invlpg(uint64_t addr)
{

    __asm__ volatile ("invlpg (%0)" : : "r"(addr) : "memory");
}

static inline uint64_t current_cr3(void)
{
    uint64_t cr3;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(cr3));
    return cr3;
}

static void zero_table(uint64_t *tbl)
{
    for (int i = 0; i < ENTRIES; i++) {
        tbl[i] = 0;
    }
}

void vmm_init(void)
{
    zero_table(pml4);
    zero_table(pdpt);
    zero_table(pd);

    for (int i = 0; i < IDENTITY_PT_COUNT; i++) {
        for (int j = 0; j < ENTRIES; j++) {
            uint64_t phys = (uint64_t)i * 0x200000ULL + (uint64_t)j * 0x1000ULL;
            identity_pts[i][j] = phys | PAGE_PRESENT | PAGE_WRITE;
        }
        pd[i] = ((uint64_t)(uintptr_t)&identity_pts[i]) | PAGE_PRESENT | PAGE_WRITE | PAGE_USER;
    }

    pdpt[0] = ((uint64_t)(uintptr_t)&pd)   | PAGE_PRESENT | PAGE_WRITE | PAGE_USER;
    pml4[0] = ((uint64_t)(uintptr_t)&pdpt) | PAGE_PRESENT | PAGE_WRITE | PAGE_USER;

    vmm_switch_address_space(pml4);
}

address_space_t vmm_kernel_space(void)
{
    return pml4;
}

address_space_t vmm_new_address_space(void)
{
    void *frame = pmm_alloc_frame();
    if (!frame) {
        return (address_space_t)0;
    }

    uint64_t *new_pml4 = (uint64_t *)frame;
    zero_table(new_pml4);

    new_pml4[0] = pml4[0];

    return new_pml4;
}

void vmm_switch_address_space(address_space_t space)
{

    if ((uint64_t)(uintptr_t)space == current_cr3()) {
        return;
    }
    __asm__ volatile ("mov %0, %%cr3" : : "r"((uint64_t)(uintptr_t)space) : "memory");
}

address_space_t vmm_current_space(void)
{

    return (address_space_t)(uintptr_t)current_cr3();
}

static uint64_t *get_or_create(uint64_t *parent, uint64_t index)
{
    if (!(parent[index] & PAGE_PRESENT)) {

        void *frame = pmm_alloc_frame();
        if (!frame) {
            return (uint64_t *)0;
        }
        zero_table((uint64_t *)frame);

        parent[index] = ((uint64_t)(uintptr_t)frame) | PAGE_PRESENT | PAGE_WRITE | PAGE_USER;
    }
    return table_at(parent[index]);
}

int vmm_map_in(address_space_t space, uint64_t phys, uint64_t virt, uint32_t flags)
{

    uint64_t *pml4_tbl = space;
    uint64_t *pdpt_tbl = get_or_create(pml4_tbl, pml4_index(virt));
    if (!pdpt_tbl) return -1;

    uint64_t *pd_tbl = get_or_create(pdpt_tbl, pdpt_index(virt));
    if (!pd_tbl) return -1;

    uint64_t *pt_tbl = get_or_create(pd_tbl, pd_index(virt));
    if (!pt_tbl) return -1;

    pt_tbl[pt_index(virt)] = (phys & ~0xFFFULL) | (flags & 0xFFFu) | PAGE_PRESENT;

    if (current_cr3() == (uint64_t)(uintptr_t)space) {
        invlpg(virt);
    }
    return 0;
}

void vmm_unmap_in(address_space_t space, uint64_t virt)
{

    uint64_t *pml4_tbl = space;
    if (!(pml4_tbl[pml4_index(virt)] & PAGE_PRESENT)) return;
    uint64_t *pdpt_tbl = table_at(pml4_tbl[pml4_index(virt)]);

    if (!(pdpt_tbl[pdpt_index(virt)] & PAGE_PRESENT)) return;
    uint64_t *pd_tbl = table_at(pdpt_tbl[pdpt_index(virt)]);

    if (!(pd_tbl[pd_index(virt)] & PAGE_PRESENT)) return;
    uint64_t *pt_tbl = table_at(pd_tbl[pd_index(virt)]);

    pt_tbl[pt_index(virt)] = 0;

    if (current_cr3() == (uint64_t)(uintptr_t)space) {
        invlpg(virt);
    }
}

uint64_t vmm_get_phys_in(address_space_t space, uint64_t virt)
{

    uint64_t *pml4_tbl = space;
    if (!(pml4_tbl[pml4_index(virt)] & PAGE_PRESENT)) return 0;
    uint64_t *pdpt_tbl = table_at(pml4_tbl[pml4_index(virt)]);

    if (!(pdpt_tbl[pdpt_index(virt)] & PAGE_PRESENT)) return 0;
    uint64_t *pd_tbl = table_at(pdpt_tbl[pdpt_index(virt)]);

    if (!(pd_tbl[pd_index(virt)] & PAGE_PRESENT)) return 0;
    uint64_t *pt_tbl = table_at(pd_tbl[pd_index(virt)]);

    uint64_t entry = pt_tbl[pt_index(virt)];
    if (!(entry & PAGE_PRESENT)) return 0;

    return (entry & ~0xFFFULL) | (virt & 0xFFF);
}

int vmm_user_range_ok(address_space_t space, uint64_t addr, uint64_t len)
{

    if (len == 0) {
        return 1;
    }

    uint64_t start = addr & ~0xFFFULL;
    uint64_t end   = (addr + len - 1) & ~0xFFFULL;

    for (uint64_t page = start; ; page += 0x1000) {
        uint64_t *pml4_tbl = space;

        if ((pml4_tbl[pml4_index(page)] & (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER))
            return 0;
        uint64_t *pdpt_tbl = table_at(pml4_tbl[pml4_index(page)]);

        if ((pdpt_tbl[pdpt_index(page)] & (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER))
            return 0;
        uint64_t *pd_tbl = table_at(pdpt_tbl[pdpt_index(page)]);

        if ((pd_tbl[pd_index(page)] & (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER))
            return 0;
        uint64_t *pt_tbl = table_at(pd_tbl[pd_index(page)]);

        if ((pt_tbl[pt_index(page)] & (PAGE_PRESENT | PAGE_USER)) != (PAGE_PRESENT | PAGE_USER))
            return 0;

        if (page == end) break;
    }

    return 1;
}

void vmm_free_address_space(address_space_t space)
{
    uint64_t *pml4_tbl = space;

    for (int i = 1; i < ENTRIES; i++) {
        if (!(pml4_tbl[i] & PAGE_PRESENT)) continue;
        uint64_t *pdpt_tbl = table_at(pml4_tbl[i]);

        for (int j = 0; j < ENTRIES; j++) {
            if (!(pdpt_tbl[j] & PAGE_PRESENT)) continue;
            uint64_t *pd_tbl = table_at(pdpt_tbl[j]);

            for (int k = 0; k < ENTRIES; k++) {
                if (!(pd_tbl[k] & PAGE_PRESENT)) continue;

                pmm_free_frame(table_at(pd_tbl[k]));
                pd_tbl[k] = 0;
            }

            pmm_free_frame(pd_tbl);
            pdpt_tbl[j] = 0;
        }

        pmm_free_frame(pdpt_tbl);
        pml4_tbl[i] = 0;
    }

    pmm_free_frame(pml4_tbl);
}

int vmm_map(uint64_t phys, uint64_t virt, uint32_t flags)
{
    return vmm_map_in(pml4, phys, virt, flags);
}

void vmm_unmap(uint64_t virt)
{
    vmm_unmap_in(pml4, virt);
}

uint64_t vmm_get_phys(uint64_t virt)
{
    return vmm_get_phys_in(pml4, virt);
}

void vmm_page_fault(uint64_t error_code)
{
    uint64_t fault_addr;
    __asm__ volatile ("mov %%cr2, %0" : "=r"(fault_addr));

    kprintf("\n*** PAGE FAULT ***\n");
    kprintf("Address: 0x%x\n", (unsigned int)fault_addr);
    kprintf("Reason:  %s | %s | %s%s\n",
            (error_code & 0x1) ? "protection-violation" : "not-present",
            (error_code & 0x2) ? "write" : "read",
            (error_code & 0x4) ? "user-mode" : "kernel-mode",
            (error_code & 0x10) ? " | instruction-fetch" : "");

    for (;;) {
        __asm__ volatile ("cli; hlt");
    }
}
