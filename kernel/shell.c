#include "shell.h"
#include "keyboard.h"
#include "tty.h"
#include "kprintf.h"
#include "kstring.h"
#include "sfs.h"
#include "pmm.h"
#include "scheduler.h"
#include "pit.h"
#include "ring3_demo.h"
#include "heap.h"
#include "xhci.h"
#include "loader.h"
#include "blockdev.h"
#include "e1000.h"
#include "net.h"
#include "input.h"
#include "mouse.h"
#include "cursor.h"
#include "griddemo.h"
#include "point.h"
#include "win.h"
#include "wm.h"
#include "target.h"
#include "clip.h"
#include "edit.h"
#include "files.h"
#include "mon.h"
#include "term.h"

#define SHELL_LINE_MAX 128

#define CAT_BUF_SIZE 4096

static char *skip_spaces(char *s)
{
    while (*s == ' ') s++;
    return s;
}

static char *next_token(char **cursor)
{
    char *s = skip_spaces(*cursor);
    if (*s == '\0') {
        *cursor = s;
        return (char *)0;
    }
    char *start = s;
    while (*s != '\0' && *s != ' ') s++;
    if (*s == ' ') {

        *s = '\0';
        s++;
    }
    *cursor = s;
    return start;
}

static uint32_t shell_read_line(char *buf, uint32_t maxlen)
{
    uint32_t len = 0;

    for (;;) {
        char c = keyboard_getchar();

        if (c == '\n') {
            tty_putchar('\n');
            buf[len] = '\0';
            return len;
        } else if (c == 0x15) {

            while (len > 0) { len--; tty_putchar('\b'); }
        } else if (c == '\b') {
            if (len > 0) {
                len--;
                tty_putchar('\b');
            }

        } else {
            if (len + 1 < maxlen) {
                buf[len++] = c;
                tty_putchar(c);
            }

        }
    }
}

static void cmd_help(void)
{
    kprintf("Commands:\n");
    kprintf("  help - shows this list\n");
    kprintf("  clear - clears the screen\n");
    kprintf("  echo <text> - print text back\n");
    kprintf("  ls - list root directory contents\n");
    kprintf("  cat <file> - print a file's contents\n");
    kprintf("  touch <file> - create an empty file\n");
    kprintf("  write <f> <text> - overwrite a file with text\n");
    kprintf("  append <f> <text> - append text to a file\n");
    kprintf("  rm <file> - delete a file\n");
    kprintf("  ps - list tasks and their state\n");
    kprintf("  mem - show used/free physical memory\n");
    kprintf("  uptime - show time since boot\n");
    kprintf("  ring3 - drop into a ring 3 test task\n");
    kprintf("  usb - show xHCI controller / USB keyboard / USB mass storage status\n");
    kprintf("  disk - show which backend (USB or ATA) is the active main storage\n");
    kprintf("  run <file> - load a flat binary from disk and run it in ring 3\n");
    kprintf("  net - show network card + IP status\n");
    kprintf("  ping <a.b.c.d> - send ICMP echo requests (try 10.0.2.2 in QEMU)\n");
    kprintf("  arp - show the ARP cache\n");
    kprintf("  netsend - send a raw test frame\n");
    kprintf("  evtest [move] - print key and mouse events until ESC (add 'move' to log motion too)\n");
    kprintf("  mouse - show mouse status and position\n");
    kprintf("  griddemo [percent] [seconds] - cell-grid stress test, default 10%% of cells for 5s (ESC stops)\n");
    kprintf("  cursor <arrow|caret|hand|busy|hide|show> - change the mouse cursor\n");
    kprintf("  actions [list|set <type> <cmd>|reset|save|load] - what clicking each kind of text does\n");
    kprintf("  clip [text] - show the clipboard, or set it\n");
    kprintf("  edit [file] [+line] - open the editor (a new name starts a new file)\n");
    kprintf("  files - open the file manager\n");
    kprintf("  mon - open the system monitor\n");
    kprintf("  term - open a shell in a window\n");
    kprintf("Mouse: hover a name to underline it, click to act, right click for a menu, drag to select+copy.\n");
    kprintf("Keys: Alt+H labels every target (press its letter), Ctrl+V pastes, Esc cancels.\n");
}

