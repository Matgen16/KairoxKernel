#include <stdint.h>
#include "net.h"
#include "e1000.h"
#include "kprintf.h"
#include "pit.h"
#include "scheduler.h"

static uint8_t my_ip[4]   = {10, 0, 2, 15};
static uint8_t netmask[4] = {255, 255, 255, 0};
static uint8_t gateway[4] = {10, 0, 2, 2};
static uint8_t my_mac[6];

static const uint8_t bcast_mac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

#define ETH_HDR       14
#define ETHERTYPE_IP  0x0800
#define ETHERTYPE_ARP 0x0806
#define PROTO_ICMP    1
#define PING_ID       0x4B58
#define IP_MAX_PAYLOAD (E1000_MAX_FRAME - ETH_HDR - 20)

static uint32_t arp_rx = 0, ip_rx = 0, icmp_replied = 0, bad_rx = 0;

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static void wr16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

static void copy(uint8_t *dst, const uint8_t *src, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) dst[i] = src[i];
}

static int ip_eq(const uint8_t *a, const uint8_t *b)
{
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
}

static uint16_t checksum(const uint8_t *d, uint32_t len)
{
    uint32_t sum = 0;
    uint32_t i = 0;
    for (; i + 1 < len; i += 2) sum += ((uint32_t)d[i] << 8) | d[i + 1];
    if (len & 1) sum += (uint32_t)d[len - 1] << 8;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

static void print_mac(const uint8_t *m)
{
    const char *digits = "0123456789abcdef";
    for (int i = 0; i < 6; i++) {
        if (i) kprintf(":");
        kprintf("%c%c", digits[m[i] >> 4], digits[m[i] & 0xF]);
    }
}

#define IP_FMT "%u.%u.%u.%u"
#define IP_ARGS(a) (unsigned int)(a)[0], (unsigned int)(a)[1], (unsigned int)(a)[2], (unsigned int)(a)[3]

#define ARP_CACHE_SIZE 8

typedef struct {
    uint8_t ip[4];
    uint8_t mac[6];
    volatile int valid;
} arp_entry_t;

static arp_entry_t arp_cache[ARP_CACHE_SIZE];
static int arp_next = 0;

static int arp_lookup(const uint8_t *ip, uint8_t *mac_out)
{
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (arp_cache[i].valid && ip_eq(arp_cache[i].ip, ip)) {
            copy(mac_out, arp_cache[i].mac, 6);
            return 1;
        }
    }
    return 0;
}

static void arp_learn(const uint8_t *ip, const uint8_t *mac)
{
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (arp_cache[i].valid && ip_eq(arp_cache[i].ip, ip)) {
            copy(arp_cache[i].mac, mac, 6);
            return;
        }
    }

    arp_entry_t *e = &arp_cache[arp_next];
    arp_next = (arp_next + 1) % ARP_CACHE_SIZE;
    e->valid = 0;
    copy(e->ip, ip, 4);
    copy(e->mac, mac, 6);
    e->valid = 1;
}

static void arp_send(uint16_t op, const uint8_t *dst_mac, const uint8_t *tha, const uint8_t *tpa)
{
    uint8_t f[60];
    for (int i = 0; i < 60; i++) f[i] = 0;
    copy(f, dst_mac, 6);
    copy(f + 6, my_mac, 6);
    wr16(f + 12, ETHERTYPE_ARP);
    wr16(f + 14, 1);
    wr16(f + 16, ETHERTYPE_IP);
    f[18] = 6;
    f[19] = 4;
    wr16(f + 20, op);
    copy(f + 22, my_mac, 6);
    copy(f + 28, my_ip, 4);
    if (tha) copy(f + 32, tha, 6);
    copy(f + 38, tpa, 4);
    e1000_send(f, 60);
}

