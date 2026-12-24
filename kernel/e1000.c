#include <stdint.h>
#include "e1000.h"
#include "pci.h"
#include "vmm.h"
#include "io.h"
#include "kprintf.h"

#define REG_CTRL    0x0000
#define REG_STATUS  0x0008
#define REG_EERD    0x0014
#define REG_ICR     0x00C0
#define REG_IMC     0x00D8
#define REG_RCTL    0x0100
#define REG_TCTL    0x0400
#define REG_TIPG    0x0410
#define REG_RDBAL   0x2800
#define REG_RDBAH   0x2804
#define REG_RDLEN   0x2808
#define REG_RDH     0x2810
#define REG_RDT     0x2818
#define REG_TDBAL   0x3800
#define REG_TDBAH   0x3804
#define REG_TDLEN   0x3808
#define REG_TDH     0x3810
#define REG_TDT     0x3818
#define REG_MTA     0x5200
#define REG_RAL0    0x5400
#define REG_RAH0    0x5404

#define CTRL_ASDE   (1u << 5)
#define CTRL_SLU    (1u << 6)
#define CTRL_LRST   (1u << 3)
#define CTRL_ILOS   (1u << 7)
#define CTRL_RST    (1u << 26)
#define CTRL_PHYRST (1u << 31)

#define STATUS_LU   (1u << 1)

#define RCTL_EN     (1u << 1)
#define RCTL_BAM    (1u << 15)
#define RCTL_SECRC  (1u << 26)

#define TCTL_EN     (1u << 1)
#define TCTL_PSP    (1u << 3)
#define TCTL_CT     (0x0Fu << 4)
#define TCTL_COLD   (0x40u << 12)

#define TXCMD_EOP   (1u << 0)
#define TXCMD_IFCS  (1u << 1)
#define TXCMD_RS    (1u << 3)

#define DESC_DD     (1u << 0)
#define RXST_EOP    (1u << 1)

#define EERD_START  (1u << 0)
#define EERD_DONE   (1u << 4)

#define RAH_AV      (1u << 31)

#define REG_CTRL_EXT 0x0018
#define REG_EEEAR    0x0E30
#define REG_EEER     0x0E34
#define REG_IPCNFG   0x0E38
#define REG_SWSM     0x5B50

#define CTRL_EXT_EE_RST  (1u << 25)

#define SWSM_SMBI        (1u << 0)
#define SWSM_SWESMBI     (1u << 1)
#define SWSM_SWFLAG      (1u << 2)

#define RX_COUNT    16
#define TX_COUNT    8
#define BUF_SIZE    2048

typedef struct {
    uint64_t addr;
    uint16_t length;
    uint16_t checksum;
    uint8_t  status;
    uint8_t  errors;
    uint16_t special;
} __attribute__((packed)) rx_desc_t;

typedef struct {
    uint64_t addr;
    uint16_t length;
    uint8_t  cso;
    uint8_t  cmd;
    uint8_t  status;
    uint8_t  css;
    uint16_t special;
} __attribute__((packed)) tx_desc_t;

static rx_desc_t rx_ring[RX_COUNT] __attribute__((aligned(128)));
static tx_desc_t tx_ring[TX_COUNT] __attribute__((aligned(128)));
static uint8_t rx_bufs[RX_COUNT][BUF_SIZE] __attribute__((aligned(16)));
static uint8_t tx_bufs[TX_COUNT][BUF_SIZE] __attribute__((aligned(16)));

static volatile uint8_t *mmio = (volatile uint8_t *)0;
static int      ready = 0;
static uint8_t  mac[6];
static uint16_t nic_vendor = 0, nic_device = 0;
static uint32_t rx_cur = 0, tx_cur = 0;
static uint32_t rx_frames = 0, tx_frames = 0;

static inline uint32_t rd(uint32_t reg)
{
    return *(volatile uint32_t *)(mmio + reg);
}

static inline void wr(uint32_t reg, uint32_t val)
{
    *(volatile uint32_t *)(mmio + reg) = val;
}