static void cmd_cat(char *filename)
{
    if (!filename) {
        kprintf("usage: cat <file>\n");
        return;
    }

    sfs_file_t f;
    if (sfs_open(filename, &f) != 0) {
        kprintf("cat: %s: no such file\n", filename);
        return;
    }

    char *buf = (char *)kmalloc(f.size + 1);
    uint32_t to_read = f.size;
    int truncated = 0;
    if (!buf) {
        buf = (char *)kmalloc(CAT_BUF_SIZE);
        if (!buf) {
            kprintf("cat: out of memory\n");
            return;
        }
        to_read = (f.size > CAT_BUF_SIZE - 1) ? (CAT_BUF_SIZE - 1) : f.size;
        truncated = 1;
    }

    uint32_t got = sfs_read(&f, buf, to_read);
    buf[got] = '\0';
    kprintf("%s", buf);
    if (truncated) {
        kprintf("\n[cat: heap couldn't fit the whole file, showed the first %u bytes]\n", (unsigned int)got);
    } else if (got == 0 || buf[got - 1] != '\n') {

        kprintf("\n");
    }
    kfree(buf);
}

static void cmd_touch(char *filename)
{
    if (!filename) {
        kprintf("usage: touch <file>\n");
        return;
    }
    if (sfs_create(filename) != 0) {
        kprintf("touch: could not create, either it already exists or the disk is full\n", filename);
    }
}

static void cmd_write(char *filename, char *text)
{
    if (!filename) {
        kprintf("usage: write <file> <text>\n");
        return;
    }

    sfs_file_t f;
    if (sfs_open(filename, &f) != 0) {

        if (sfs_create(filename) != 0 || sfs_open(filename, &f) != 0) {
            kprintf("write: could not create %s\n", filename);
            return;
        }
    }

    uint32_t len = kstrlen(text);
    if (sfs_write(&f, text, len) != 0) {
        kprintf("write: failed, disk could be full\n");
    }
}

static void cmd_append(char *filename, char *text)
{
    if (!filename) {
        kprintf("usage: append <file> <text>\n");
        return;
    }

    sfs_file_t f;
    if (sfs_open(filename, &f) != 0) {
        if (sfs_create(filename) != 0 || sfs_open(filename, &f) != 0) {
            kprintf("append: could not create %s\n", filename);
            return;
        }
    }

    uint32_t len = kstrlen(text);
    if (sfs_append(&f, text, len) != 0) {
        kprintf("append: only partly written (disk full)\n");
    }
}

static void cmd_rm(char *filename)
{
    if (!filename) {
        kprintf("usage: rm <file>\n");
        return;
    }
    if (sfs_delete(filename) != 0) {
        kprintf("rm: %s: no such file\n", filename);
    }
}

static void cmd_ps(void)
{
    kprintf("ID  STATE    NAME\n");
    int count = scheduler_task_count();
    for (int i = 0; i < count; i++) {
        task_info_t info;
        if (scheduler_get_task(i, &info) == 0) {
            kprintf("%d   %s  %s\n", info.id, info.state, info.name);
        }
    }
}

static void cmd_mem(void)
{
    uint64_t total = pmm_total_frames();
    uint64_t used  = pmm_used_frames();
    uint64_t free  = pmm_free_frames();

    kprintf("Physical Total: %u KB  Used: %u KB  Free: %u KB\n",
            (unsigned int)((total * PMM_FRAME_SIZE) / 1024),
            (unsigned int)((used  * PMM_FRAME_SIZE) / 1024),
            (unsigned int)((free  * PMM_FRAME_SIZE) / 1024));

    size_t heap_used = heap_used_bytes();
    size_t heap_free = heap_free_bytes();
    kprintf("Heap     -- Used: %u KB  Free: %u KB\n",
            (unsigned int)(heap_used / 1024),
            (unsigned int)(heap_free / 1024));
}

