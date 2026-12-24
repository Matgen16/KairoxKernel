#include <stdint.h>
#include "io.h"
#include "tty.h"
#include "pic.h"
#include "keyboard.h"

#define KBD_DATA_PORT    0x60
#define KBD_STATUS_PORT  0x64
#define KBD_CMD_PORT     0x64

#define KBD_STATUS_OUTPUT 0x01
#define KBD_STATUS_INPUT  0x02
#define KBD_STATUS_AUX    0x20

#define KBD_CMD_ENABLE   0xAE
#define KBD_CMD_DISABLE  0xAD
#define KBD_CMD_SCAN_ON  0xF4

#define IRQ_KEYBOARD     1

#define KBD_TIMEOUT      100000

#define KBD_QUEUE_SIZE 128
static key_event_t kbd_queue[KBD_QUEUE_SIZE];
static volatile uint8_t kbd_head = 0;
static volatile uint8_t kbd_tail = 0;

static inline uint8_t q_next(uint8_t i) { return (uint8_t)((i + 1) & (KBD_QUEUE_SIZE - 1)); }

static int  (*key_hook)(const key_event_t *) = 0;
static void (*idle_hook)(void) = 0;
void keyboard_set_key_hook(int (*hook)(const key_event_t *ev)) { key_hook = hook; }
void keyboard_set_idle_hook(void (*hook)(void)) { idle_hook = hook; }

void keyboard_push_event(const key_event_t *ev)
{
    if (key_hook && key_hook(ev)) return;
    uint64_t f = irq_save();
    uint8_t next = q_next(kbd_head);
    if (next != kbd_tail) {
        kbd_queue[kbd_head] = *ev;
        kbd_head = next;
    }
    irq_restore(f);
}

int keyboard_poll_event(key_event_t *out)
{
    uint64_t f = irq_save();
    int got = 0;
    if (kbd_head != kbd_tail) {
        *out = kbd_queue[kbd_tail];
        kbd_tail = q_next(kbd_tail);
        got = 1;
    }
    irq_restore(f);
    return got;
}

void keyboard_wait_event(key_event_t *out)
{
    while (!keyboard_poll_event(out)) {
        cpu_idle();
    }
}

static int event_is_char(const key_event_t *e) { return e->pressed && e->text != 0; }

static void drop_noncharacter_head(void)
{
    while (kbd_head != kbd_tail && !event_is_char(&kbd_queue[kbd_tail])) {
        kbd_tail = q_next(kbd_tail);
    }
}

static volatile int kbd_grab = 0;

void keyboard_set_grab(int on) { kbd_grab = on ? 1 : 0; }
int  keyboard_grabbed(void)    { return kbd_grab; }

int keyboard_available(void)
{
    if (kbd_grab) return 0;
    uint64_t f = irq_save();
    drop_noncharacter_head();
    int avail = (kbd_head != kbd_tail);
    irq_restore(f);
    return avail;
}

char keyboard_getchar(void)
{
    for (;;) {
        if (kbd_grab) { cpu_idle(); continue; }
        uint64_t f = irq_save();
        drop_noncharacter_head();
        if (kbd_head != kbd_tail) {
            char c = kbd_queue[kbd_tail].text;
            kbd_tail = q_next(kbd_tail);
            irq_restore(f);
            return c;
        }
        irq_restore(f);
        if (idle_hook) idle_hook();
        cpu_idle();
    }
}

void keyboard_push_char(char c)
{
    key_event_t e;
    e.key = (uint8_t)c;
    e.mods = 0;
    e.pressed = 1;
    e.repeat = 0;
    e.text = c;
    keyboard_push_event(&e);
}

static const char scancode_ascii[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t','q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n',
    0,   'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`',
    0,   '\\','z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,
    '*', 0,   ' ', 0,
};

static const char scancode_ascii_shift[128] = {
    0,   27,  '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
    '\t','Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n',
    0,   'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~',
    0,   '|', 'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0,
    '*', 0,   ' ', 0,
};

static uint8_t key_down[32];

static int  shift_l, shift_r, ctrl_l, ctrl_r, alt_l, alt_r, caps_on;
static int  got_e0 = 0;
static int  skip_bytes = 0;

static uint8_t current_mods(void)
{
    uint8_t m = 0;
    if (shift_l || shift_r) m |= MOD_SHIFT;
    if (ctrl_l  || ctrl_r)  m |= MOD_CTRL;
    if (alt_l   || alt_r)   m |= MOD_ALT;
    if (caps_on)            m |= MOD_CAPS;
    return m;
}

static void emit(uint16_t key, int pressed, int repeat, char text)
{
    key_event_t e;
    e.key = key;
    e.mods = current_mods();
    e.pressed = (uint8_t)pressed;
    e.repeat = (uint8_t)repeat;

    e.text = (pressed && !(e.mods & (MOD_CTRL | MOD_ALT))) ? text : 0;
    keyboard_push_event(&e);
}

