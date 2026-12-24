#include <stdint.h>
#include "xhci.h"
#include "pci.h"
#include "vmm.h"
#include "heap.h"
#include "pit.h"
#include "kprintf.h"
#include "scheduler.h"
#include "keyboard.h"
#include "mouse.h"

#define XHCI_MMIO_WINDOW  0x10000u
#define XHCI_RING_SIZE     16
#define XHCI_EVENT_RING_SIZE 64
#define XHCI_CMD_TIMEOUT_MS  1000
#define XHCI_PORT_TIMEOUT_MS 2000

typedef struct __attribute__((packed)) {
    uint64_t parameter;
    uint32_t status;
    uint32_t control;
} xhci_trb_t;

#define TRB_TYPE_NORMAL              1
#define TRB_TYPE_SETUP_STAGE         2
#define TRB_TYPE_DATA_STAGE          3
#define TRB_TYPE_STATUS_STAGE        4
#define TRB_TYPE_LINK                6
#define TRB_TYPE_ENABLE_SLOT_CMD     9
#define TRB_TYPE_ADDRESS_DEVICE_CMD  11
#define TRB_TYPE_CONFIGURE_EP_CMD    12
#define TRB_TYPE_TRANSFER_EVENT      32
#define TRB_TYPE_CMD_COMPLETION_EVT  33
#define TRB_TYPE_PORT_STATUS_EVT     34

#define TRB_CTRL_CYCLE   (1u << 0)
#define TRB_CTRL_TC      (1u << 1)
#define TRB_CTRL_CH      (1u << 4)
#define TRB_CTRL_IOC     (1u << 5)
#define TRB_CTRL_IDT     (1u << 6)
#define TRB_TYPE_SHIFT   10

#define COMPLETION_SUCCESS      1
#define COMPLETION_SHORT_PACKET 13

typedef struct {
    xhci_trb_t *trbs;
    uint32_t enqueue_index;
    uint32_t cycle_state;
} xhci_ring_t;

static void *xhci_alloc_aligned(uint32_t size, uint32_t align)
{
    void *raw = kmalloc(size + align);
    if (!raw) {
        return (void *)0;
    }
    uintptr_t addr = (uintptr_t)raw;
    uintptr_t aligned = (addr + (align - 1)) & ~(uintptr_t)(align - 1);
    return (void *)aligned;
}

static void xhci_ring_init(xhci_ring_t *ring)
{
    ring->trbs = (xhci_trb_t *)xhci_alloc_aligned(sizeof(xhci_trb_t) * XHCI_RING_SIZE, 64);
    ring->enqueue_index = 0;
    ring->cycle_state = 1;

    if (!ring->trbs) {
        return;
    }
    for (uint32_t i = 0; i < XHCI_RING_SIZE; i++) {
        ring->trbs[i].parameter = 0;
        ring->trbs[i].status = 0;
        ring->trbs[i].control = 0;
    }

    ring->trbs[XHCI_RING_SIZE - 1].parameter = (uint64_t)(uintptr_t)&ring->trbs[0];
    ring->trbs[XHCI_RING_SIZE - 1].control =
        (TRB_TYPE_LINK << TRB_TYPE_SHIFT) | TRB_CTRL_TC | ring->cycle_state;
}

static xhci_trb_t *xhci_ring_enqueue(xhci_ring_t *ring, uint64_t parameter, uint32_t status, uint32_t control)
{
    xhci_trb_t *slot = &ring->trbs[ring->enqueue_index];
    slot->parameter = parameter;
    slot->status = status;
    slot->control = control | ring->cycle_state;

    ring->enqueue_index++;
    if (ring->enqueue_index == XHCI_RING_SIZE - 1) {

        xhci_trb_t *link = &ring->trbs[XHCI_RING_SIZE - 1];
        link->control = (TRB_TYPE_LINK << TRB_TYPE_SHIFT) | TRB_CTRL_TC | ring->cycle_state;
        ring->cycle_state ^= 1;
        ring->enqueue_index = 0;
    }
    return slot;
}

typedef struct {
    int slot_id;
    uint8_t port;
    uint8_t speed;
    xhci_ring_t ep0_ring;
    xhci_ring_t kbd_ring;
    uint8_t kbd_ep_dci;
    uint16_t kbd_max_packet;
    uint8_t *kbd_report;
    uint8_t kbd_prev_report[8];
    int kbd_configured;
    int shift_held;
    int caps_on;

    xhci_ring_t bulk_in_ring;
    xhci_ring_t bulk_out_ring;
    uint8_t bulk_in_dci;
    uint8_t bulk_out_dci;
    uint16_t bulk_in_max_packet;
    uint16_t bulk_out_max_packet;
    uint8_t interface_num;
    uint32_t msc_block_size;
    uint32_t msc_block_count;
    int msc_configured;

    xhci_ring_t mouse_ring;
    uint8_t mouse_ep_dci;
    uint16_t mouse_max_packet;
    uint8_t *mouse_report;
    uint32_t mouse_report_len;
    int mouse_configured;
} xhci_device_t;

static xhci_device_t g_dev;
static xhci_device_t g_msc_dev;
static xhci_device_t g_mouse_dev;

static void xhci_process_report(xhci_device_t *dev);
static void xhci_arm_keyboard_transfer(xhci_device_t *dev);
static void xhci_process_mouse_report(xhci_device_t *dev, uint32_t transferred);
static void xhci_arm_mouse_transfer(xhci_device_t *dev);

static int xhci_parse_config_for_msc(uint8_t *cfg, uint16_t total_len,
                                      uint8_t *out_in_ep, uint16_t *out_in_max,
                                      uint8_t *out_out_ep, uint16_t *out_out_max, uint8_t *out_interface);
static void xhci_finish_keyboard_enum(xhci_device_t *dev, void *input_ctx, uint8_t config_value,
                                       uint8_t ep_addr, uint16_t kbd_max_packet, uint8_t interface_num);
static void xhci_finish_mouse_enum(xhci_device_t *dev, void *input_ctx, uint8_t config_value,
                                    uint8_t ep_addr, uint16_t max_packet, uint8_t interface_num);
static void xhci_finish_msc_enum(xhci_device_t *dev, void *input_ctx, uint8_t config_value,
                                  uint8_t in_ep, uint16_t in_max, uint8_t out_ep, uint16_t out_max,
                                  uint8_t interface_num);

static volatile uint8_t  *g_cap_base;
static volatile uint8_t  *g_op_base;
static volatile uint8_t  *g_rt_base;
static volatile uint32_t *g_db_base;

static uint32_t g_ctx_size;
static uint32_t g_max_slots;
static uint32_t g_max_ports;

static uint64_t *g_dcbaa;
static xhci_ring_t g_cmd_ring;
static xhci_trb_t *g_event_ring;
static uint32_t g_event_dequeue_index;
static uint32_t g_event_cycle_state;

static volatile int g_controller_ready = 0;
static volatile int g_keyboard_ready = 0;
static volatile int g_msc_ready = 0;
static volatile int g_mouse_ready = 0;

static volatile int g_msc_probe_done = 0;

static inline uint32_t reg_read32(volatile uint8_t *base, uint32_t offset)
{
    return *(volatile uint32_t *)(base + offset);
}
static inline void reg_write32(volatile uint8_t *base, uint32_t offset, uint32_t value)
{
    *(volatile uint32_t *)(base + offset) = value;
}
static inline uint64_t reg_read64(volatile uint8_t *base, uint32_t offset)
{

    uint32_t lo = reg_read32(base, offset);
    uint32_t hi = reg_read32(base, offset + 4);
    return ((uint64_t)hi << 32) | lo;
}
static inline void reg_write64(volatile uint8_t *base, uint32_t offset, uint64_t value)
{
    reg_write32(base, offset, (uint32_t)(value & 0xFFFFFFFFu));
    reg_write32(base, offset + 4, (uint32_t)(value >> 32));
}

static void xmemset(void *dst, uint8_t val, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    for (uint32_t i = 0; i < n; i++) d[i] = val;
}