static inline void barrier(void)
{
    __asm__ volatile ("mfence" : : : "memory");
}

static inline uint8_t status_of(const uint8_t *p)
{
    return *(const volatile uint8_t *)p;
}

static void delay_us(uint32_t us)
{
    for (uint32_t i = 0; i < us; i++) {
        io_wait();
    }
}

static int e1000e_family(uint16_t device)
{
    switch (device) {

        case 0x0D4C: case 0x0D4D: case 0x0D4E: case 0x0D4F:
        case 0x15B7: case 0x15B8: case 0x15BD: case 0x15BE:
        case 0x15D7: case 0x15D8: case 0x15E3:
        case 0x1570:

        case 0x1533: case 0x153A: case 0x1559: case 0x155A:

        case 0x105E: case 0x105F: case 0x1060:
        case 0x10D3: case 0x10D5: case 0x10D9:
        case 0x10F6: case 0x150C:
            return 1;
        default:
            return 0;
    }
}

static int supported(uint16_t vendor, uint16_t device)
{
    if (vendor != 0x8086) return 0;
    switch (device) {
        case 0x1004:
        case 0x100C:
        case 0x100E:
        case 0x100F:
        case 0x1010:
        case 0x1011:
            return 1;
        default:
            return e1000e_family(device);
    }
}

static int eeprom_read(uint8_t addr, uint16_t *out)
{
    wr(REG_EERD, EERD_START | ((uint32_t)addr << 8));
    for (uint32_t i = 0; i < 100000; i++) {
        uint32_t v = rd(REG_EERD);
        if (v & EERD_DONE) {
            *out = (uint16_t)(v >> 16);
            return 0;
        }
    }
    return -1;
}

static void read_mac(void)
{
    uint32_t ral = rd(REG_RAL0);
    uint32_t rah = rd(REG_RAH0);

    if ((rah & RAH_AV) && (ral | (rah & 0xFFFF))) {
        mac[0] = (uint8_t)(ral);
        mac[1] = (uint8_t)(ral >> 8);
        mac[2] = (uint8_t)(ral >> 16);
        mac[3] = (uint8_t)(ral >> 24);
        mac[4] = (uint8_t)(rah);
        mac[5] = (uint8_t)(rah >> 8);
        return;
    }

    for (int w = 0; w < 3; w++) {
        uint16_t word = 0;
        eeprom_read((uint8_t)w, &word);
        mac[w * 2]     = (uint8_t)(word & 0xFF);
        mac[w * 2 + 1] = (uint8_t)(word >> 8);
    }
}

static void print_hex_byte(uint8_t b)
{
    const char *digits = "0123456789abcdef";
    kprintf("%c%c", digits[b >> 4], digits[b & 0xF]);
}

static void print_mac(const uint8_t *m)
{
    for (int i = 0; i < 6; i++) {
        if (i) kprintf(":");
        print_hex_byte(m[i]);
    }
}

