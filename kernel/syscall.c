#include "syscall.h"
#include "kprintf.h"
#include "tty.h"
#include "keyboard.h"
#include "sfs.h"
#include "vmm.h"
#include "scheduler.h"
#include "pit.h"
#include "gfx.h"
#include "win.h"

#define SYS_PATH_MAX 32

void syscall_init_fd_table(fd_entry_t *fds)
{
    for (int i = 0; i < MAX_FDS; i++) {
        fds[i].in_use = 0;
        fds[i].is_file = 0;
        fds[i].offset = 0;
    }

    fds[SYS_FD_STDIN].in_use  = 1;
    fds[SYS_FD_STDOUT].in_use = 1;
    fds[SYS_FD_STDERR].in_use = 1;
}

static int fd_valid(fd_entry_t *fds, int fd)
{
    return fd >= 0 && fd < MAX_FDS && fds[fd].in_use;
}

static int is_console_fd(int fd)
{
    return fd == SYS_FD_STDIN || fd == SYS_FD_STDOUT || fd == SYS_FD_STDERR;
}

static void sys_exit(isr_frame_t *frame)
{

    kprintf("\n[syscall] task %d exited with code %d\n",
            scheduler_current_task_id(), (int)frame->rdi);
    task_exit();
}

static void sys_write(isr_frame_t *frame)
{
    int fd          = (int)frame->rdi;
    uint64_t buf    = frame->rsi;
    uint64_t len    = frame->rdx;
    fd_entry_t *fds = scheduler_current_fds();

    if (!fd_valid(fds, fd)) {
        frame->rax = (uint64_t)-1;
        return;
    }

    if (!vmm_user_range_ok(vmm_current_space(), buf, len)) {
        frame->rax = (uint64_t)-1;
        return;
    }

    const uint8_t *src = (const uint8_t *)(uintptr_t)buf;

    if (is_console_fd(fd)) {
        tty_write((const char *)src, (size_t)len);
        frame->rax = len;
        return;
    }

    int wrote;
    if (fds[fd].append) {
        wrote = sfs_append(&fds[fd].file, src, (uint32_t)len);
    } else {
        wrote = sfs_write(&fds[fd].file, src, (uint32_t)len);
    }
    if (wrote != 0) {
        frame->rax = (uint64_t)-1;
        return;
    }
    frame->rax = len;
}

static void sys_read(isr_frame_t *frame)
{
    int fd          = (int)frame->rdi;
    uint64_t buf    = frame->rsi;
    uint64_t len    = frame->rdx;
    fd_entry_t *fds = scheduler_current_fds();

    if (!fd_valid(fds, fd)) {
        frame->rax = (uint64_t)-1;
        return;
    }

    if (!vmm_user_range_ok(vmm_current_space(), buf, len)) {
        frame->rax = (uint64_t)-1;
        return;
    }

    uint8_t *dst = (uint8_t *)(uintptr_t)buf;

    if (fd == SYS_FD_STDIN) {

        for (uint64_t i = 0; i < len; i++) {
            dst[i] = (uint8_t)keyboard_getchar();
        }
        frame->rax = len;
        return;
    }

    if (fd == SYS_FD_STDOUT || fd == SYS_FD_STDERR) {
        frame->rax = (uint64_t)-1;
        return;
    }

    fd_entry_t *entry = &fds[fd];
    uint32_t got = sfs_read_at(&entry->file, entry->offset, dst, (uint32_t)len);
    entry->offset += got;
    frame->rax = got;
}