static volatile int g_cmd_done = 0;
static volatile uint8_t g_cmd_completion_code = 0;
static volatile uint8_t g_cmd_slot_id = 0;
static volatile uint64_t g_cmd_trb_addr = 0;

static void xhci_handle_transfer_event(xhci_trb_t *evt)
{
    uint8_t completion_code = (uint8_t)((evt->status >> 24) & 0xFF);
    uint32_t residual = evt->status & 0xFFFFFF;
    uint8_t dci = (uint8_t)((evt->control >> 16) & 0x1F);

    uint8_t slot_id = (uint8_t)((evt->control >> 24) & 0xFF);

    if (dci == 1) {

        g_cmd_trb_addr = evt->parameter;
        g_cmd_completion_code = completion_code;
        g_cmd_done = 1;
        return;
    }

    if (g_msc_dev.slot_id >= 0 && slot_id == (uint8_t)g_msc_dev.slot_id &&
        (dci == g_msc_dev.bulk_in_dci || dci == g_msc_dev.bulk_out_dci)) {

        g_cmd_trb_addr = evt->parameter;
        g_cmd_completion_code = completion_code;
        g_cmd_done = 1;
        return;
    }

    if (g_dev.slot_id >= 0 && slot_id == (uint8_t)g_dev.slot_id && dci == g_dev.kbd_ep_dci &&
        (completion_code == COMPLETION_SUCCESS || completion_code == COMPLETION_SHORT_PACKET)) {
        uint32_t transferred = (g_dev.kbd_max_packet > residual) ? (g_dev.kbd_max_packet - residual) : 0;
        if (transferred >= 8) {

            xhci_process_report(&g_dev);
        }

        xhci_arm_keyboard_transfer(&g_dev);
        return;
    }

    if (g_mouse_dev.slot_id >= 0 && slot_id == (uint8_t)g_mouse_dev.slot_id && dci == g_mouse_dev.mouse_ep_dci &&
        (completion_code == COMPLETION_SUCCESS || completion_code == COMPLETION_SHORT_PACKET)) {

        uint32_t transferred = (g_mouse_dev.mouse_report_len > residual) ? (g_mouse_dev.mouse_report_len - residual) : 0;
        xhci_process_mouse_report(&g_mouse_dev, transferred);
        xhci_arm_mouse_transfer(&g_mouse_dev);
    }
}

static void xhci_pump_events(void)
{
    for (;;) {
        xhci_trb_t *evt = &g_event_ring[g_event_dequeue_index];
        uint32_t cycle = evt->control & TRB_CTRL_CYCLE;
        if (cycle != g_event_cycle_state) {
            break;
        }

        uint32_t type = (evt->control >> TRB_TYPE_SHIFT) & 0x3F;
        if (type == TRB_TYPE_CMD_COMPLETION_EVT) {
            g_cmd_trb_addr = evt->parameter;
            g_cmd_completion_code = (uint8_t)((evt->status >> 24) & 0xFF);
            g_cmd_slot_id = (uint8_t)((evt->control >> 24) & 0xFF);
            g_cmd_done = 1;
        } else if (type == TRB_TYPE_TRANSFER_EVENT) {
            xhci_handle_transfer_event(evt);
        } else if (type == TRB_TYPE_PORT_STATUS_EVT) {

        }

        g_event_dequeue_index++;
        if (g_event_dequeue_index == XHCI_EVENT_RING_SIZE) {
            g_event_dequeue_index = 0;
            g_event_cycle_state ^= 1;
        }
    }

    uint64_t erdp = (uint64_t)(uintptr_t)&g_event_ring[g_event_dequeue_index];
    reg_write64(g_rt_base, 0x20 + 0x18, erdp | (1u << 3));
}

static uint8_t xhci_wait_command(uint64_t trb_addr, uint32_t timeout_ms)
{
    uint64_t deadline = pit_get_millis() + timeout_ms;
    for (;;) {
        xhci_pump_events();
        if (g_cmd_done && g_cmd_trb_addr == trb_addr) {
            g_cmd_done = 0;
            return g_cmd_completion_code;
        }
        if (pit_get_millis() > deadline) {
            return 0xFF;
        }
        task_yield();
    }
}

static uint8_t xhci_run_command(uint64_t parameter, uint32_t status, uint32_t control, uint8_t *out_slot_id)
{
    xhci_trb_t *trb = xhci_ring_enqueue(&g_cmd_ring, parameter, status, control);
    g_db_base[0] = 0;
    uint8_t code = xhci_wait_command((uint64_t)(uintptr_t)trb, XHCI_CMD_TIMEOUT_MS);
    if (out_slot_id) {
        *out_slot_id = g_cmd_slot_id;
    }
    return code;
}

static inline uint32_t *ctx_at(void *base, uint32_t index)
{
    return (uint32_t *)((uint8_t *)base + index * g_ctx_size);
}

#define INPUT_CTX_ENTRIES 33

static void *xhci_alloc_input_context(void)
{
    void *ctx = xhci_alloc_aligned(g_ctx_size * INPUT_CTX_ENTRIES, 64);
    if (ctx) {
        xmemset(ctx, 0, g_ctx_size * INPUT_CTX_ENTRIES);
    }
    return ctx;
}

static void *xhci_alloc_device_context(void)
{

    void *ctx = xhci_alloc_aligned(g_ctx_size * 32, 64);
    if (ctx) {
        xmemset(ctx, 0, g_ctx_size * 32);
    }
    return ctx;
}

#define SLOT_DW0(ctx) (*ctx_at(ctx, 1))
#define SLOT_DW1(ctx) (*(ctx_at(ctx, 1) + 1))
#define SLOT_DW2(ctx) (*(ctx_at(ctx, 1) + 2))

#define EP_DW0(ctx, dci) (*ctx_at(ctx, (dci) + 1))
#define EP_DW1(ctx, dci) (*(ctx_at(ctx, (dci) + 1) + 1))
#define EP_TR_DEQUEUE(ctx, dci) (*(uint64_t *)(ctx_at(ctx, (dci) + 1) + 2))
#define EP_DW4(ctx, dci) (*(ctx_at(ctx, (dci) + 1) + 4))

#define ICC_DROP(ctx) (*ctx_at(ctx, 0))
#define ICC_ADD(ctx)  (*(ctx_at(ctx, 0) + 1))

static volatile uint32_t *portsc_reg(uint32_t port )
{
    return (volatile uint32_t *)(g_op_base + 0x400 + (port - 1) * 0x10);
}

#define PORTSC_PED        (1u << 1)
#define PORTSC_RW1CS_MASK ((1u<<17)|(1u<<18)|(1u<<19)|(1u<<20)|(1u<<21)|(1u<<22)|(1u<<23))

static inline uint32_t portsc_preserve(uint32_t portsc)
{
    return portsc & ~(PORTSC_PED | PORTSC_RW1CS_MASK);
}

static int xhci_find_connected_port(uint8_t start_port, uint8_t *out_port, uint8_t *out_speed)
{
    for (uint32_t port = start_port; port <= g_max_ports; port++) {
        uint32_t portsc = *portsc_reg(port);

        if (!(portsc & (1u << 9))) {

            *portsc_reg(port) = portsc_preserve(portsc) | (1u << 9);
            pit_sleep_ms(20);
            portsc = *portsc_reg(port);
        }

        if (!(portsc & (1u << 0))) {
            continue;
        }

        if (!(portsc & (1u << 1))) {

            *portsc_reg(port) = portsc_preserve(portsc) | (1u << 4);
            uint64_t deadline = pit_get_millis() + XHCI_PORT_TIMEOUT_MS;
            for (;;) {
                portsc = *portsc_reg(port);
                if (portsc & (1u << 21)) {
                    *portsc_reg(port) = portsc_preserve(portsc) | (1u << 21);
                    break;
                }
                if (pit_get_millis() > deadline) {
                    break;
                }
                task_yield();
            }
            portsc = *portsc_reg(port);
        }

        if (portsc & (1u << 1)) {
            *out_port = (uint8_t)port;
            *out_speed = (uint8_t)((portsc >> 10) & 0xF);
            return 1;
        }
    }
    return 0;
}