static void cmd_uptime(void)
{
    uint64_t ms = pit_get_millis();
    kprintf("uptime: %u.%u s\n", (unsigned int)(ms / 1000), (unsigned int)(ms % 1000));
}

static int ring3_task_id = -1;

static void cmd_ring3(void)
{

    if (ring3_task_id >= 0) {
        task_info_t info;
        if (scheduler_get_task(ring3_task_id, &info) == 0 && !kstreq(info.state, "UNUSED")) {
            kprintf("ring3 demo is already running as task %d, let it finish first.\n", ring3_task_id);
            return;
        }
    }

    ring3_task_id = task_create(ring3_demo_task_entry, "ring3_demo");
    if (ring3_task_id < 0) {
        kprintf("ring3: couldn't create task (out of task slots or physical memory)\n");
        return;
    }
    kprintf("spawned ring3 demo as task %d - it'll SYS_EXIT on its own once done, watch it with 'ps'\n", ring3_task_id);
}

static int program_task_id = -1;

int shell_run_program(const char *filename)
{
    if (program_task_id >= 0) {
        task_info_t info;
        if (scheduler_get_task(program_task_id, &info) == 0 && !kstreq(info.state, "UNUSED")) return -1;
    }
    if (program_load(filename) != 0) return -2;
    program_task_id = task_create(program_task_entry, filename);
    return program_task_id < 0 ? -3 : 0;
}

static void cmd_run(char *filename)
{
    if (!filename) {
        kprintf("usage: run <file>\n");
        return;
    }
    int r = shell_run_program(filename);
    if (r == -1) kprintf("a loaded program is already running as task %d, let it finish first.\n", program_task_id);
    else if (r == -3) kprintf("run: couldn't create task (out of task slots or physical memory)\n");
    else if (r == 0) kprintf("running %s as task %d - watch it with 'ps'\n", filename, program_task_id);
}

static void cmd_usb(void)
{

    xhci_print_status();
}

static void cmd_disk(void)
{
    blk_backend_t backend = blk_active_backend();
    switch (backend) {
        case BLK_BACKEND_USB:
            kprintf("main storage: USB mass storage, %u sectors (%u KB)\n",
                    (unsigned int)blk_sector_count(),
                    (unsigned int)((uint64_t)blk_sector_count() * BLK_SECTOR_SIZE / 1024));
            break;
        case BLK_BACKEND_ATA:
            kprintf("main storage: ATA disk, %u sectors (%u KB)\n",
                    (unsigned int)blk_sector_count(),
                    (unsigned int)((uint64_t)blk_sector_count() * BLK_SECTOR_SIZE / 1024));
            break;
        default:

            kprintf("main storage: none selected yet (still probing, or nothing found)\n");
            break;
    }
}

static void cmd_net(void)
{
    e1000_print_status();
    net_print_status();
}

static void cmd_netsend(void)
{
    uint8_t mac[6];
    if (e1000_get_mac(mac) != 0) {
        kprintf("netsend: no network card\n");
        return;
    }

    uint8_t frame[64];
    for (int i = 0; i < 64; i++) frame[i] = 0;
    for (int i = 0; i < 6; i++) { frame[i] = 0xFF; frame[6 + i] = mac[i]; }
    frame[12] = 0x88;
    frame[13] = 0xB5;
    const char *msg = "KairoxKernel says hi";
    for (int i = 0; msg[i]; i++) frame[14 + i] = (uint8_t)msg[i];

    if (e1000_send(frame, 60) == 0) {
        kprintf("netsend: sent 60 byte test frame\n");
    } else {
        kprintf("netsend: send failed\n");
    }
}

static void cmd_arp(void)
{
    net_arp_print();
}

