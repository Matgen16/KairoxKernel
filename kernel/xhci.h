#ifndef XHCI_H
#define XHCI_H

void xhci_task(void);

int xhci_controller_ready(void);

int xhci_keyboard_ready(void);

int xhci_mouse_ready(void);

void xhci_print_status(void);

int xhci_msc_ready(void);

int xhci_msc_probe_done(void);

uint32_t xhci_msc_block_size(void);

uint32_t xhci_msc_block_count(void);

int xhci_msc_read_blocks(uint32_t lba, uint32_t count, void *buf);

int xhci_msc_write_blocks(uint32_t lba, uint32_t count, const void *buf);

#endif