static uint16_t xhci_ep0_max_packet_for_speed(uint8_t speed)
{
    switch (speed) {
        case 1: return 64;
        case 2: return 8;
        case 3: return 64;
        default: return 512;
    }
}

static int xhci_control_transfer(xhci_device_t *dev, uint8_t req_type, uint8_t request,
                                  uint16_t value, uint16_t index, uint16_t length,
                                  void *data, int data_in)
{
    uint64_t setup_param = (uint64_t)req_type
                          | ((uint64_t)request << 8)
                          | ((uint64_t)value << 16)
                          | ((uint64_t)index << 32)
                          | ((uint64_t)length << 48);
    uint32_t trt = (length == 0) ? 0 : (data_in ? 3 : 2);
    xhci_ring_enqueue(&dev->ep0_ring, setup_param, 8,
                       TRB_CTRL_IDT | (trt << 16) | (TRB_TYPE_SETUP_STAGE << TRB_TYPE_SHIFT));

    if (length != 0) {
        uint32_t dir = data_in ? (1u << 16) : 0;
        xhci_ring_enqueue(&dev->ep0_ring, (uint64_t)(uintptr_t)data, length,
                           dir | (TRB_TYPE_DATA_STAGE << TRB_TYPE_SHIFT));
    }

    uint32_t status_dir = (length != 0 && data_in) ? 0 : (1u << 16);
    xhci_trb_t *status_trb = xhci_ring_enqueue(&dev->ep0_ring, 0, 0,
                       TRB_CTRL_IOC | status_dir | (TRB_TYPE_STATUS_STAGE << TRB_TYPE_SHIFT));

    g_db_base[dev->slot_id] = 1;

    uint8_t code = xhci_wait_command((uint64_t)(uintptr_t)status_trb, XHCI_CMD_TIMEOUT_MS);
    return (code == COMPLETION_SUCCESS || code == COMPLETION_SHORT_PACKET) ? 0 : -1;
}

static const char hid_ascii[104] = {
     0, 0, 0, 0,

    'a','b','c','d','e','f','g','h','i','j','k','l','m',
    'n','o','p','q','r','s','t','u','v','w','x','y','z',

    '1','2','3','4','5','6','7','8','9','0',

    '\n', 27, '\b', '\t', ' ',

    '-','=','[',']','\\', 0 , ';','\'','`',',','.','/',
};

static const char hid_ascii_shift[104] = {
    0, 0, 0, 0,
    'A','B','C','D','E','F','G','H','I','J','K','L','M',
    'N','O','P','Q','R','S','T','U','V','W','X','Y','Z',
    '!','@','#','$','%','^','&','*','(',')',
    '\n', 27, '\b', '\t', ' ',
    '_','+','{','}','|', 0, ':','"','~','<','>','?',
};

#define HID_MOD_LCTRL  (1u << 0)
#define HID_MOD_LSHIFT (1u << 1)
#define HID_MOD_LALT   (1u << 2)
#define HID_MOD_LGUI   (1u << 3)
#define HID_MOD_RCTRL  (1u << 4)
#define HID_MOD_RSHIFT (1u << 5)
#define HID_MOD_RALT   (1u << 6)
#define HID_MOD_RGUI   (1u << 7)

static int report_has_usage(const uint8_t *report, uint8_t usage) {
    for (int i = 2; i < 8; i++) { if (report[i] == usage) return 1; }
    return 0;
}
static void xhci_process_report(xhci_device_t *dev)
{
    const uint8_t *report = dev->kbd_report;
    const uint8_t *prev   = dev->kbd_prev_report;
    uint8_t mods_now  = report[0];
    uint8_t mods_prev = prev[0];

    uint8_t cur_mods = 0;
    if (mods_now & (HID_MOD_LSHIFT | HID_MOD_RSHIFT)) cur_mods |= MOD_SHIFT;
    if (mods_now & (HID_MOD_LCTRL  | HID_MOD_RCTRL))  cur_mods |= MOD_CTRL;
    if (mods_now & (HID_MOD_LALT   | HID_MOD_RALT))   cur_mods |= MOD_ALT;
    if (dev->caps_on) cur_mods |= MOD_CAPS;

    static const struct { uint8_t bit; uint16_t key; } modmap[] = {
        { HID_MOD_LCTRL,  KEY_LCTRL  },
        { HID_MOD_LSHIFT, KEY_LSHIFT },
        { HID_MOD_LALT,   KEY_LALT   },
        { HID_MOD_RCTRL,  KEY_RCTRL  },
        { HID_MOD_RSHIFT, KEY_RSHIFT },
        { HID_MOD_RALT,   KEY_RALT   },
    };
    for (uint32_t i = 0; i < sizeof(modmap) / sizeof(modmap[0]); i++) {
        int was = (mods_prev & modmap[i].bit) != 0;
        int now = (mods_now  & modmap[i].bit) != 0;
        if (was == now) continue;
        key_event_t e;
        e.key     = modmap[i].key;
        e.mods    = cur_mods;
        e.pressed = (uint8_t)now;
        e.repeat  = 0;
        e.text    = 0;
        keyboard_push_event(&e);
    }

    if (report_has_usage(report, 0x39) && !report_has_usage(prev, 0x39)) {
        dev->caps_on = !dev->caps_on;
        if (dev->caps_on) cur_mods |= MOD_CAPS;
        else              cur_mods &= (uint8_t)~MOD_CAPS;
        key_event_t e;
        e.key     = KEY_CAPSLOCK;
        e.mods    = cur_mods;
        e.pressed = 1;
        e.repeat  = 0;
        e.text    = 0;
        keyboard_push_event(&e);
    }

    for (int i = 2; i < 8; i++) {
        uint8_t usage = report[i];
        if (usage == 0) continue;
        if (usage == 0x39) continue;
        if (report_has_usage(prev, usage)) continue;

        uint16_t key  = 0;
        char     text = 0;

        if (usage < 104 && hid_ascii[usage]) {
            char base = hid_ascii[usage];
            key = (uint8_t)base;
            int shifted = (cur_mods & MOD_SHIFT) != 0;
            if (base >= 'a' && base <= 'z') shifted ^= (dev->caps_on != 0);
            text = shifted ? hid_ascii_shift[usage] : base;
            if (cur_mods & (MOD_CTRL | MOD_ALT)) text = 0;
        }

        switch (usage) {
            case 0x49: key = KEY_INSERT;   text = 0; break;
            case 0x4A: key = KEY_HOME;     text = 0; break;
            case 0x4B: key = KEY_PAGEUP;   text = 0; break;
            case 0x4C: key = KEY_DELETE;   text = 0; break;
            case 0x4D: key = KEY_END;      text = 0; break;
            case 0x4E: key = KEY_PAGEDOWN; text = 0; break;
            case 0x4F: key = KEY_RIGHT;    text = 0; break;
            case 0x50: key = KEY_LEFT;     text = 0; break;
            case 0x51: key = KEY_DOWN;     text = 0; break;
            case 0x52: key = KEY_UP;       text = 0; break;
            default:
                if (usage >= 0x3A && usage <= 0x45) {
                    key  = (uint16_t)(KEY_F1 + (usage - 0x3A));
                    text = 0;
                }
                break;
        }

        if (!key) continue;

        key_event_t e;
        e.key     = key;
        e.mods    = cur_mods;
        e.pressed = 1;
        e.repeat  = 0;
        e.text    = (uint8_t)text;
        keyboard_push_event(&e);
    }

    for (int i = 2; i < 8; i++) {
        uint8_t usage = prev[i];
        if (usage == 0) continue;
        if (usage == 0x39) continue;
        if (report_has_usage(report, usage)) continue;

        uint16_t key = 0;
        if (usage < 104 && hid_ascii[usage]) key = (uint8_t)hid_ascii[usage];
        switch (usage) {
            case 0x49: key = KEY_INSERT;   break;
            case 0x4A: key = KEY_HOME;     break;
            case 0x4B: key = KEY_PAGEUP;   break;
            case 0x4C: key = KEY_DELETE;   break;
            case 0x4D: key = KEY_END;      break;
            case 0x4E: key = KEY_PAGEDOWN; break;
            case 0x4F: key = KEY_RIGHT;    break;
            case 0x50: key = KEY_LEFT;     break;
            case 0x51: key = KEY_DOWN;     break;
            case 0x52: key = KEY_UP;       break;
            default:
                if (usage >= 0x3A && usage <= 0x45)
                    key = (uint16_t)(KEY_F1 + (usage - 0x3A));
                break;
        }
        if (!key) continue;

        key_event_t e;
        e.key     = key;
        e.mods    = cur_mods;
        e.pressed = 0;
        e.repeat  = 0;
        e.text    = 0;
        keyboard_push_event(&e);
    }

    if (!report_has_usage(report, 0x39) && report_has_usage(prev, 0x39)) {
        key_event_t e;
        e.key     = KEY_CAPSLOCK;
        e.mods    = cur_mods;
        e.pressed = 0;
        e.repeat  = 0;
        e.text    = 0;
        keyboard_push_event(&e);
    }

    for (int i = 0; i < 8; i++) dev->kbd_prev_report[i] = report[i];
}