int e1000_init(void)
{
    pci_device_info_t info;
    pci_find_nic(&info);

    if (!info.found) {
        kprintf("no network controller found on pci bus 0\n\n");
        return -1;
    }
    if (!supported(info.vendor_id, info.device_id)) {
        kprintf("network controller %x:%x found, but it isn't an e1000-family card (unsupported)\n\n",
                (unsigned int)info.vendor_id, (unsigned int)info.device_id);
        return -1;
    }
    nic_vendor = info.vendor_id;
    nic_device = info.device_id;

    int is_e1000e = e1000e_family(info.device_id);
    int sem_held = 0;

    uint64_t base = info.bar0_phys;
    for (uint64_t off = 0; off < 0x20000; off += 0x1000) {
        vmm_map(base + off, base + off, PAGE_WRITE | 0x18u);
    }
    mmio = (volatile uint8_t *)(uintptr_t)base;

    if (is_e1000e) {
        uint32_t swsm = rd(REG_SWSM);
        if (swsm & SWSM_SWESMBI) {
            sem_held = 1;
        } else if (swsm & SWSM_SWFLAG) {
            kprintf("e1000: e1000e firmware still holds SWSM (0x%x), "
                    "will try reset anyway\n", swsm);
        } else {
            wr(REG_SWSM, swsm | SWSM_SWESMBI);
            for (uint32_t i = 0; i < 1000 && (rd(REG_SWSM) & SWSM_SMBI); i++) {
                delay_us(10);
            }
            if (!(rd(REG_SWSM) & SWSM_SMBI)) {
                sem_held = 1;
            } else {
                kprintf("e1000: couldn't acquire SWSM (SMBI stuck)\n");
            }
        }
        wr(REG_EEEAR, 0);
        wr(REG_EEER, rd(REG_EEER) & ~0x0000FFFFu);
    }

    wr(REG_IMC, 0xFFFFFFFFu);
    wr(REG_RCTL, 0);
    wr(REG_TCTL, 0);
    wr(REG_CTRL, rd(REG_CTRL) | CTRL_RST);

    delay_us(20000);
    uint32_t reset_polls = is_e1000e ? 500u : 100u;
    for (uint32_t i = 0; i < reset_polls && (rd(REG_CTRL) & CTRL_RST); i++) {
        delay_us(100);
    }
    if (rd(REG_CTRL) & CTRL_RST) {
        kprintf("e1000: MAC reset didn't complete (CTRL=0x%x)\n", rd(REG_CTRL));
    }
    wr(REG_IMC, 0xFFFFFFFFu);
    (void)rd(REG_ICR);

    if (is_e1000e) {
        uint32_t ctrl_ext = rd(REG_CTRL_EXT);
        for (uint32_t i = 0; i < 2000 && !(ctrl_ext & CTRL_EXT_EE_RST); i++) {
            delay_us(10);
            ctrl_ext = rd(REG_CTRL_EXT);
        }
        if (ctrl_ext & CTRL_EXT_EE_RST) {
            wr(REG_CTRL_EXT, ctrl_ext & ~CTRL_EXT_EE_RST);
        } else {
            kprintf("e1000: NVM auto-read didn't finish, MAC may be zero\n");
        }
    }

    uint32_t ctrl = rd(REG_CTRL);
    ctrl |= CTRL_SLU | CTRL_ASDE;
    ctrl &= ~(CTRL_LRST | CTRL_ILOS | CTRL_PHYRST);
    wr(REG_CTRL, ctrl);

    read_mac();
    wr(REG_RAL0, (uint32_t)mac[0] | ((uint32_t)mac[1] << 8) |
                 ((uint32_t)mac[2] << 16) | ((uint32_t)mac[3] << 24));
    wr(REG_RAH0, (uint32_t)mac[4] | ((uint32_t)mac[5] << 8) | RAH_AV);

    if (is_e1000e && sem_held) {
        wr(REG_SWSM, rd(REG_SWSM) & ~SWSM_SWESMBI);
    }

    for (uint32_t i = 0; i < 128; i++) {
        wr(REG_MTA + i * 4, 0);
    }

    for (int i = 0; i < RX_COUNT; i++) {
        rx_ring[i].addr = (uint64_t)(uintptr_t)rx_bufs[i];
        rx_ring[i].status = 0;
    }
    wr(REG_RDBAL, (uint32_t)((uint64_t)(uintptr_t)rx_ring));
    wr(REG_RDBAH, (uint32_t)((uint64_t)(uintptr_t)rx_ring >> 32));
    wr(REG_RDLEN, RX_COUNT * sizeof(rx_desc_t));
    wr(REG_RDH, 0);
    wr(REG_RDT, RX_COUNT - 1);
    rx_cur = 0;

    for (int i = 0; i < TX_COUNT; i++) {
        tx_ring[i].addr = (uint64_t)(uintptr_t)tx_bufs[i];
        tx_ring[i].cmd = 0;
        tx_ring[i].status = DESC_DD;
    }
    wr(REG_TDBAL, (uint32_t)((uint64_t)(uintptr_t)tx_ring));
    wr(REG_TDBAH, (uint32_t)((uint64_t)(uintptr_t)tx_ring >> 32));
    wr(REG_TDLEN, TX_COUNT * sizeof(tx_desc_t));
    wr(REG_TDH, 0);
    wr(REG_TDT, 0);
    tx_cur = 0;
    wr(REG_TIPG, 0x0060200A);

    barrier();
    wr(REG_RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC);
    wr(REG_TCTL, TCTL_EN | TCTL_PSP | TCTL_CT | TCTL_COLD);

    ready = 1;

    kprintf("e1000 %x:%x%s, MAC ", (unsigned int)nic_vendor, (unsigned int)nic_device,
            is_e1000e ? " (e1000e)" : "");
    print_mac(mac);
    kprintf(", link %s\n\n", e1000_link_up() ? "up" : "down (may still be negotiating)");
    return 0;
}