static void process_scancode(uint8_t sc)
{
    if (skip_bytes) { skip_bytes--; return; }
    if (sc == 0xE0) { got_e0 = 1; return; }
    if (sc == 0xE1) { skip_bytes = 5; return; }
    if (sc == 0xFA || sc == 0xFE) return;

    int ext     = got_e0;
    got_e0      = 0;
    int pressed = !(sc & 0x80);
    uint8_t code = sc & 0x7F;

    if (ext && (code == 0x2A || code == 0x36)) return;

    uint8_t idx = (uint8_t)(code | (ext ? 0x80 : 0));
    int was_down = (key_down[idx >> 3] >> (idx & 7)) & 1;
    if (pressed) key_down[idx >> 3] |= (uint8_t)(1u << (idx & 7));
    else         key_down[idx >> 3] &= (uint8_t)~(1u << (idx & 7));
    int repeat = pressed && was_down;

    uint16_t key = KEY_NONE;
    char text = 0;

    if (ext) {
        switch (code) {
        case 0x48: key = KEY_UP;       break;
        case 0x50: key = KEY_DOWN;     break;
        case 0x4B: key = KEY_LEFT;     break;
        case 0x4D: key = KEY_RIGHT;    break;
        case 0x47: key = KEY_HOME;     break;
        case 0x4F: key = KEY_END;      break;
        case 0x49: key = KEY_PAGEUP;   break;
        case 0x51: key = KEY_PAGEDOWN; break;
        case 0x52: key = KEY_INSERT;   break;
        case 0x53: key = KEY_DELETE;   break;
        case 0x1D: key = KEY_RCTRL; ctrl_r = pressed; break;
        case 0x38: key = KEY_RALT;  alt_r  = pressed; break;
        case 0x1C: key = KEY_ENTER; text = '\n'; break;
        case 0x35: key = '/';       text = '/';  break;
        default: return;
        }
        emit(key, pressed, repeat, text);
        return;
    }

    switch (code) {
    case 0x2A: key = KEY_LSHIFT; shift_l = pressed; break;
    case 0x36: key = KEY_RSHIFT; shift_r = pressed; break;
    case 0x1D: key = KEY_LCTRL;  ctrl_l  = pressed; break;
    case 0x38: key = KEY_LALT;   alt_l   = pressed; break;
    case 0x3A:
        key = KEY_CAPSLOCK;
        if (pressed && !repeat) caps_on = !caps_on;
        break;
    default:
        if (code >= 0x3B && code <= 0x44) {
            key = (uint16_t)(KEY_F1 + (code - 0x3B));
        } else if (code == 0x57) {
            key = KEY_F1 + 10;
        } else if (code == 0x58) {
            key = KEY_F12;
        } else if (scancode_ascii[code]) {
            char base = scancode_ascii[code];
            int shifted = (shift_l || shift_r);
            if (base >= 'a' && base <= 'z') shifted ^= caps_on;
            key  = (uint8_t)base;
            text = shifted ? scancode_ascii_shift[code] : base;
        } else {
            return;
        }
        break;
    }

    emit(key, pressed, repeat, text);
}

static int kbd_wait_write(void) {
    uint32_t timeout = KBD_TIMEOUT;
    while ((inb(KBD_STATUS_PORT) & KBD_STATUS_INPUT) && --timeout) {
        io_wait();
    }
    return timeout > 0;
}

static int kbd_wait_read(void) {
    uint32_t timeout = KBD_TIMEOUT;
    while (!(inb(KBD_STATUS_PORT) & KBD_STATUS_OUTPUT) && --timeout) {
        io_wait();
    }
    return timeout > 0;
}

void keyboard_drain(void) {
    uint32_t timeout = 1000;
    while ((inb(KBD_STATUS_PORT) & KBD_STATUS_OUTPUT) && --timeout) {
        (void)inb(KBD_DATA_PORT);
        io_wait();
    }
}

void keyboard_init(void) {
    keyboard_drain();

    if (!kbd_wait_write()) return;
    outb(KBD_CMD_PORT, KBD_CMD_DISABLE);

    if (!kbd_wait_write()) return;
    outb(KBD_CMD_PORT, 0x20);

    if (!kbd_wait_read()) return;
    uint8_t cmd = inb(KBD_DATA_PORT);

    cmd |= 0x01;
    cmd |= 0x40;

    if (!kbd_wait_write()) return;
    outb(KBD_CMD_PORT, 0x60);

    if (!kbd_wait_write()) return;
    outb(KBD_DATA_PORT, cmd);

    if (!kbd_wait_write()) return;
    outb(KBD_CMD_PORT, KBD_CMD_ENABLE);

    if (!kbd_wait_write()) return;
    outb(KBD_DATA_PORT, KBD_CMD_SCAN_ON);

    if (kbd_wait_read()) {
        (void)inb(KBD_DATA_PORT);
    }

    keyboard_drain();
    pic_unmask_irq(IRQ_KEYBOARD);
}

void keyboard_handler(void) {
    uint8_t status = inb(KBD_STATUS_PORT);

    if ((status & KBD_STATUS_OUTPUT) && !(status & KBD_STATUS_AUX)) {
        process_scancode(inb(KBD_DATA_PORT));
    }

    pic_send_eoi(IRQ_KEYBOARD);
}