static void xhci_arm_keyboard_transfer(xhci_device_t *dev)
{
    xhci_ring_enqueue(&dev->kbd_ring, (uint64_t)(uintptr_t)dev->kbd_report, 8,
                       TRB_CTRL_IOC | (TRB_TYPE_NORMAL << TRB_TYPE_SHIFT));
    g_db_base[dev->slot_id] = dev->kbd_ep_dci;
}

static int xhci_parse_config_for_hid_boot(uint8_t *cfg, uint16_t total_len, uint8_t want_protocol,
                                           uint8_t *out_ep_addr, uint16_t *out_max_packet, uint8_t *out_interface)
{
    uint16_t off = 0;
    int in_target_interface = 0;
    uint8_t interface_num = 0;

    while (off + 2 <= total_len) {
        uint8_t len = cfg[off];
        uint8_t type = cfg[off + 1];
        if (len == 0) {
            break;
        }

        if (type == 0x04 && off + 9 <= total_len) {
            uint8_t class_ = cfg[off + 5];
            uint8_t subclass = cfg[off + 6];
            uint8_t protocol = cfg[off + 7];
            interface_num = cfg[off + 2];
            in_target_interface = (class_ == 3 && subclass == 1 && protocol == want_protocol);
            kprintf("xhci:   interface %u: class=0x%x subclass=0x%x protocol=0x%x%s\n",
                    (unsigned int)interface_num, (unsigned int)class_, (unsigned int)subclass,
                    (unsigned int)protocol,
                    in_target_interface ? (want_protocol == 1 ? " (boot keyboard, match)" : " (boot mouse, match)") : "");
        } else if (type == 0x05 && in_target_interface && off + 7 <= total_len) {
            uint8_t ep_addr = cfg[off + 2];
            uint8_t attributes = cfg[off + 3];
            uint16_t max_packet = (uint16_t)cfg[off + 4] | ((uint16_t)cfg[off + 5] << 8);

            if ((attributes & 0x3) == 3 && (ep_addr & 0x80)) {
                *out_ep_addr = ep_addr;
                *out_max_packet = max_packet & 0x7FF;
                *out_interface = interface_num;
                return 1;
            }
        }

        off += len;
    }
    return 0;
}

static int xhci_address_device(uint8_t port, uint8_t speed, xhci_device_t *dev, void **out_input_ctx)
{
    xmemset(dev, 0, sizeof(*dev));
    dev->slot_id = -1;

    uint8_t slot_id = 0;
    uint8_t code = xhci_run_command(0, 0, (TRB_TYPE_ENABLE_SLOT_CMD << TRB_TYPE_SHIFT), &slot_id);
    if (code != COMPLETION_SUCCESS || slot_id == 0) {
        kprintf("xhci: enable slot failed (code %u)\n", (unsigned int)code);
        return -1;
    }

    dev->slot_id = slot_id;
    dev->port = port;
    dev->speed = speed;
    xhci_ring_init(&dev->ep0_ring);
    if (!dev->ep0_ring.trbs) {
        kprintf("xhci: out of memory setting up ep0 ring\n");
        dev->slot_id = -1;
        return -1;
    }

    void *dev_ctx = xhci_alloc_device_context();
    void *input_ctx = xhci_alloc_input_context();
    if (!dev_ctx || !input_ctx) {
        kprintf("xhci: out of memory setting up device context\n");
        dev->slot_id = -1;
        return -1;
    }
    g_dcbaa[slot_id] = (uint64_t)(uintptr_t)dev_ctx;

    uint16_t ep0_max_packet = xhci_ep0_max_packet_for_speed(speed);

    ICC_ADD(input_ctx) = (1u << 0) | (1u << 1);
    SLOT_DW0(input_ctx) = ((uint32_t)speed << 20) | (1u << 27);
    SLOT_DW1(input_ctx) = (uint32_t)port << 16;
    EP_DW0(input_ctx, 1) = 0;
    EP_DW1(input_ctx, 1) = (3u << 1)  | (4u << 3)  | ((uint32_t)ep0_max_packet << 16);
    EP_TR_DEQUEUE(input_ctx, 1) = (uint64_t)(uintptr_t)dev->ep0_ring.trbs | dev->ep0_ring.cycle_state;
    EP_DW4(input_ctx, 1) = 8u;

    code = xhci_run_command((uint64_t)(uintptr_t)input_ctx, 0,
                             (TRB_TYPE_ADDRESS_DEVICE_CMD << TRB_TYPE_SHIFT) | ((uint32_t)slot_id << 24), 0);
    if (code != COMPLETION_SUCCESS) {
        kprintf("xhci: address device failed (code %u)\n", (unsigned int)code);
        dev->slot_id = -1;
        return -1;
    }

    *out_input_ctx = input_ctx;
    return 0;
}

static int xhci_read_device_and_config(xhci_device_t *dev, uint8_t *buf, uint16_t buf_size,
                                        uint16_t *out_total_len, uint8_t *out_config_value)
{
    if (xhci_control_transfer(dev, 0x80, 6 , (1u << 8) , 0, 18, buf, 1) != 0) {
        kprintf("xhci: couldn't read device descriptor\n");
        return -1;
    }

    kprintf("xhci: device descriptor: class=0x%x subclass=0x%x proto=0x%x\n",
            (unsigned int)buf[4], (unsigned int)buf[5], (unsigned int)buf[6]);
    if (buf[4] == 0x09) {
        kprintf("xhci: device on port %u is a hub -- this driver doesn't support hubs\n", (unsigned int)dev->port);
        return -1;
    }

    if (xhci_control_transfer(dev, 0x80, 6, (2u << 8) , 0, 9, buf, 1) != 0) {
        kprintf("xhci: couldn't read configuration descriptor header\n");
        return -1;
    }
    uint16_t total_len = (uint16_t)buf[2] | ((uint16_t)buf[3] << 8);
    uint8_t config_value = buf[5];
    if (total_len > buf_size) {

        kprintf("xhci: config descriptor is %u bytes, only reading first %u\n",
                (unsigned int)total_len, (unsigned int)buf_size);
        total_len = buf_size;
    }
    if (xhci_control_transfer(dev, 0x80, 6, (2u << 8), 0, total_len, buf, 1) != 0) {
        kprintf("xhci: couldn't read full configuration descriptor\n");
        return -1;
    }

    *out_total_len = total_len;
    *out_config_value = config_value;
    return 0;
}