static void cmd_ping(char *arg)
{
    if (!arg) {
        kprintf("usage: ping <a.b.c.d>\n");
        return;
    }
    uint8_t ip[4];
    if (net_parse_ip(arg, ip) != 0) {
        kprintf("ping: '%s' isn't an IPv4 address (use a.b.c.d)\n", arg);
        return;
    }

    for (int i = 0; i < 4; i++) {
        uint32_t rtt = 0;
        int r = net_ping(ip, 2000, &rtt);
        if (r == 0) {
            kprintf("reply from %u.%u.%u.%u: seq=%d time=%u ms\n",
                    (unsigned int)ip[0], (unsigned int)ip[1], (unsigned int)ip[2], (unsigned int)ip[3],
                    i + 1, (unsigned int)rtt);
        } else if (r == -1) {
            kprintf("ping: no ARP answer for that address\n");
        } else if (r == -2) {
            kprintf("ping: seq=%d timed out\n", i + 1);
        } else if (r == -4) {
            kprintf("ping: no network card\n");
            return;
        } else {
            kprintf("ping: send failed\n");
        }
        if (i < 3) pit_sleep_ms(1000);
    }
}

static const char *key_name(uint16_t k, char *buf)
{
    if (k >= 0x21 && k < 0x7F) { buf[0] = (char)k; buf[1] = 0; return buf; }
    switch (k) {
    case KEY_SPACE:     return "Space";
    case KEY_ENTER:     return "Enter";
    case KEY_TAB:       return "Tab";
    case KEY_BACKSPACE: return "Backspace";
    case KEY_ESC:       return "Esc";
    case KEY_UP:        return "Up";
    case KEY_DOWN:      return "Down";
    case KEY_LEFT:      return "Left";
    case KEY_RIGHT:     return "Right";
    case KEY_HOME:      return "Home";
    case KEY_END:       return "End";
    case KEY_PAGEUP:    return "PageUp";
    case KEY_PAGEDOWN:  return "PageDown";
    case KEY_INSERT:    return "Insert";
    case KEY_DELETE:    return "Delete";
    case KEY_LSHIFT:    return "LShift";
    case KEY_RSHIFT:    return "RShift";
    case KEY_LCTRL:     return "LCtrl";
    case KEY_RCTRL:     return "RCtrl";
    case KEY_LALT:      return "LAlt";
    case KEY_RALT:      return "RAlt";
    case KEY_CAPSLOCK:  return "CapsLock";
    default: break;
    }
    if (k >= KEY_F1 && k <= KEY_F12) {

        static const char *const f[12] = { "F1","F2","F3","F4","F5","F6","F7","F8","F9","F10","F11","F12" };
        return f[k - KEY_F1];
    }
    return "?";
}

static void cmd_evtest(char *arg)
{
    int log_moves = (arg && kstreq(arg, "move"));
    kprintf("evtest: type, click, scroll. ESC quits.%s\n", log_moves ? "" : " (motion not logged; run 'evtest move' for that)");

    for (;;) {
        int idle = 1;
        key_event_t k;
        mouse_event_t m;

        if (keyboard_poll_event(&k)) {
            idle = 0;
            char nb[2];
            kprintf("key   %s %s  mods=%c%c%c%c",
                    key_name(k.key, nb),
                    !k.pressed ? "up  " : (k.repeat ? "rep " : "down"),
                    (k.mods & MOD_SHIFT) ? 'S' : '-',
                    (k.mods & MOD_CTRL)  ? 'C' : '-',
                    (k.mods & MOD_ALT)   ? 'A' : '-',
                    (k.mods & MOD_CAPS)  ? 'L' : '-');
            if (k.text >= 0x20 && k.text < 0x7F) kprintf("  text='%c'", k.text);
            kprintf("\n");
            if (k.key == KEY_ESC && k.pressed) break;
        }

        if (mouse_poll_event(&m)) {
            idle = 0;
            if (m.type == MOUSE_EV_MOVE) {
                if (log_moves) kprintf("mouse move  x=%d y=%d buttons=%d\n", (int)m.x, (int)m.y, (int)m.buttons);
            } else if (m.type == MOUSE_EV_BUTTON) {
                kprintf("mouse btn   x=%d y=%d buttons=%d changed=%d\n", (int)m.x, (int)m.y, (int)m.buttons, (int)m.changed);
            } else {
                kprintf("mouse wheel %d at x=%d y=%d\n", (int)m.wheel, (int)m.x, (int)m.y);
            }
        }

        if (idle) __asm__ volatile ("sti; hlt");
    }
    kprintf("evtest: done\n");
}