static void sys_open(isr_frame_t *frame)
{
    uint64_t name_ptr = frame->rdi;
    uint64_t flags    = frame->rdx;
    fd_entry_t *fds   = scheduler_current_fds();

    if (!vmm_user_range_ok(vmm_current_space(), name_ptr, SYS_PATH_MAX)) {
        frame->rax = (uint64_t)-1;
        return;
    }

    const char *user_name = (const char *)(uintptr_t)name_ptr;
    char kname[SYS_PATH_MAX];
    uint32_t i = 0;
    for (; i + 1 < SYS_PATH_MAX && user_name[i] != '\0'; i++) {
        kname[i] = user_name[i];
    }
    kname[i] = '\0';

    int slot = -1;
    for (int fd = 3; fd < MAX_FDS; fd++) {
        if (!fds[fd].in_use) {
            slot = fd;
            break;
        }
    }
    if (slot < 0) {
        frame->rax = (uint64_t)-1;
        return;
    }

    if (sfs_open(kname, &fds[slot].file) != 0) {
        if (sfs_create(kname) != 0 || sfs_open(kname, &fds[slot].file) != 0) {
            frame->rax = (uint64_t)-1;
            return;
        }
    }

    fds[slot].in_use = 1;
    fds[slot].is_file = 1;
    fds[slot].offset = 0;
    fds[slot].append = (flags & SYS_OPEN_APPEND) ? 1 : 0;
    frame->rax = (uint64_t)slot;
}

static void sys_close(isr_frame_t *frame)
{
    int fd          = (int)frame->rdi;
    fd_entry_t *fds = scheduler_current_fds();

    if (!fd_valid(fds, fd)) {
        frame->rax = (uint64_t)-1;
        return;
    }

    if (is_console_fd(fd)) {
        frame->rax = 0;
        return;
    }

    fds[fd].in_use = 0;
    frame->rax = 0;
}

static void sys_unlink(isr_frame_t *frame)
{
    uint64_t name_ptr = frame->rdi;

    if (!vmm_user_range_ok(vmm_current_space(), name_ptr, SYS_PATH_MAX)) {
        frame->rax = (uint64_t)-1;
        return;
    }

    const char *user_name = (const char *)(uintptr_t)name_ptr;
    char kname[SYS_PATH_MAX];
    uint32_t i = 0;
    for (; i + 1 < SYS_PATH_MAX && user_name[i] != '\0'; i++) {
        kname[i] = user_name[i];
    }
    kname[i] = '\0';

    frame->rax = (sfs_delete(kname) == 0) ? 0 : (uint64_t)-1;
}

static void sys_sleep(isr_frame_t *frame)
{
    uint64_t ms = frame->rdi;
    if (ms > 0) {
        pit_sleep_ms((uint32_t)ms);
    }
    frame->rax = 0;
}

static void sys_read_nb(isr_frame_t *frame)
{
    int fd          = (int)frame->rdi;
    uint64_t buf    = frame->rsi;
    uint64_t len    = frame->rdx;
    fd_entry_t *fds = scheduler_current_fds();

    if (!fd_valid(fds, fd)) { frame->rax = (uint64_t)-1; return; }
    if (!vmm_user_range_ok(vmm_current_space(), buf, len)) { frame->rax = (uint64_t)-1; return; }

    if (fd == SYS_FD_STDIN) {
        uint8_t *dst = (uint8_t *)(uintptr_t)buf;
        uint64_t got = 0;
        while (got < len && keyboard_available()) {
            dst[got++] = (uint8_t)keyboard_getchar();
        }
        frame->rax = got;
        return;
    }

    sys_read(frame);
}

static void sys_gfx_info(isr_frame_t *frame)
{
    uint64_t ptr = frame->rdi;
    if (!gfx_available() ||
        !vmm_user_range_ok(vmm_current_space(), ptr, sizeof(gfx_info_t))) {
        frame->rax = (uint64_t)-1;
        return;
    }
    gfx_info_t info;
    gfx_get_info(&info);
    *(gfx_info_t *)(uintptr_t)ptr = info;
    frame->rax = 0;
}