static void xhci_enumerate_port(uint8_t port, uint8_t speed)
{
    xhci_device_t tmp;
    void *input_ctx;
    if (xhci_address_device(port, speed, &tmp, &input_ctx) != 0) {
        return;
    }

    static uint8_t descriptor_buf[512];
    uint16_t total_len;
    uint8_t config_value;
    if (xhci_read_device_and_config(&tmp, descriptor_buf, sizeof(descriptor_buf), &total_len, &config_value) != 0) {
        return;
    }

    if (!g_keyboard_ready) {
        uint8_t ep_addr = 0, interface_num = 0;
        uint16_t kbd_max_packet = 0;
        if (xhci_parse_config_for_hid_boot(descriptor_buf, total_len, 1, &ep_addr, &kbd_max_packet, &interface_num)) {
            xhci_finish_keyboard_enum(&tmp, input_ctx, config_value, ep_addr, kbd_max_packet, interface_num);
            return;
        }
    }

    if (!g_mouse_ready) {
        uint8_t ep_addr = 0, interface_num = 0;
        uint16_t mouse_max_packet = 0;
        if (xhci_parse_config_for_hid_boot(descriptor_buf, total_len, 2, &ep_addr, &mouse_max_packet, &interface_num)) {
            xhci_finish_mouse_enum(&tmp, input_ctx, config_value, ep_addr, mouse_max_packet, interface_num);
            return;
        }
    }

    if (!g_msc_ready) {
        uint8_t in_ep = 0, out_ep = 0, msc_interface = 0;
        uint16_t in_max = 0, out_max = 0;
        if (xhci_parse_config_for_msc(descriptor_buf, total_len, &in_ep, &in_max, &out_ep, &out_max, &msc_interface)) {
            xhci_finish_msc_enum(&tmp, input_ctx, config_value, in_ep, in_max, out_ep, out_max, msc_interface);
            return;
        }
    }

    kprintf("xhci: device on port %u isn't a boot-protocol HID keyboard/mouse or a bulk-only mass storage device\n",
            (unsigned int)port);
}

static void xhci_finish_keyboard_enum(xhci_device_t *dev, void *input_ctx, uint8_t config_value,
                                       uint8_t ep_addr, uint16_t kbd_max_packet, uint8_t interface_num)
{
    if (xhci_control_transfer(dev, 0x00, 9 , config_value, 0, 0, 0, 0) != 0) {
        kprintf("xhci: set configuration failed\n");
        return;
    }

    xhci_control_transfer(dev, 0x21, 0x0B , 0 , interface_num, 0, 0, 0);

    uint8_t ep_num = ep_addr & 0x0F;
    uint8_t dci = (uint8_t)(2 * ep_num + 1);
    dev->kbd_ep_dci = dci;
    dev->kbd_max_packet = kbd_max_packet;
    dev->kbd_report = (uint8_t *)xhci_alloc_aligned(8, 64);
    xhci_ring_init(&dev->kbd_ring);
    if (!dev->kbd_report || !dev->kbd_ring.trbs) {
        kprintf("xhci: out of memory setting up keyboard endpoint\n");
        return;
    }

    xmemset(input_ctx, 0, g_ctx_size * INPUT_CTX_ENTRIES);
    ICC_ADD(input_ctx) = (1u << 0) | (1u << dci);

    SLOT_DW0(input_ctx) = ((uint32_t)dev->speed << 20) | (((uint32_t)dci + 1) << 27);
    SLOT_DW1(input_ctx) = (uint32_t)dev->port << 16;

    uint32_t interval = 4;
    EP_DW0(input_ctx, dci) = interval << 16;
    EP_DW1(input_ctx, dci) = (3u << 1) | (7u << 3)  | ((uint32_t)kbd_max_packet << 16);
    EP_TR_DEQUEUE(input_ctx, dci) = (uint64_t)(uintptr_t)dev->kbd_ring.trbs | dev->kbd_ring.cycle_state;
    EP_DW4(input_ctx, dci) = 8u;

    uint8_t code = xhci_run_command((uint64_t)(uintptr_t)input_ctx, 0,
                             (TRB_TYPE_CONFIGURE_EP_CMD << TRB_TYPE_SHIFT) | ((uint32_t)dev->slot_id << 24), 0);
    if (code != COMPLETION_SUCCESS) {
        kprintf("xhci: configure endpoint failed (code %u)\n", (unsigned int)code);
        return;
    }

    g_dev = *dev;
    xhci_arm_keyboard_transfer(&g_dev);
    g_dev.kbd_configured = 1;
    g_keyboard_ready = 1;
    kprintf("xhci: USB keyboard ready on port %u\n", (unsigned int)dev->port);
}

#define MOUSE_REPORT_BUF 64

static void xhci_process_mouse_report(xhci_device_t *dev, uint32_t transferred)
{
    if (transferred < 3) {
        return;
    }
    const uint8_t *r = dev->mouse_report;
    int dx = (int)(int8_t)r[1];
    int dy = (int)(int8_t)r[2];
    int wheel = 0;
    if (transferred >= 4) {

        wheel = -(int)(int8_t)r[3];
    }
    mouse_push_motion(dx, dy, (uint8_t)(r[0] & 7), wheel);
}

static void xhci_arm_mouse_transfer(xhci_device_t *dev)
{

    xhci_ring_enqueue(&dev->mouse_ring, (uint64_t)(uintptr_t)dev->mouse_report, dev->mouse_report_len,
                       TRB_CTRL_IOC | (TRB_TYPE_NORMAL << TRB_TYPE_SHIFT));
    g_db_base[dev->slot_id] = dev->mouse_ep_dci;
}

static void xhci_finish_mouse_enum(xhci_device_t *dev, void *input_ctx, uint8_t config_value,
                                    uint8_t ep_addr, uint16_t max_packet, uint8_t interface_num)
{
    if (xhci_control_transfer(dev, 0x00, 9 , config_value, 0, 0, 0, 0) != 0) {
        kprintf("xhci: set configuration failed (mouse)\n");
        return;
    }

    xhci_control_transfer(dev, 0x21, 0x0B , 0 , interface_num, 0, 0, 0);

    if (max_packet == 0) {
        max_packet = 8;
    }
    if (max_packet > MOUSE_REPORT_BUF) {
        max_packet = MOUSE_REPORT_BUF;
    }

    uint8_t ep_num = ep_addr & 0x0F;
    uint8_t dci = (uint8_t)(2 * ep_num + 1);
    dev->mouse_ep_dci = dci;
    dev->mouse_max_packet = max_packet;
    dev->mouse_report_len = max_packet;
    dev->mouse_report = (uint8_t *)xhci_alloc_aligned(MOUSE_REPORT_BUF, 64);
    xhci_ring_init(&dev->mouse_ring);
    if (!dev->mouse_report || !dev->mouse_ring.trbs) {
        kprintf("xhci: out of memory setting up mouse endpoint\n");
        return;
    }
    xmemset(dev->mouse_report, 0, MOUSE_REPORT_BUF);

    xmemset(input_ctx, 0, g_ctx_size * INPUT_CTX_ENTRIES);
    ICC_ADD(input_ctx) = (1u << 0) | (1u << dci);
    SLOT_DW0(input_ctx) = ((uint32_t)dev->speed << 20) | ((uint32_t)dci << 27);
    SLOT_DW1(input_ctx) = (uint32_t)dev->port << 16;

    uint32_t interval = 4;
    EP_DW0(input_ctx, dci) = interval << 16;
    EP_DW1(input_ctx, dci) = (3u << 1) | (7u << 3)  | ((uint32_t)max_packet << 16);
    EP_TR_DEQUEUE(input_ctx, dci) = (uint64_t)(uintptr_t)dev->mouse_ring.trbs | dev->mouse_ring.cycle_state;

    EP_DW4(input_ctx, dci) = (uint32_t)max_packet | ((uint32_t)max_packet << 16);

    uint8_t code = xhci_run_command((uint64_t)(uintptr_t)input_ctx, 0,
                             (TRB_TYPE_CONFIGURE_EP_CMD << TRB_TYPE_SHIFT) | ((uint32_t)dev->slot_id << 24), 0);
    if (code != COMPLETION_SUCCESS) {
        kprintf("xhci: configure endpoint failed for mouse (code %u)\n", (unsigned int)code);
        return;
    }

    g_mouse_dev = *dev;
    g_mouse_dev.mouse_configured = 1;
    mouse_usb_attach();
    xhci_arm_mouse_transfer(&g_mouse_dev);
    g_mouse_ready = 1;
    kprintf("xhci: USB mouse ready on port %u\n", (unsigned int)dev->port);
}