static int parse_int_arg(const char *s, int fallback)
{
    if (!s || *s < '0' || *s > '9') return fallback;
    int v = 0;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; }
    return v;
}

static void cmd_griddemo(char **cursor)
{
    int percent = parse_int_arg(next_token(cursor), 10);
    int seconds = parse_int_arg(next_token(cursor), 5);
    griddemo_run(percent, seconds);
}

static void cmd_mouse(void)
{
    if (!mouse_present()) {
        kprintf("mouse: none detected (PS/2 aux port gave no ACK, no USB mouse found -- see `usb`)\n");
        return;
    }
    int x, y;
    uint8_t b;
    mouse_get_state(&x, &y, &b);
    kprintf("mouse: %s%s%s%s, at x=%d y=%d, buttons=%d\n",
            mouse_ps2_present() ? "PS/2" : "",
            (mouse_ps2_present() && mouse_usb_present()) ? " + " : "",
            mouse_usb_present() ? "USB" : "",
            mouse_has_wheel() ? " (PS/2 wheel)" : "", x, y, (int)b);
    kprintf("cursor: %s\n", cursor_available() ? "framebuffer available" : "unavailable (VGA text mode, no pixels to draw on)");
}

static void cmd_cursor(char *arg)
{
    if (!cursor_available()) {
        kprintf("cursor: no framebuffer, nothing to draw on\n");
        return;
    }
    if (!arg)                       kprintf("usage: cursor <arrow|caret|hand|busy|hide|show>\n");
    else if (kstreq(arg, "arrow"))  cursor_set_shape(CURSOR_ARROW);
    else if (kstreq(arg, "caret"))  cursor_set_shape(CURSOR_CARET);
    else if (kstreq(arg, "hand"))   cursor_set_shape(CURSOR_HAND);
    else if (kstreq(arg, "busy"))   cursor_set_shape(CURSOR_BUSY);
    else if (kstreq(arg, "hide"))   cursor_hide();
    else if (kstreq(arg, "show"))   cursor_show();
    else                            kprintf("usage: cursor <arrow|caret|hand|busy|hide|show>\n");
}

static void shell_inject(const char *text, int mode)
{
    if (mode != PT_APPEND) keyboard_push_char(0x15);
    uint32_t n = 0;
    for (; text[n] && n < SHELL_LINE_MAX - 8; n++) {
        if (text[n] >= 32 && text[n] < 127) keyboard_push_char(text[n]);
    }
    if (mode == PT_RUN) keyboard_push_char('\n');
}

#define EXISTS_CACHE 16
static struct { char name[28]; int yes; } exists_cache[EXISTS_CACHE];
static int exists_cache_n = 0, exists_cache_next = 0;

static void exists_cache_clear(void) { exists_cache_n = 0; exists_cache_next = 0; }

static int shell_file_exists(const char *name)
{
    for (int i = 0; i < exists_cache_n; i++)
        if (kstreq(exists_cache[i].name, name)) return exists_cache[i].yes;

    sfs_file_t f;
    int yes = sfs_open(name, &f) == 0;

    int slot = exists_cache_next;
    exists_cache_next = (exists_cache_next + 1) % EXISTS_CACHE;
    if (exists_cache_n < EXISTS_CACHE) exists_cache_n++;
    kstrcopy(exists_cache[slot].name, name, sizeof exists_cache[slot].name);
    exists_cache[slot].yes = yes;
    return yes;
}

#define ACTIONS_FILE "actions.cfg"

static int actions_load(void)
{
    sfs_file_t f;
    if (sfs_open(ACTIONS_FILE, &f) != 0) return -1;
    static char buf[1024];
    uint32_t n = f.size < sizeof buf - 1 ? f.size : (uint32_t)sizeof buf - 1;
    n = sfs_read(&f, buf, n);
    buf[n] = 0;
    int applied = 0;
    for (char *s = buf; *s; ) {
        char *line = s;
        while (*s && *s != '\n') s++;
        if (*s) *s++ = 0;
        if (actions_parse_line(line) == 0 && line[0] && line[0] != '#') applied++;
    }
    return applied;
}

