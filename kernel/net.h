#ifndef NET_H
#define NET_H

#include <stdint.h>

void net_init(void);

void net_task(void);

int net_parse_ip(const char *s, uint8_t out[4]);

const char *net_ip_string(void);

int net_ping(const uint8_t ip[4], uint32_t timeout_ms, uint32_t *rtt_ms);

void net_print_status(void);
void net_arp_print(void);

#endif