static int xhci_parse_config_for_msc(uint8_t *cfg, uint16_t total_len,
                                      uint8_t *out_in_ep, uint16_t *out_in_max,
                                      uint8_t *out_out_ep, uint16_t *out_out_max, uint8_t *out_interface)
{
    uint16_t off = 0;
    int in_target_interface = 0;
    uint8_t interface_num = 0;
    uint8_t in_ep = 0, out_ep = 0;
    uint16_t in_max = 0, out_max = 0;

    while (off + 2 <= total_len) {
        uint8_t len = cfg[off];
        uint8_t type = cfg[off + 1];
        if (len == 0) {
            break;
        }

        if (type == 0x04 && off + 9 <= total_len) {
            uint8_t class_ = cfg[off + 5];
            uint8_t subclass = cfg[off + 6];
            uint8_t protocol = cfg[off + 7];
            interface_num = cfg[off + 2];
            in_target_interface = (class_ == 0x08 && subclass == 0x06 && protocol == 0x50);
            in_ep = 0; out_ep = 0;
            kprintf("xhci:   interface %u: class=0x%x subclass=0x%x protocol=0x%x%s\n",
                    (unsigned int)interface_num, (unsigned int)class_, (unsigned int)subclass,
                    (unsigned int)protocol, in_target_interface ? " (bulk-only mass storage, match)" : "");
        } else if (type == 0x05 && in_target_interface && off + 7 <= total_len) {
            uint8_t ep_addr = cfg[off + 2];
            uint8_t attributes = cfg[off + 3];
            uint16_t max_packet = (uint16_t)cfg[off + 4] | ((uint16_t)cfg[off + 5] << 8);
            if ((attributes & 0x3) == 2) {
                if (ep_addr & 0x80) {
                    in_ep = ep_addr;
                    in_max = max_packet & 0x7FF;
                } else {
                    out_ep = ep_addr;
                    out_max = max_packet & 0x7FF;
                }
                if (in_ep && out_ep) {
                    *out_in_ep = in_ep;
                    *out_in_max = in_max;
                    *out_out_ep = out_ep;
                    *out_out_max = out_max;
                    *out_interface = interface_num;
                    return 1;
                }
            }
        }

        off += len;
    }
    return 0;
}

#define CBW_SIGNATURE 0x43425355u
#define CSW_SIGNATURE 0x53425355u
#define CBW_FLAG_DATA_IN 0x80u

typedef struct __attribute__((packed)) {
    uint32_t signature;
    uint32_t tag;
    uint32_t data_transfer_length;
    uint8_t  flags;
    uint8_t  lun;
    uint8_t  cb_length;
    uint8_t  cb[16];
} usb_cbw_t;

typedef struct __attribute__((packed)) {
    uint32_t signature;
    uint32_t tag;
    uint32_t data_residue;
    uint8_t  status;
} usb_csw_t;

#define CSW_STATUS_OK           0
#define CSW_STATUS_FAILED       1
#define CSW_STATUS_PHASE_ERROR  2

#define XHCI_MSC_TIMEOUT_MS 5000

static int xhci_bulk_transfer(xhci_device_t *dev, xhci_ring_t *ring, uint8_t dci, void *data, uint32_t len)
{
    xhci_trb_t *trb = xhci_ring_enqueue(ring, (uint64_t)(uintptr_t)data, len,
                                         TRB_CTRL_IOC | (TRB_TYPE_NORMAL << TRB_TYPE_SHIFT));
    g_db_base[dev->slot_id] = dci;
    uint8_t code = xhci_wait_command((uint64_t)(uintptr_t)trb, XHCI_MSC_TIMEOUT_MS);
    return (code == COMPLETION_SUCCESS || code == COMPLETION_SHORT_PACKET) ? 0 : -1;
}

static uint8_t g_cbw_buf[64] __attribute__((aligned(64)));
static uint8_t g_csw_buf[64] __attribute__((aligned(64)));
static uint32_t g_cbw_tag = 1;

static int xhci_msc_command(xhci_device_t *dev, const uint8_t *cb, uint8_t cb_len,
                             void *data, uint32_t data_len, int data_in)
{
    uint32_t tag = g_cbw_tag++;

    usb_cbw_t *cbw = (usb_cbw_t *)g_cbw_buf;
    xmemset(cbw, 0, sizeof(*cbw));
    cbw->signature = CBW_SIGNATURE;
    cbw->tag = tag;
    cbw->data_transfer_length = data_len;
    cbw->flags = data_in ? CBW_FLAG_DATA_IN : 0;
    cbw->lun = 0;
    cbw->cb_length = cb_len;
    for (uint8_t i = 0; i < cb_len && i < 16; i++) {
        cbw->cb[i] = cb[i];
    }

    if (xhci_bulk_transfer(dev, &dev->bulk_out_ring, dev->bulk_out_dci, cbw, 31) != 0) {
        return -1;
    }

    if (data_len != 0) {
        xhci_ring_t *ring = data_in ? &dev->bulk_in_ring : &dev->bulk_out_ring;
        uint8_t dci = data_in ? dev->bulk_in_dci : dev->bulk_out_dci;

        xhci_bulk_transfer(dev, ring, dci, data, data_len);
    }

    usb_csw_t *csw = (usb_csw_t *)g_csw_buf;
    xmemset(csw, 0, sizeof(*csw));
    if (xhci_bulk_transfer(dev, &dev->bulk_in_ring, dev->bulk_in_dci, csw, 13) != 0) {
        return -1;
    }

    if (csw->signature != CSW_SIGNATURE || csw->tag != tag) {
        return -1;
    }
    return (csw->status == CSW_STATUS_OK) ? 0 : -1;
}

static int xhci_msc_test_unit_ready(xhci_device_t *dev)
{
    uint8_t cdb[6] = {0x00, 0, 0, 0, 0, 0};
    return xhci_msc_command(dev, cdb, 6, 0, 0, 0);
}

static void xhci_msc_request_sense(xhci_device_t *dev)
{
    static uint8_t sense[18] __attribute__((aligned(64)));
    uint8_t cdb[6] = {0x03, 0, 0, 0, 18, 0};
    xhci_msc_command(dev, cdb, 6, sense, 18, 1);
}

static int xhci_msc_read_capacity10(xhci_device_t *dev, uint32_t *out_last_lba, uint32_t *out_block_size)
{
    static uint8_t buf[8] __attribute__((aligned(64)));
    uint8_t cdb[10] = {0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    if (xhci_msc_command(dev, cdb, 10, buf, 8, 1) != 0) {
        return -1;
    }
    *out_last_lba    = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) | ((uint32_t)buf[2] << 8) | buf[3];
    *out_block_size  = ((uint32_t)buf[4] << 24) | ((uint32_t)buf[5] << 16) | ((uint32_t)buf[6] << 8) | buf[7];
    return 0;
}

#define MSC_MAX_CHUNK_BLOCKS 64