static void print_padded(const char *s, int width)
{
    int n = 0;
    while (s[n]) { tty_putchar(s[n]); n++; }
    for (; n < width; n++) tty_putchar(' ');
}

static void cmd_actions(char **cursor)
{
    char *sub = next_token(cursor);
    if (!sub || kstreq(sub, "list")) {
        kprintf("what a click does, per kind of text (edit with: actions set <type> <command>)\n");
        for (int t = 1; t < TGT_TYPE_COUNT; t++) {
            kprintf("  ");
            print_padded(actions_type_name(t), 10);
            kprintf("%s\n", actions_click(t));
        }
        kprintf("{} = the text clicked, {file}/{line} split path:line, @copy copies, @select selects, @type puts it on the line, @none does nothing\n");
    } else if (kstreq(sub, "set")) {
        char *type = next_token(cursor);
        char *tmpl = skip_spaces(*cursor);
        int t = type ? actions_type_from_name(type) : -1;
        if (t < 0 || !*tmpl) {
            kprintf("usage: actions set <path|dir|url|fileline|command|word|custom|ip|number> <command or @verb>\n");
        } else if (actions_set_click(t, tmpl) != 0) {
            kprintf("actions: command too long (max %d characters)\n", ACT_CMD_MAX - 1);
        }
    } else if (kstreq(sub, "reset")) {
        actions_init();
    } else if (kstreq(sub, "save")) {
        static char text[512];
        if (actions_serialize(text, sizeof text) < 0) { kprintf("actions: too big to save\n"); return; }
        cmd_write(ACTIONS_FILE, text);
    } else if (kstreq(sub, "load")) {
        int n = actions_load();
        if (n < 0) kprintf("actions: no %s on disk\n", ACTIONS_FILE);
        else kprintf("actions: %d lines applied\n", n);
    } else {
        kprintf("usage: actions [list | set <type> <command> | reset | save | load]\n");
    }
}

static void cmd_clip(char **cursor)
{
    char *text = skip_spaces(*cursor);
    if (*text) {
        clip_set(text, kstrlen(text));
        return;
    }
    static char buf[CLIP_MAX + 1];
    uint32_t n = clip_get(buf, sizeof buf);
    if (n == 0) kprintf("clipboard is empty\n");
    else kprintf("%s\n", buf);
}

static void shell_dispatch(char *line)
{
    char *cursor = line;
    char *cmd = next_token(&cursor);

    if (!cmd) {
        return;
    }

    if (kstreq(cmd, "help")) {
        cmd_help();
    } else if (kstreq(cmd, "clear")) {
        tty_init();
    } else if (kstreq(cmd, "echo")) {
        char *msg = skip_spaces(cursor);
        kprintf("%s\n", msg);
    } else if (kstreq(cmd, "ls")) {
        sfs_list();
    } else if (kstreq(cmd, "cat")) {
        cmd_cat(next_token(&cursor));
    } else if (kstreq(cmd, "touch")) {
        cmd_touch(next_token(&cursor));
    } else if (kstreq(cmd, "write")) {
        char *filename = next_token(&cursor);

        char *text = skip_spaces(cursor);
        cmd_write(filename, text);
    } else if (kstreq(cmd, "append")) {
        char *filename = next_token(&cursor);
        char *text = skip_spaces(cursor);
        cmd_append(filename, text);
    } else if (kstreq(cmd, "rm")) {
        cmd_rm(next_token(&cursor));
    } else if (kstreq(cmd, "ps")) {
        cmd_ps();
    } else if (kstreq(cmd, "mem")) {
        cmd_mem();
    } else if (kstreq(cmd, "uptime")) {
        cmd_uptime();
    } else if (kstreq(cmd, "ring3")) {
        cmd_ring3();
    } else if (kstreq(cmd, "usb")) {
        cmd_usb();
    } else if (kstreq(cmd, "disk")) {
        cmd_disk();
    } else if (kstreq(cmd, "run")) {
        cmd_run(next_token(&cursor));
    } else if (kstreq(cmd, "net")) {
        cmd_net();
    } else if (kstreq(cmd, "netsend")) {
        cmd_netsend();
    } else if (kstreq(cmd, "arp")) {
        cmd_arp();
    } else if (kstreq(cmd, "ping")) {
        cmd_ping(next_token(&cursor));
    } else if (kstreq(cmd, "evtest")) {
        cmd_evtest(next_token(&cursor));
    } else if (kstreq(cmd, "mouse")) {
        cmd_mouse();
    } else if (kstreq(cmd, "griddemo")) {
        cmd_griddemo(&cursor);
    } else if (kstreq(cmd, "cursor")) {
        cmd_cursor(next_token(&cursor));
    } else if (kstreq(cmd, "actions")) {
        cmd_actions(&cursor);
    } else if (kstreq(cmd, "clip")) {
        cmd_clip(&cursor);
    } else if (kstreq(cmd, "edit")) {
        char *file = next_token(&cursor);
        char *plus = next_token(&cursor);
        edit_open_at(file, plus && plus[0] == '+' ? parse_int_arg(plus + 1, 0) : 0);
    } else if (kstreq(cmd, "files")) {
        files_open();
    } else if (kstreq(cmd, "mon")) {
        mon_open();
    } else if (kstreq(cmd, "term")) {
        term_open();
    } else {
        kprintf("dunno what that means, use help\n", cmd);
    }
}

