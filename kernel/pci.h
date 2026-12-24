#ifndef PCI_H
#define PCI_H

#include <stdint.h>

typedef struct {
    int found;
    uint16_t vendor_id;
    uint16_t device_id;
    const char *vendor_name;
} gpu_info_t;

void pci_find_gpu(gpu_info_t *out);

typedef struct {
    int found;
    uint8_t bus, slot, func;
    uint16_t vendor_id;
    uint16_t device_id;

    uint64_t bar0_phys;
} pci_device_info_t;

void pci_find_xhci(pci_device_info_t *out);

void pci_find_nic(pci_device_info_t *out);

#endif