static void handle_arp(const uint8_t *p, uint32_t len)
{
    if (len < 28) { bad_rx++; return; }
    if (rd16(p) != 1 || rd16(p + 2) != ETHERTYPE_IP || p[4] != 6 || p[5] != 4) return;

    arp_rx++;
    uint16_t op = rd16(p + 6);
    const uint8_t *sha = p + 8;
    const uint8_t *spa = p + 14;
    const uint8_t *tpa = p + 24;

    if (spa[0] | spa[1] | spa[2] | spa[3]) arp_learn(spa, sha);

    if (op == 1 && ip_eq(tpa, my_ip)) {
        arp_send(2, sha, sha, spa);
    }
}

static int arp_resolve(const uint8_t *ip, uint8_t *mac_out)
{
    for (int attempt = 0; attempt < 3; attempt++) {
        if (arp_lookup(ip, mac_out)) return 0;
        arp_send(1, bcast_mac, (const uint8_t *)0, ip);
        for (int w = 0; w < 30; w++) {
            pit_sleep_ms(10);
            if (arp_lookup(ip, mac_out)) return 0;
        }
    }
    return -1;
}

static const uint8_t *next_hop(const uint8_t *dst)
{
    for (int i = 0; i < 4; i++) {
        if ((dst[i] & netmask[i]) != (my_ip[i] & netmask[i])) return gateway;
    }
    return dst;
}

static uint16_t ip_id = 1;

static int ip_send_mac(const uint8_t *dst_mac, const uint8_t *dst_ip, uint8_t proto,
                       const uint8_t *payload, uint32_t plen)
{
    if (plen > IP_MAX_PAYLOAD) return -1;

    uint8_t f[E1000_MAX_FRAME];
    copy(f, dst_mac, 6);
    copy(f + 6, my_mac, 6);
    wr16(f + 12, ETHERTYPE_IP);

    uint8_t *ip = f + ETH_HDR;
    ip[0] = 0x45;
    ip[1] = 0;
    wr16(ip + 2, (uint16_t)(20 + plen));
    wr16(ip + 4, ip_id++);
    wr16(ip + 6, 0x4000);
    ip[8] = 64;
    ip[9] = proto;
    wr16(ip + 10, 0);
    copy(ip + 12, my_ip, 4);
    copy(ip + 16, dst_ip, 4);
    wr16(ip + 10, checksum(ip, 20));
    copy(ip + 20, payload, plen);

    return e1000_send(f, ETH_HDR + 20 + plen);
}

static volatile uint16_t ping_wait_seq = 0;
static volatile int ping_done = 0;
static uint16_t ping_seq = 0;

static void handle_icmp(const uint8_t *src_mac, const uint8_t *src_ip,
                        const uint8_t *icmp, uint32_t ilen)
{
    if (ilen < 8) { bad_rx++; return; }
    if (checksum(icmp, ilen) != 0) { bad_rx++; return; }

    if (icmp[0] == 8 && icmp[1] == 0) {

        if (ilen > IP_MAX_PAYLOAD) return;
        uint8_t r[IP_MAX_PAYLOAD];
        copy(r, icmp, ilen);
        r[0] = 0;
        wr16(r + 2, 0);
        wr16(r + 2, checksum(r, ilen));
        if (ip_send_mac(src_mac, src_ip, PROTO_ICMP, r, ilen) == 0) icmp_replied++;
    } else if (icmp[0] == 0 && icmp[1] == 0) {
        if (rd16(icmp + 4) == PING_ID && rd16(icmp + 6) == ping_wait_seq) {
            ping_done = 1;
        }
    }
}

static void handle_ip(const uint8_t *src_mac, const uint8_t *p, uint32_t len)
{
    if (len < 20 || (p[0] >> 4) != 4) { bad_rx++; return; }
    uint32_t ihl = (uint32_t)(p[0] & 0xF) * 4;
    if (ihl < 20 || ihl > len) { bad_rx++; return; }
    uint32_t total = rd16(p + 2);
    if (total < ihl || total > len) { bad_rx++; return; }
    if (checksum(p, ihl) != 0) { bad_rx++; return; }
    if (rd16(p + 6) & 0x3FFF) return;
    if (!ip_eq(p + 16, my_ip)) return;

    ip_rx++;
    if (p[9] == PROTO_ICMP) {
        handle_icmp(src_mac, p + 12, p + ihl, total - ihl);
    }
}