static int bar_mem_percent(void)
{
    uint64_t total = pmm_total_frames();
    if (total == 0) return -1;
    return (int)(((total - pmm_free_frames()) * 100) / total);
}

static int bar_cpu_percent(void) { return -1; }

static const char *bar_net_ip(void) { return net_ip_string(); }

static void bar_clock(char out[9])
{
    uint64_t s = pit_get_millis() / 1000;
    unsigned h = (unsigned)((s / 3600) % 100), m = (unsigned)((s / 60) % 60), c = (unsigned)(s % 60);
    out[0] = (char)('0' + h / 10); out[1] = (char)('0' + h % 10); out[2] = ':';
    out[3] = (char)('0' + m / 10); out[4] = (char)('0' + m % 10); out[5] = ':';
    out[6] = (char)('0' + c / 10); out[7] = (char)('0' + c % 10); out[8] = 0;
}

void shell_exec(char *line)
{
    exists_cache_clear();
    shell_dispatch(line);
}

static void bar_launch(const char *name)
{
    if (kstreq(name, "edit")) { edit_open(0); return; }
    if (kstreq(name, "files")) { files_open(); return; }
    if (kstreq(name, "mon")) { mon_open(); return; }
    if (kstreq(name, "term")) { term_open(); return; }

    char cmd[40];
    uint32_t n = 0;
    const char *pre = kstreq(name, "griddemo") ? "" : "run ";
    for (; pre[n]; n++) cmd[n] = pre[n];
    for (uint32_t k = 0; name[k] && n + 1 < sizeof cmd; k++) cmd[n++] = name[k];
    cmd[n] = 0;
    shell_inject(cmd, PT_RUN);
}

void shell_task(void)
{

    static char line[SHELL_LINE_MAX];

    tty_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);

    point_init(shell_inject, shell_file_exists);
    {
        static const wm_status_t st = { bar_mem_percent, bar_cpu_percent, bar_net_ip, bar_clock };
        wm_set_status(&st);
        wm_add_launcher("term");
        wm_add_launcher("edit");
        wm_add_launcher("files");
        wm_add_launcher("mon");
        wm_add_launcher("winlist");
        win_set_launcher(bar_launch);
    }
    actions_load();

    for (;;) {
        tty_set_color(VGA_COLOR_LIGHT_GREEN, VGA_COLOR_BLACK);
        kprintf("Shell>");
        tty_set_color(VGA_COLOR_LIGHT_GREY, VGA_COLOR_BLACK);

        exists_cache_clear();
        shell_read_line(line, SHELL_LINE_MAX);
        shell_dispatch(line);
    }
}