static void sys_gfx_blit(isr_frame_t *frame)
{
    uint32_t x   = (uint32_t)frame->rdi;
    uint32_t y   = (uint32_t)frame->rsi;
    uint32_t w   = (uint32_t)frame->rdx;
    uint32_t h   = (uint32_t)frame->rcx;
    uint64_t buf = frame->r8;

    if (!gfx_available() || w == 0 || h == 0) {
        frame->rax = gfx_available() ? 0 : (uint64_t)-1;
        return;
    }
    uint64_t len = (uint64_t)w * (uint64_t)h * 4ULL;
    if (len > 0x40000000ULL ||
        !vmm_user_range_ok(vmm_current_space(), buf, len)) {
        frame->rax = (uint64_t)-1;
        return;
    }

    uint32_t wx, wy, ww, wh;
    if (win_pixel_rect(scheduler_current_task_id(), &wx, &wy, &ww, &wh)) {
        uint64_t x0 = x, y0 = y, x1 = (uint64_t)x + w, y1 = (uint64_t)y + h;
        if (x1 > ww) x1 = ww;
        if (y1 > wh) y1 = wh;
        if (x0 >= x1 || y0 >= y1) { frame->rax = 0; return; }
        const uint32_t *src = (const uint32_t *)(uintptr_t)buf;
        for (uint64_t row = y0; row < y1; row++) {
            gfx_blit(wx + (uint32_t)x0, wy + (uint32_t)row, (uint32_t)(x1 - x0), 1,
                     src + (row - y) * w + (x0 - x));
        }
        frame->rax = 0;
        return;
    }

    int r = gfx_blit(x, y, w, h, (const uint32_t *)(uintptr_t)buf);
    frame->rax = (r == 0) ? 0 : (uint64_t)-1;
}

#define SYS_WIN_TEXT_MAX 1024

static void sys_win_create(isr_frame_t *frame)
{
    uint64_t title_ptr = frame->rdi;
    char title[WIN_TITLE_MAX];
    title[0] = '\0';

    if (title_ptr) {
        if (!vmm_user_range_ok(vmm_current_space(), title_ptr, WIN_TITLE_MAX)) {
            frame->rax = (uint64_t)-1;
            return;
        }
        const char *u = (const char *)(uintptr_t)title_ptr;
        uint32_t i = 0;
        for (; i + 1 < WIN_TITLE_MAX && u[i] != '\0'; i++) title[i] = u[i];
        title[i] = '\0';
    }
    int h = win_create(scheduler_current_task_id(), title, (uint32_t)frame->rsi);
    frame->rax = (uint64_t)(int64_t)h;
}

static void sys_win_put(isr_frame_t *frame)
{
    int h = (int)frame->rdi;
    uint64_t pp = frame->rsi;
    address_space_t sp = vmm_current_space();

    if (!vmm_user_range_ok(sp, pp, sizeof(win_put_t))) { frame->rax = (uint64_t)-1; return; }
    win_put_t p = *(const win_put_t *)(uintptr_t)pp;

    const void *data = 0;
    if (p.flags == WIN_PUT_TEXT || p.flags == WIN_PUT_CELLS) {
        uint64_t bytes;
        if (p.flags == WIN_PUT_TEXT) {
            if (p.len > SYS_WIN_TEXT_MAX) p.len = SYS_WIN_TEXT_MAX;
            bytes = p.len;
        } else {
            if (p.len > SCREEN_MAX_COLS) p.len = SCREEN_MAX_COLS;
            bytes = (uint64_t)p.len * sizeof(cell_t);
        }
        if (bytes) {
            if (!vmm_user_range_ok(sp, p.text, bytes)) { frame->rax = (uint64_t)-1; return; }
            data = (const void *)(uintptr_t)p.text;
        }
    }
    int n = win_put(scheduler_current_task_id(), h, &p, data);
    frame->rax = (uint64_t)(int64_t)n;
}

static void sys_win_flush(isr_frame_t *frame)
{
    int n = win_flush(scheduler_current_task_id(), (int)frame->rdi);
    frame->rax = (uint64_t)(int64_t)n;
}