static int xhci_msc_read10(xhci_device_t *dev, uint32_t lba, uint16_t count, void *buf)
{
    uint8_t cdb[10] = {
        0x28, 0,
        (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba,
        0,
        (uint8_t)(count >> 8), (uint8_t)count,
        0
    };
    uint32_t block_size = dev->msc_block_size ? dev->msc_block_size : 512;
    return xhci_msc_command(dev, cdb, 10, buf, (uint32_t)count * block_size, 1);
}

static int xhci_msc_write10(xhci_device_t *dev, uint32_t lba, uint16_t count, const void *buf)
{
    uint8_t cdb[10] = {
        0x2A, 0,
        (uint8_t)(lba >> 24), (uint8_t)(lba >> 16), (uint8_t)(lba >> 8), (uint8_t)lba,
        0,
        (uint8_t)(count >> 8), (uint8_t)count,
        0
    };
    uint32_t block_size = dev->msc_block_size ? dev->msc_block_size : 512;
    return xhci_msc_command(dev, cdb, 10, (void *)buf, (uint32_t)count * block_size, 0);
}

static void xhci_finish_msc_enum(xhci_device_t *dev, void *input_ctx, uint8_t config_value,
                                  uint8_t in_ep, uint16_t in_max, uint8_t out_ep, uint16_t out_max,
                                  uint8_t interface_num)
{
    if (xhci_control_transfer(dev, 0x00, 9 , config_value, 0, 0, 0, 0) != 0) {
        kprintf("xhci: set configuration failed (mass storage)\n");
        return;
    }

    uint8_t in_num = in_ep & 0x0F, out_num = out_ep & 0x0F;
    uint8_t in_dci = (uint8_t)(2 * in_num + 1);
    uint8_t out_dci = (uint8_t)(2 * out_num);
    uint8_t max_dci = (in_dci > out_dci) ? in_dci : out_dci;

    dev->bulk_in_dci = in_dci;
    dev->bulk_out_dci = out_dci;
    dev->bulk_in_max_packet = in_max;
    dev->bulk_out_max_packet = out_max;
    dev->interface_num = interface_num;

    xhci_ring_init(&dev->bulk_in_ring);
    xhci_ring_init(&dev->bulk_out_ring);
    if (!dev->bulk_in_ring.trbs || !dev->bulk_out_ring.trbs) {
        kprintf("xhci: out of memory setting up mass storage endpoints\n");
        return;
    }

    xmemset(input_ctx, 0, g_ctx_size * INPUT_CTX_ENTRIES);
    ICC_ADD(input_ctx) = (1u << 0) | (1u << in_dci) | (1u << out_dci);
    SLOT_DW0(input_ctx) = ((uint32_t)dev->speed << 20) | (((uint32_t)max_dci) << 27);
    SLOT_DW1(input_ctx) = (uint32_t)dev->port << 16;

    EP_DW0(input_ctx, out_dci) = 0;
    EP_DW1(input_ctx, out_dci) = (3u << 1)  | (2u << 3)  | ((uint32_t)out_max << 16);
    EP_TR_DEQUEUE(input_ctx, out_dci) = (uint64_t)(uintptr_t)dev->bulk_out_ring.trbs | dev->bulk_out_ring.cycle_state;
    EP_DW4(input_ctx, out_dci) = 512u;

    EP_DW0(input_ctx, in_dci) = 0;
    EP_DW1(input_ctx, in_dci) = (3u << 1) | (6u << 3)  | ((uint32_t)in_max << 16);
    EP_TR_DEQUEUE(input_ctx, in_dci) = (uint64_t)(uintptr_t)dev->bulk_in_ring.trbs | dev->bulk_in_ring.cycle_state;
    EP_DW4(input_ctx, in_dci) = 512u;

    uint8_t code = xhci_run_command((uint64_t)(uintptr_t)input_ctx, 0,
                             (TRB_TYPE_CONFIGURE_EP_CMD << TRB_TYPE_SHIFT) | ((uint32_t)dev->slot_id << 24), 0);
    if (code != COMPLETION_SUCCESS) {
        kprintf("xhci: configure endpoint failed for mass storage (code %u)\n", (unsigned int)code);
        return;
    }

    g_msc_dev.slot_id = dev->slot_id;
    g_msc_dev.bulk_in_dci = in_dci;
    g_msc_dev.bulk_out_dci = out_dci;

    static uint8_t max_lun_buf[8] __attribute__((aligned(64)));
    uint8_t max_lun = 0;
    if (xhci_control_transfer(dev, 0xA1, 0xFE , 0, interface_num, 1, max_lun_buf, 1) == 0) {
        max_lun = max_lun_buf[0];
    }
    kprintf("xhci: mass storage device on port %u: max LUN %u (using LUN 0)\n",
            (unsigned int)dev->port, (unsigned int)max_lun);

    int ready = 0;
    for (int attempt = 0; attempt < 5; attempt++) {
        if (xhci_msc_test_unit_ready(dev) == 0) {
            ready = 1;
            break;
        }
        xhci_msc_request_sense(dev);
        pit_sleep_ms(100);
    }
    if (!ready) {
        kprintf("xhci: mass storage device on port %u never reported ready\n", (unsigned int)dev->port);
        return;
    }

    uint32_t last_lba = 0, block_size = 0;
    if (xhci_msc_read_capacity10(dev, &last_lba, &block_size) != 0) {
        kprintf("xhci: READ CAPACITY(10) failed on port %u\n", (unsigned int)dev->port);
        return;
    }

    dev->msc_block_size = block_size ? block_size : 512;
    dev->msc_block_count = last_lba + 1;
    dev->msc_configured = 1;

    g_msc_dev = *dev;
    g_msc_ready = 1;
    kprintf("xhci: USB mass storage ready on port %u: %u blocks x %u bytes\n",
            (unsigned int)dev->port, (unsigned int)g_msc_dev.msc_block_count, (unsigned int)g_msc_dev.msc_block_size);
}

int xhci_msc_ready(void) { return g_msc_ready; }
int xhci_msc_probe_done(void) { return g_msc_probe_done; }
uint32_t xhci_msc_block_size(void) { return g_msc_dev.msc_block_size; }
uint32_t xhci_msc_block_count(void) { return g_msc_dev.msc_block_count; }

int xhci_msc_read_blocks(uint32_t lba, uint32_t count, void *buf)
{
    if (!g_msc_ready) {
        return -1;
    }
    uint8_t *p = (uint8_t *)buf;
    uint32_t block_size = g_msc_dev.msc_block_size;
    while (count > 0) {
        uint16_t chunk = (count > MSC_MAX_CHUNK_BLOCKS) ? MSC_MAX_CHUNK_BLOCKS : (uint16_t)count;
        if (xhci_msc_read10(&g_msc_dev, lba, chunk, p) != 0) {
            return -1;
        }
        lba += chunk;
        p += (uint32_t)chunk * block_size;
        count -= chunk;
    }
    return 0;
}

int xhci_msc_write_blocks(uint32_t lba, uint32_t count, const void *buf)
{
    if (!g_msc_ready) {
        return -1;
    }
    const uint8_t *p = (const uint8_t *)buf;
    uint32_t block_size = g_msc_dev.msc_block_size;
    while (count > 0) {
        uint16_t chunk = (count > MSC_MAX_CHUNK_BLOCKS) ? MSC_MAX_CHUNK_BLOCKS : (uint16_t)count;
        if (xhci_msc_write10(&g_msc_dev, lba, chunk, p) != 0) {
            return -1;
        }
        lba += chunk;
        p += (uint32_t)chunk * block_size;
        count -= chunk;
    }
    return 0;
}

static int xhci_do_bios_handoff(volatile uint8_t *cap_base, uint32_t hccparams1)
{
    uint32_t xecp = (hccparams1 >> 16) & 0xFFFF;
    if (xecp == 0) return 0;

    volatile uint8_t *cap_ptr = cap_base + (xecp << 2);
    for (;;) {
        uint32_t cap_reg = *(volatile uint32_t *)cap_ptr;
        uint8_t cap_id = cap_reg & 0xFF;
        uint8_t next = (cap_reg >> 8) & 0xFF;

        if (cap_id == 1) {
            volatile uint32_t *legsup = (volatile uint32_t *)cap_ptr;
            *legsup |= (1u << 24);

            int timeout_ms = 1000;
            while ((*legsup & (1u << 16)) && timeout_ms-- > 0) {
                pit_sleep_ms(1);
            }
            if (*legsup & (1u << 16)) {
                kprintf("xhci: BIOS handoff timed out\n");
                return -1;
            }

            volatile uint32_t *legctlsts = (volatile uint32_t *)(cap_ptr + 4);
            *legctlsts = 0;

            return 0;
        }
        if (next == 0) break;
        cap_ptr = cap_ptr + (next << 2);
    }
    return 0;
}

static int xhci_reset_controller(void)
{
    uint32_t cmd = reg_read32(g_op_base, 0x00);
    cmd &= ~(1u << 0);
    reg_write32(g_op_base, 0x00, cmd);

    uint64_t deadline = pit_get_millis() + XHCI_CMD_TIMEOUT_MS;
    while (!(reg_read32(g_op_base, 0x04) & (1u << 0))) {
        if (pit_get_millis() > deadline) return -1;
        task_yield();
    }

    reg_write32(g_op_base, 0x00, cmd | (1u << 1));
    deadline = pit_get_millis() + XHCI_CMD_TIMEOUT_MS;
    while (reg_read32(g_op_base, 0x00) & (1u << 1)) {
        if (pit_get_millis() > deadline) return -1;
        task_yield();
    }
    while (reg_read32(g_op_base, 0x04) & (1u << 11)) {
        if (pit_get_millis() > deadline) return -1;
        task_yield();
    }
    return 0;
}

static int xhci_setup_scratchpad(uint32_t max_scratchpad_bufs)
{
    if (max_scratchpad_bufs == 0) {
        return 0;
    }

    uint32_t pagesize_bitmap = reg_read32(g_op_base, 0x08);
    uint32_t scratchpad_buf_size = 4096;
    for (uint32_t bit = 0; bit < 16; bit++) {
        if (pagesize_bitmap & (1u << bit)) {
            scratchpad_buf_size = 4096u << bit;
            break;
        }
    }

    uint64_t *sp_array = (uint64_t *)xhci_alloc_aligned(sizeof(uint64_t) * max_scratchpad_bufs, 64);
    if (!sp_array) {
        return -1;
    }
    for (uint32_t i = 0; i < max_scratchpad_bufs; i++) {
        void *buf = xhci_alloc_aligned(scratchpad_buf_size, scratchpad_buf_size);
        if (!buf) {
            return -1;
        }
        sp_array[i] = (uint64_t)(uintptr_t)buf;
    }
    g_dcbaa[0] = (uint64_t)(uintptr_t)sp_array;
    return 0;
}

static int xhci_bring_up_controller(uint64_t mmio_phys)
{

    for (uint32_t off = 0; off < XHCI_MMIO_WINDOW; off += 4096) {
        vmm_map(mmio_phys + off, mmio_phys + off, PAGE_WRITE);
    }

    g_cap_base = (volatile uint8_t *)(uintptr_t)mmio_phys;
    uint8_t cap_length = *(volatile uint8_t *)g_cap_base;
    g_op_base = g_cap_base + cap_length;

    uint32_t hcsparams1 = reg_read32(g_cap_base, 0x04);
    g_max_slots = hcsparams1 & 0xFF;
    g_max_ports = (hcsparams1 >> 24) & 0xFF;

    uint32_t hcsparams2 = reg_read32(g_cap_base, 0x08);
    uint32_t max_scratchpad = ((hcsparams2 >> 21) & 0x1F) << 5 | ((hcsparams2 >> 27) & 0x1F);

    uint32_t hccparams1 = reg_read32(g_cap_base, 0x10);

    if (xhci_do_bios_handoff(g_cap_base, hccparams1) != 0) {
        return -1;
    }
    g_ctx_size = (hccparams1 & (1u << 2)) ? 64 : 32;

    uint32_t dboff = reg_read32(g_cap_base, 0x14) & ~0x3u;
    uint32_t rtsoff = reg_read32(g_cap_base, 0x18) & ~0x1Fu;
    g_db_base = (volatile uint32_t *)(g_cap_base + dboff);
    g_rt_base = g_cap_base + rtsoff;

    if (xhci_reset_controller() != 0) {
        kprintf("xhci: controller reset timed out\n");
        return -1;
    }

    g_dcbaa = (uint64_t *)xhci_alloc_aligned(sizeof(uint64_t) * (g_max_slots + 1), 64);
    if (!g_dcbaa) {
        return -1;
    }
    xmemset(g_dcbaa, 0, sizeof(uint64_t) * (g_max_slots + 1));
    if (xhci_setup_scratchpad(max_scratchpad) != 0) {
        kprintf("xhci: out of memory setting up scratchpad buffers\n");
        return -1;
    }
    reg_write64(g_op_base, 0x30, (uint64_t)(uintptr_t)g_dcbaa);

    reg_write32(g_op_base, 0x38, g_max_slots);

    xhci_ring_init(&g_cmd_ring);
    if (!g_cmd_ring.trbs) {
        return -1;
    }
    reg_write64(g_op_base, 0x18, (uint64_t)(uintptr_t)g_cmd_ring.trbs | g_cmd_ring.cycle_state);

    g_event_ring = (xhci_trb_t *)xhci_alloc_aligned(sizeof(xhci_trb_t) * XHCI_EVENT_RING_SIZE, 64);
    if (!g_event_ring) {
        return -1;
    }
    xmemset(g_event_ring, 0, sizeof(xhci_trb_t) * XHCI_EVENT_RING_SIZE);
    g_event_dequeue_index = 0;
    g_event_cycle_state = 1;

    uint32_t *erst = (uint32_t *)xhci_alloc_aligned(16, 64);
    if (!erst) {
        return -1;
    }
    *(uint64_t *)erst = (uint64_t)(uintptr_t)g_event_ring;
    erst[2] = XHCI_EVENT_RING_SIZE;
    erst[3] = 0;

    reg_write32(g_rt_base, 0x20 + 0x08, 1);
    reg_write64(g_rt_base, 0x20 + 0x18, (uint64_t)(uintptr_t)g_event_ring);
    reg_write64(g_rt_base, 0x20 + 0x10, (uint64_t)(uintptr_t)erst);

    reg_write32(g_op_base, 0x00, (1u << 0));
    return 0;
}

int xhci_controller_ready(void) { return g_controller_ready; }
int xhci_keyboard_ready(void) { return g_keyboard_ready; }
int xhci_mouse_ready(void) { return g_mouse_ready; }

void xhci_print_status(void)
{
    if (!g_controller_ready) {
        kprintf("no xHCI controller found\n");
        return;
    }
    kprintf("xHCI controller: %u slot(s), %u port(s), %u-byte contexts\n",
            (unsigned int)g_max_slots, (unsigned int)g_max_ports, (unsigned int)g_ctx_size);
    if (g_keyboard_ready) {
        kprintf("USB keyboard: attached on port %u\n", (unsigned int)g_dev.port);
    } else {
        kprintf("USB keyboard: none detected\n");
    }
    if (g_mouse_ready) {
        kprintf("USB mouse: attached on port %u\n", (unsigned int)g_mouse_dev.port);
    } else {
        kprintf("USB mouse: none detected\n");
    }
    if (g_msc_ready) {
        kprintf("USB mass storage: attached on port %u, %u blocks x %u bytes\n",
                (unsigned int)g_msc_dev.port, (unsigned int)g_msc_dev.msc_block_count,
                (unsigned int)g_msc_dev.msc_block_size);
    } else if (g_msc_probe_done) {
        kprintf("USB mass storage: none detected\n");
    } else {
        kprintf("USB mass storage: still probing...\n");
    }
}

void xhci_task(void)
{
    g_dev.slot_id = -1;
    g_msc_dev.slot_id = -1;
    g_mouse_dev.slot_id = -1;

    pci_device_info_t info;
    pci_find_xhci(&info);
    if (!info.found) {

        g_msc_probe_done = 1;
        task_exit();
    }

    kprintf("xhci: controller %x:%x at bar 0x%x\n",
            (unsigned int)info.vendor_id, (unsigned int)info.device_id, (unsigned int)info.bar0_phys);

    if (xhci_bring_up_controller(info.bar0_phys) != 0) {
        kprintf("xhci: controller bring-up failed\n");
        g_msc_probe_done = 1;
        task_exit();
    }
    g_controller_ready = 1;

    uint8_t port, speed;
    uint8_t next_port = 1;

    while ((!g_keyboard_ready || !g_mouse_ready || !g_msc_ready) && xhci_find_connected_port(next_port, &port, &speed)) {
        xhci_enumerate_port(port, speed);
        next_port = port + 1;
    }
    g_msc_probe_done = 1;
    if (!g_keyboard_ready) {
        kprintf("xhci: no boot-protocol HID keyboard found on any port\n");
    }
    if (!g_mouse_ready) {
        kprintf("xhci: no boot-protocol HID mouse found on any port\n");
    }
    if (!g_msc_ready) {
        kprintf("xhci: no USB mass storage device found on any port\n");
    }

    for (;;) {
        xhci_pump_events();
        task_yield();
    }
}
