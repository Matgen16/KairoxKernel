#include <stdint.h>
#include "io.h"
#include "pic.h"
#include "gfx.h"
#include "cursor.h"
#include "mouse.h"

#define PS2_DATA    0x60
#define PS2_STATUS  0x64
#define PS2_CMD     0x64

#define ST_OUT      0x01
#define ST_IN       0x02
#define ST_AUX      0x20

#define PS2_TIMEOUT 100000

#define MOUSE_ACK    0xFA
#define MOUSE_RESEND 0xFE

#define IRQ_CASCADE  2
#define IRQ_MOUSE    12

static int present  = 0;
static int ps2_present = 0;
static int usb_present = 0;
static int has_wheel = 0;
static int pkt_len  = 3;

static int     pos_x, pos_y;
static int     max_x = 639, max_y = 399;
static uint8_t btn = 0;

#define MQ_SIZE 64
static mouse_event_t mq[MQ_SIZE];
static volatile uint8_t mq_head = 0, mq_tail = 0;

static inline uint8_t mq_next(uint8_t i) { return (uint8_t)((i + 1) & (MQ_SIZE - 1)); }

static void mq_push(const mouse_event_t *e)
{
    uint64_t f = irq_save();

    if (e->type == MOUSE_EV_MOVE && mq_head != mq_tail) {
        uint8_t last = (uint8_t)((mq_head - 1) & (MQ_SIZE - 1));
        if (mq[last].type == MOUSE_EV_MOVE) {
            mq[last] = *e;
            irq_restore(f);
            return;
        }
    }
    uint8_t next = mq_next(mq_head);
    if (next != mq_tail) {
        mq[mq_head] = *e;
        mq_head = next;
    }
    irq_restore(f);
}

int mouse_poll_event(mouse_event_t *out)
{
    uint64_t f = irq_save();
    int got = 0;
    if (mq_head != mq_tail) {
        *out = mq[mq_tail];
        mq_tail = mq_next(mq_tail);
        got = 1;
    }
    irq_restore(f);
    return got;
}

void mouse_wait_event(mouse_event_t *out)
{
    while (!mouse_poll_event(out)) {
        cpu_idle();
    }
}

void mouse_get_state(int *x, int *y, uint8_t *buttons)
{
    uint64_t f = irq_save();
    if (x) *x = pos_x;
    if (y) *y = pos_y;
    if (buttons) *buttons = btn;
    irq_restore(f);
}

void mouse_push_motion(int dx, int dy, uint8_t buttons, int wheel)
{

    uint64_t irqf = irq_save();
    buttons &= 7;

    if (dx || dy) {
        pos_x += dx;
        pos_y += dy;
        if (pos_x < 0) pos_x = 0; else if (pos_x > max_x) pos_x = max_x;
        if (pos_y < 0) pos_y = 0; else if (pos_y > max_y) pos_y = max_y;

        mouse_event_t e;
        e.type = MOUSE_EV_MOVE; e.buttons = buttons; e.changed = 0; e.wheel = 0;
        e.x = (int16_t)pos_x; e.y = (int16_t)pos_y;
        mq_push(&e);
        cursor_move(pos_x, pos_y);
    }

    if (buttons != btn) {
        mouse_event_t e;
        e.type = MOUSE_EV_BUTTON; e.buttons = buttons; e.changed = (uint8_t)(buttons ^ btn); e.wheel = 0;
        e.x = (int16_t)pos_x; e.y = (int16_t)pos_y;
        btn = buttons;
        mq_push(&e);
    }

    if (wheel) {
        mouse_event_t e;
        e.type = MOUSE_EV_WHEEL; e.buttons = buttons; e.changed = 0;
        e.wheel = (int8_t)(wheel > 127 ? 127 : (wheel < -128 ? -128 : wheel));
        e.x = (int16_t)pos_x; e.y = (int16_t)pos_y;
        mq_push(&e);
    }
    irq_restore(irqf);
}

static void pointer_reset(void)
{
    if (gfx_available()) {
        gfx_info_t gi;
        gfx_get_info(&gi);
        max_x = (int)gi.width - 1;
        max_y = (int)gi.height - 1;
    }
    pos_x = (max_x + 1) / 2;
    pos_y = (max_y + 1) / 2;
    btn = 0;
}

