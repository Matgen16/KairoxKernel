#ifndef E1000_H
#define E1000_H

#include <stdint.h>

#define E1000_MAX_FRAME 1514
#define E1000_MIN_FRAME 60

int e1000_init(void);

int e1000_present(void);

int e1000_get_mac(uint8_t mac_out[6]);

int e1000_link_up(void);

int e1000_send(const void *frame, uint32_t len);

uint32_t e1000_recv(void *buf, uint32_t maxlen);

void e1000_print_status(void);

#endif