int e1000_present(void)
{
    return ready;
}

int e1000_get_mac(uint8_t mac_out[6])
{
    if (!ready) return -1;
    for (int i = 0; i < 6; i++) mac_out[i] = mac[i];
    return 0;
}

int e1000_link_up(void)
{
    if (!ready) return 0;
    return (rd(REG_STATUS) & STATUS_LU) ? 1 : 0;
}

int e1000_send(const void *frame, uint32_t len)
{
    if (!ready || !frame || len == 0 || len > E1000_MAX_FRAME) return -1;

    uint64_t flags = irq_save();

    tx_desc_t *d = &tx_ring[tx_cur];

    uint32_t spins = 0;
    while (!(status_of(&d->status) & DESC_DD)) {
        if (++spins > 2000000) { irq_restore(flags); return -1; }
    }

    const uint8_t *src = (const uint8_t *)frame;
    uint8_t *dst = tx_bufs[tx_cur];
    for (uint32_t i = 0; i < len; i++) dst[i] = src[i];
    uint32_t total = len;
    while (total < E1000_MIN_FRAME) dst[total++] = 0;

    d->addr = (uint64_t)(uintptr_t)dst;
    d->length = (uint16_t)total;
    d->cso = 0;
    d->css = 0;
    d->special = 0;
    d->status = 0;
    d->cmd = TXCMD_EOP | TXCMD_IFCS | TXCMD_RS;

    tx_desc_t *sent = d;
    tx_cur = (tx_cur + 1) % TX_COUNT;
    barrier();
    wr(REG_TDT, tx_cur);

    spins = 0;
    while (!(status_of(&sent->status) & DESC_DD)) {
        if (++spins > 2000000) { irq_restore(flags); return -1; }
    }
    tx_frames++;
    irq_restore(flags);
    return 0;
}

uint32_t e1000_recv(void *buf, uint32_t maxlen)
{
    if (!ready) return 0;

    rx_desc_t *d = &rx_ring[rx_cur];
    if (!(status_of(&d->status) & DESC_DD)) return 0;

    uint32_t len = d->length;
    uint32_t n = (len < maxlen) ? len : maxlen;
    uint8_t *out = (uint8_t *)buf;
    for (uint32_t i = 0; out && i < n; i++) out[i] = rx_bufs[rx_cur][i];

    d->status = 0;
    uint32_t done = rx_cur;
    rx_cur = (rx_cur + 1) % RX_COUNT;
    barrier();
    wr(REG_RDT, done);

    rx_frames++;
    return len;
}

void e1000_print_status(void)
{
    if (!ready) {
        kprintf("net: no supported network card (looking for an Intel e1000)\n");
        return;
    }

    uint32_t st = rd(REG_STATUS);
    uint32_t spd = (st >> 6) & 3;
    const char *speed = (spd == 0) ? "10" : (spd == 1) ? "100" : "1000";

    kprintf("net: e1000 %x:%x%s  MAC ", (unsigned int)nic_vendor, (unsigned int)nic_device,
            e1000e_family(nic_device) ? " (e1000e)" : "");
    print_mac(mac);
    kprintf("\n");
    kprintf("     link %s, %s Mb/s, frames sent %u, received %u\n",
            (st & STATUS_LU) ? "up" : "down", speed,
            (unsigned int)tx_frames, (unsigned int)rx_frames);
}