void mouse_usb_attach(void)
{
    uint64_t f = irq_save();
    if (!present) {
        pointer_reset();
        present = 1;
    }
    usb_present = 1;
    irq_restore(f);
    if (cursor_available()) {
        cursor_show();
    }
}

static int wait_write(void)
{
    uint32_t t = PS2_TIMEOUT;
    while ((inb(PS2_STATUS) & ST_IN) && --t) io_wait();
    return t > 0;
}

static int wait_read(void)
{
    uint32_t t = PS2_TIMEOUT;
    while (!(inb(PS2_STATUS) & ST_OUT) && --t) io_wait();
    return t > 0;
}

static void flush_output(void)
{
    for (int i = 0; i < 64 && (inb(PS2_STATUS) & ST_OUT); i++) {
        (void)inb(PS2_DATA);
        io_wait();
    }
}

static int mouse_write(uint8_t b)
{
    if (!wait_write()) return 0;
    outb(PS2_CMD, 0xD4);
    if (!wait_write()) return 0;
    outb(PS2_DATA, b);
    return 1;
}

static int mouse_read(uint8_t *b)
{
    if (!wait_read()) return 0;
    *b = inb(PS2_DATA);
    return 1;
}

static int mouse_cmd(uint8_t b)
{
    for (int tries = 0; tries < 3; tries++) {
        uint8_t r;
        if (!mouse_write(b) || !mouse_read(&r)) return 0;
        if (r == MOUSE_ACK) return 1;
        if (r != MOUSE_RESEND) return 0;
    }
    return 0;
}

static int set_sample_rate(uint8_t rate)
{
    return mouse_cmd(0xF3) && mouse_cmd(rate);
}

int mouse_init(void)
{
    present = 0;
    flush_output();

    if (!wait_write()) return 0;
    outb(PS2_CMD, 0xA8);

    if (!wait_write()) return 0;
    outb(PS2_CMD, 0x20);
    uint8_t ccb;
    if (!wait_read()) return 0;
    ccb = inb(PS2_DATA);
    ccb |= 0x02;
    ccb &= (uint8_t)~0x20;
    if (!wait_write()) return 0;
    outb(PS2_CMD, 0x60);
    if (!wait_write()) return 0;
    outb(PS2_DATA, ccb);

    if (!mouse_cmd(0xF6)) return 0;
    set_sample_rate(200);
    set_sample_rate(100);
    set_sample_rate(80);

    has_wheel = 0;
    pkt_len = 3;
    if (mouse_cmd(0xF2)) {
        uint8_t id;
        if (mouse_read(&id) && id == 3) {
            has_wheel = 1;
            pkt_len = 4;
        }
    }

    set_sample_rate(100);
    mouse_cmd(0xE8); mouse_cmd(0x02);

    if (!mouse_cmd(0xF4)) return 0;
    flush_output();

    pointer_reset();

    present = 1;
    ps2_present = 1;
    pic_unmask_irq(IRQ_CASCADE);
    pic_unmask_irq(IRQ_MOUSE);
    return 1;
}

int mouse_present(void)   { return present; }
int mouse_usb_present(void) { return usb_present; }
int mouse_ps2_present(void) { return ps2_present; }
int mouse_has_wheel(void) { return has_wheel; }

static uint8_t pkt[4];
static int     pkt_idx = 0;

static void packet_complete(void)
{
    uint8_t flags = pkt[0];
    if (flags & 0xC0) return;

    int dx = (int)pkt[1] - (int)((flags << 4) & 0x100);
    int dy = (int)pkt[2] - (int)((flags << 3) & 0x100);
    dy = -dy;

    int wheel = 0;
    if (pkt_len == 4) {
        wheel = pkt[3] & 0x0F;
        if (wheel & 0x08) wheel -= 16;
    }

    mouse_push_motion(dx, dy, (uint8_t)(flags & 7), wheel);
}

static void feed_byte(uint8_t b)
{

    if (pkt_idx == 0 && !(b & 0x08)) return;
    pkt[pkt_idx++] = b;
    if (pkt_idx >= pkt_len) {
        pkt_idx = 0;
        packet_complete();
    }
}

void mouse_handler(void)
{

    for (int i = 0; i < 8; i++) {
        uint8_t st = inb(PS2_STATUS);
        if ((st & (ST_OUT | ST_AUX)) != (ST_OUT | ST_AUX)) break;
        feed_byte(inb(PS2_DATA));
    }
    pic_send_eoi(IRQ_MOUSE);
}
