#ifndef VMM_H
#define VMM_H

#include <stdint.h>

#define PAGE_PRESENT 0x1u
#define PAGE_WRITE   0x2u
#define PAGE_USER    0x4u

typedef uint64_t *address_space_t;

void vmm_init(void);

address_space_t vmm_kernel_space(void);

address_space_t vmm_new_address_space(void);

void vmm_switch_address_space(address_space_t space);

address_space_t vmm_current_space(void);

int vmm_user_range_ok(address_space_t space, uint64_t addr, uint64_t len);

int vmm_map_in(address_space_t space, uint64_t phys, uint64_t virt, uint32_t flags);
void vmm_unmap_in(address_space_t space, uint64_t virt);
uint64_t vmm_get_phys_in(address_space_t space, uint64_t virt);

void vmm_free_address_space(address_space_t space);

int vmm_map(uint64_t phys, uint64_t virt, uint32_t flags);
void vmm_unmap(uint64_t virt);
uint64_t vmm_get_phys(uint64_t virt);

void vmm_page_fault(uint64_t error_code);

#endif