static void sys_win_tag(isr_frame_t *frame)
{
    int h = (int)frame->rdi;
    uint64_t tp = frame->rsi;
    address_space_t sp = vmm_current_space();

    if (!vmm_user_range_ok(sp, tp, sizeof(win_tag_t))) { frame->rax = (uint64_t)-1; return; }
    win_tag_t t = *(const win_tag_t *)(uintptr_t)tp;

    char value[WIN_TAG_VALUE];
    value[0] = '\0';
    if (t.value && t.vlen) {
        if (t.vlen > WIN_TAG_VALUE - 1) t.vlen = WIN_TAG_VALUE - 1;
        if (!vmm_user_range_ok(sp, t.value, t.vlen)) { frame->rax = (uint64_t)-1; return; }
        const char *u = (const char *)(uintptr_t)t.value;
        for (uint32_t i = 0; i < t.vlen; i++) value[i] = u[i];
        value[t.vlen] = '\0';
    } else {
        t.vlen = 0;
    }
    int r = win_tag(scheduler_current_task_id(), h, &t, value);
    frame->rax = (uint64_t)(int64_t)r;
}

static void sys_win_size(isr_frame_t *frame)
{
    uint64_t op = frame->rsi;
    if (!vmm_user_range_ok(vmm_current_space(), op, sizeof(win_size_t))) { frame->rax = (uint64_t)-1; return; }
    win_size_t sz;
    int r = win_size(scheduler_current_task_id(), (int)frame->rdi, &sz);
    if (r == 0) *(win_size_t *)(uintptr_t)op = sz;
    frame->rax = (uint64_t)(int64_t)r;
}

static void sys_event(isr_frame_t *frame, int block)
{
    uint64_t op = frame->rdi;
    if (!vmm_user_range_ok(vmm_current_space(), op, sizeof(win_event_t))) { frame->rax = (uint64_t)-1; return; }

    int task = scheduler_current_task_id();
    win_event_t ev;
    int r;
    for (;;) {
        r = win_event_next(task, &ev);
        if (r != 0 || !block) break;

        __asm__ volatile ("sti; hlt");
    }
    if (r == 1) *(win_event_t *)(uintptr_t)op = ev;
    frame->rax = (uint64_t)(int64_t)r;
}

static void sys_win_close(isr_frame_t *frame)
{
    int r = win_close(scheduler_current_task_id(), (int)frame->rdi);
    frame->rax = (uint64_t)(int64_t)r;
}

void syscall_handler(isr_frame_t *frame)
{
    switch (frame->rax) {
        case SYS_EXIT:   sys_exit(frame);   break;
        case SYS_WRITE:  sys_write(frame);  break;
        case SYS_READ:   sys_read(frame);   break;
        case SYS_OPEN:   sys_open(frame);   break;
        case SYS_CLOSE:  sys_close(frame);  break;
        case SYS_UNLINK: sys_unlink(frame); break;
        case SYS_SLEEP:   sys_sleep(frame);   break;
        case SYS_READ_NB: sys_read_nb(frame); break;
        case SYS_GFX_INFO: sys_gfx_info(frame); break;
        case SYS_GFX_BLIT: sys_gfx_blit(frame); break;
        case SYS_WIN_CREATE: sys_win_create(frame); break;
        case SYS_WIN_PUT:    sys_win_put(frame);    break;
        case SYS_WIN_FLUSH:  sys_win_flush(frame);  break;
        case SYS_WIN_TAG:    sys_win_tag(frame);    break;
        case SYS_WIN_SIZE:   sys_win_size(frame);   break;
        case SYS_EVENT_WAIT: sys_event(frame, 1);   break;
        case SYS_EVENT_POLL: sys_event(frame, 0);   break;
        case SYS_WIN_CLOSE:  sys_win_close(frame);  break;
        default:

            kprintf("\n[syscall] unknown syscall %d\n", (int)frame->rax);
            frame->rax = (uint64_t)-1;
            break;
    }
}