static void handle_frame(const uint8_t *f, uint32_t len)
{
    if (len < ETH_HDR) { bad_rx++; return; }
    uint16_t type = rd16(f + 12);
    if (type == ETHERTYPE_ARP) {
        handle_arp(f + ETH_HDR, len - ETH_HDR);
    } else if (type == ETHERTYPE_IP) {
        handle_ip(f + 6, f + ETH_HDR, len - ETH_HDR);
    }

}

void net_task(void)
{
    static uint8_t buf[E1000_MAX_FRAME + 4];

    for (;;) {
        uint32_t len = e1000_recv(buf, sizeof(buf));
        if (len == 0) {
            task_yield();
            continue;
        }
        if (len > sizeof(buf)) len = sizeof(buf);
        handle_frame(buf, len);
    }
}

void net_init(void)
{
    e1000_get_mac(my_mac);
    kprintf("net: " IP_FMT "/24, gateway " IP_FMT "\n\n", IP_ARGS(my_ip), IP_ARGS(gateway));
}

int net_parse_ip(const char *s, uint8_t out[4])
{
    for (int part = 0; part < 4; part++) {
        if (*s < '0' || *s > '9') return -1;
        uint32_t v = 0;
        while (*s >= '0' && *s <= '9') {
            v = v * 10 + (uint32_t)(*s - '0');
            if (v > 255) return -1;
            s++;
        }
        out[part] = (uint8_t)v;
        if (part < 3) {
            if (*s != '.') return -1;
            s++;
        }
    }
    return (*s == '\0') ? 0 : -1;
}

int net_ping(const uint8_t ip[4], uint32_t timeout_ms, uint32_t *rtt_ms)
{
    if (!e1000_present()) return -4;

    uint8_t mac[6];
    if (arp_resolve(next_hop(ip), mac) != 0) return -1;

    uint8_t pkt[8 + 32];
    uint16_t seq = ++ping_seq;
    pkt[0] = 8;
    pkt[1] = 0;
    wr16(pkt + 2, 0);
    wr16(pkt + 4, PING_ID);
    wr16(pkt + 6, seq);
    for (int i = 0; i < 32; i++) pkt[8 + i] = (uint8_t)('a' + (i % 26));
    wr16(pkt + 2, checksum(pkt, sizeof(pkt)));

    ping_wait_seq = seq;
    ping_done = 0;
    uint64_t t0 = pit_get_millis();
    if (ip_send_mac(mac, ip, PROTO_ICMP, pkt, sizeof(pkt)) != 0) return -3;

    while (pit_get_millis() - t0 < timeout_ms) {
        if (ping_done) {
            if (rtt_ms) *rtt_ms = (uint32_t)(pit_get_millis() - t0);
            return 0;
        }
        pit_sleep_ms(1);
    }
    return ping_done ? 0 : -2;
}

void net_print_status(void)
{
    if (!e1000_present()) return;
    kprintf("     ip " IP_FMT "/24  gateway " IP_FMT "\n", IP_ARGS(my_ip), IP_ARGS(gateway));
    kprintf("     rx: %u arp, %u ip, %u bad;  ping requests answered: %u\n",
            (unsigned int)arp_rx, (unsigned int)ip_rx, (unsigned int)bad_rx,
            (unsigned int)icmp_replied);
}

void net_arp_print(void)
{
    int shown = 0;
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (!arp_cache[i].valid) continue;
        kprintf(IP_FMT "  ", IP_ARGS(arp_cache[i].ip));
        print_mac(arp_cache[i].mac);
        kprintf("\n");
        shown++;
    }
    if (!shown) kprintf("arp cache is empty\n");
}

const char *net_ip_string(void)
{
    static char buf[16];
    int n = 0;
    for (int i = 0; i < 4; i++) {
        unsigned v = my_ip[i];
        char d[3]; int k = 0;
        do { d[k++] = (char)('0' + v % 10); v /= 10; } while (v);
        while (k) buf[n++] = d[--k];
        if (i < 3) buf[n++] = '.';
    }
    buf[n] = 0;
    return buf;
}
