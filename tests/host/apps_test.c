#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "app.h"
#include "edit.h"
#include "files.h"
#include "mon.h"
#include "term.h"
#include "shell.h"
#include "win.h"
#include "wm.h"
#include "screen.h"
#include "glyph.h"
#include "gfx.h"
#include "cursor.h"
#include "keyboard.h"
#include "mouse.h"
#include "tty.h"
#include "sfs.h"
#include "scheduler.h"
#include "target.h"
#include "clip.h"
#include "pmm.h"
#include "heap.h"
#include "net.h"
#include "e1000.h"
#include "pit.h"

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

#define FW 645
#define FH 405
static uint32_t fb[FW * FH];
int  gfx_available(void) { return 1; }
void gfx_get_info(gfx_info_t *o) { memset(o, 0, sizeof *o); o->width = FW; o->height = FH; o->bpp = 32; }
uint32_t gfx_rgb_to_raw(uint32_t rgb) { return rgb; }
void gfx_fillrect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t rgb)
{
    for (uint32_t j = y; j < y + h && j < FH; j++) for (uint32_t i = x; i < x + w && i < FW; i++) fb[j * FW + i] = rgb;
}
void gfx_draw_glyph8x16(uint32_t x, uint32_t y, const uint8_t rows[16], uint32_t fg, uint32_t bg)
{
    for (int r = 0; r < 16; r++)
        for (int c = 0; c < 8; c++)
            fb[(y + r) * FW + x + c] = (rows[r] & (0x80 >> c)) ? fg : bg;
}
void *kmalloc(size_t n) { return malloc(n); }
void  kfree(void *p) { free(p); }
void tty_set_deferred(int on) { (void)on; }
void keyboard_set_grab(int on) { (void)on; }
void cursor_set_shape(cursor_shape_t s) { (void)s; }

static key_event_t   kq[512]; static int kq_h = 0, kq_t = 0;
static mouse_event_t mq[512]; static int mq_h = 0, mq_t = 0;
int keyboard_poll_event(key_event_t *o) { if (kq_t == kq_h) return 0; *o = kq[kq_t++ & 511]; return 1; }
int mouse_poll_event(mouse_event_t *o)  { if (mq_t == mq_h) return 0; *o = mq[mq_t++ & 511]; return 1; }

static void key(uint16_t k, uint8_t mods)
{
    key_event_t e; memset(&e, 0, sizeof e);
    e.key = k; e.mods = mods; e.pressed = 1;
    if (!mods && ((k >= 0x20 && k < 0x7F) || k == '\n' || k == '\b' || k == '\t')) e.text = (char)k;
    kq[kq_h++ & 511] = e;
}
static void type(const char *s) { for (; *s; s++) key((uint8_t)*s, 0); }
static void mouse(int type, int col, int row, uint8_t buttons, uint8_t changed)
{
    mouse_event_t e; memset(&e, 0, sizeof e);
    e.type = (uint8_t)type; e.x = (int16_t)(col * 8 + 3); e.y = (int16_t)(row * 16 + 5);
    e.buttons = buttons; e.changed = changed;
    mq[mq_h++ & 511] = e;
}
static void click(int col, int row)
{
    mouse(MOUSE_EV_MOVE, col, row, 0, 0);
    mouse(MOUSE_EV_BUTTON, col, row, MOUSE_BTN_LEFT, MOUSE_BTN_LEFT);
    mouse(MOUSE_EV_BUTTON, col, row, 0, MOUSE_BTN_LEFT);
}

static int find_text(const char *s, int *row, int *col)
{
    int n = (int)strlen(s);
    for (int r = 0; r < (int)screen_rows(); r++)
        for (int c = 0; c + n <= (int)screen_cols(); c++) {
            int ok = 1;
            for (int i = 0; i < n && ok; i++) ok = screen_get((uint32_t)r, (uint32_t)(c + i)).cp == (uint32_t)(unsigned char)s[i];
            if (ok) { if (row) *row = r; if (col) *col = c; return 1; }
        }
    return 0;
}
static int has(const char *s) { return find_text(s, 0, 0); }

static int find_on_row_of(const char *anchor, const char *s, int *col)
{
    int r;
    if (!find_text(anchor, &r, 0)) return 0;
    int n = (int)strlen(s);
    for (int c = 0; c + n <= (int)screen_cols(); c++) {
        int ok = 1;
        for (int i = 0; i < n && ok; i++) ok = screen_get((uint32_t)r, (uint32_t)(c + i)).cp == (uint32_t)(unsigned char)s[i];
        if (ok) { if (col) *col = c; return r + 1; }
    }
    return 0;
}
static void click_text(const char *s)
{
    int r, c;
    if (!find_text(s, &r, &c)) { checks++; failures++; printf("  FAIL: nothing on screen reads \"%s\" to click\n", s); return; }
    click(c + 1, r);
}

typedef struct { char name[SFS_NAME_MAX]; char *data; uint32_t size; int used; } ffile_t;
static ffile_t store[16];
static void store_reset(void) { for (int i = 0; i < 16; i++) { free(store[i].data); memset(&store[i], 0, sizeof store[i]); } }
static void store_put(const char *name, const char *text)
{
    for (int i = 0; i < 16; i++) if (!store[i].used) {
        store[i].used = 1; strcpy(store[i].name, name);
        store[i].size = (uint32_t)strlen(text); store[i].data = malloc(store[i].size + 1); memcpy(store[i].data, text, store[i].size + 1);
        return;
    }
}
static ffile_t *store_find(const char *name) { for (int i = 0; i < 16; i++) if (store[i].used && !strcmp(store[i].name, name)) return &store[i]; return 0; }
static int store_is(const char *name, const char *text)
{
    ffile_t *f = store_find(name);
    return f && f->size == strlen(text) && memcmp(f->data ? f->data : "", text, f->size) == 0;
}
int sfs_open(const char *name, sfs_file_t *out)
{
    ffile_t *f = store_find(name);
    if (!f) return -1;
    out->start_block = (uint32_t)(f - store) + 1; out->size = f->size;
    return 0;
}
int sfs_create(const char *name) { if (store_find(name)) return -1; store_put(name, ""); return 0; }
uint32_t sfs_read(sfs_file_t *file, void *buf, uint32_t len)
{
    ffile_t *f = &store[file->start_block - 1];
    uint32_t n = len < f->size ? len : f->size;
    memcpy(buf, f->data, n);
    return n;
}
int sfs_write(sfs_file_t *file, const void *buf, uint32_t len)
{
    ffile_t *f = &store[file->start_block - 1];
    free(f->data);
    f->data = malloc(len + 1); memcpy(f->data, buf, len); f->data[len] = 0; f->size = len; file->size = len;
    return 0;
}
int sfs_delete(const char *name)
{
    ffile_t *f = store_find(name);
    if (!f) return -1;
    free(f->data); memset(f, 0, sizeof *f);
    return 0;
}
int sfs_list_into(sfs_info_t *out, int max)
{
    int n = 0;
    for (int i = 0; i < 16 && n < max; i++) if (store[i].used) { strcpy(out[n].name, store[i].name); out[n].size = store[i].size; n++; }
    return n;
}

typedef struct { void (*entry)(void); const char *name; int alive; } ftask_t;
static ftask_t tasks[12]; static int ntasks = 0, cur_task = 0;
static char last_created[16];
int task_create(void (*entry)(void), const char *name)
{
    for (int i = 0; i < ntasks; i++) if (!tasks[i].alive) { tasks[i] = (ftask_t){ entry, name, 1 }; snprintf(last_created, sizeof last_created, "%s", name); return i; }
    tasks[ntasks] = (ftask_t){ entry, name, 1 };
    snprintf(last_created, sizeof last_created, "%s", name);
    return ntasks++;
}
void task_exit(void) { tasks[cur_task].alive = 0; }
int scheduler_current_task_id(void) { return cur_task; }
int scheduler_task_count(void) { return ntasks; }
int scheduler_get_task(int i, task_info_t *o)
{
    if (i < 0 || i >= ntasks) return -1;
    o->id = i; snprintf(o->name, sizeof o->name, "%s", tasks[i].name);
    o->state = tasks[i].alive ? (i == cur_task ? "RUNNING" : "READY") : "UNUSED";
    return 0;
}
static int created(const char *name) { for (int i = 0; i < ntasks; i++) if (tasks[i].alive && !strcmp(tasks[i].name, name)) return 1; return 0; }

uint64_t pmm_total_frames(void) { return 1000; }
uint64_t pmm_free_frames(void) { return 600; }
uint64_t pmm_used_frames(void) { return 400; }
size_t heap_used_bytes(void) { return 8192; }
size_t heap_free_bytes(void) { return 1048576; }
const char *net_ip_string(void) { return "10.0.2.15"; }
int e1000_present(void) { return 1; }
int e1000_link_up(void) { return 1; }

static int (*sink_fn)(char) = 0;
void tty_set_sink(int (*fn)(char c)) { sink_fn = fn; }
static char ran[8][64]; static int nran = 0;
static void out(const char *s) { for (; *s; s++) { if (!sink_fn || !sink_fn(*s)) {   } } }
void shell_exec(char *line)
{
    if (nran < 8) snprintf(ran[nran++], 64, "%s", line);
    if (!strncmp(line, "ls", 2)) out("  note.txt (5 bytes)\n");
    else if (!strncmp(line, "ping", 4)) out("reply from 10.0.2.2\n");
}
static char run_req[32];
int shell_run_program(const char *f) { snprintf(run_req, sizeof run_req, "%s", f); return 0; }
static int fake_exists(const char *n) { return !strcmp(n, "note.txt"); }

typedef struct { int (*ready)(void); void (*act)(void); } step_t;
static const step_t *steps = 0; static int nsteps = 0, cur_step = 0, closed_sent = 0;
static uint64_t fake_ms = 0; static long spins = 0;

uint64_t pit_get_millis(void)
{
    fake_ms += 1000;
    if (!steps) return fake_ms;
    if (++spins > 200000) { for (int r = 0; r < (int)screen_rows(); r++) { char l[100]; for (int c = 0; c < (int)screen_cols(); c++) { uint32_t cp = screen_get((uint32_t)r, (uint32_t)c).cp; l[c] = cp >= 32 && cp < 127 ? (char)cp : '.'; } l[screen_cols()] = 0; printf("  |%s\n", l); } printf("  FAIL: scenario stuck at step %d\n", cur_step); failures++; exit(1); }
    if (kq_t != kq_h || mq_t != mq_h) return fake_ms;
    if (cur_step < nsteps) {
        if (!steps[cur_step].ready || steps[cur_step].ready()) {
            int s = cur_step++;
            if (steps[s].act) steps[s].act();
        }
    } else if (!closed_sent) {
        closed_sent = 1;
        key('w', MOD_ALT);
    }
    return fake_ms;
}

static void run(const char *task_name, const step_t *s, int n)
{
    steps = s; nsteps = n; cur_step = 0; closed_sent = 0; spins = 0;
    for (int i = 0; i < ntasks; i++)
        if (tasks[i].alive && !strcmp(tasks[i].name, task_name)) {
            cur_task = i;
            tasks[i].entry();
            break;
        }
    steps = 0;
    cur_task = 0;
    CHECK(win_count() == 0);
}

static int s_untitled_note(void) { return has("note.txt"); }
static void s_type_hi(void) { type("hi"); }
static int s_dirty(void) { return has("note.txt *"); }
static void s_more_and_save(void) { key('\n', 0); type("there"); key('s', MOD_CTRL); }
static int s_saved_1(void) { return store_is("note.txt", "hi\nthere") && has("saved"); }
static void s_click_in_text(void)
{
    int r, c;
    CHECK(has("saved") && !has("note.txt *"));
    CHECK(find_text("hi", &r, &c));
    click(c + 1, r);
}
static int s_cursor_moved(void) { return has("Ln 1") && has("Col 2"); }
static void s_type_x(void) { type("X"); }
static int s_typed_x(void) { return has("hXi"); }
static void s_click_save(void) { CHECK(has("note.txt *")); click_text("Save"); }
static int s_saved_2(void) { return store_is("note.txt", "hXi\nthere") && has("saved") && !has("note.txt *"); }

static const step_t editor_write[] = {
    { s_untitled_note, s_type_hi },
    { s_dirty,         s_more_and_save },
    { s_saved_1,       s_click_in_text },
    { s_cursor_moved,  s_type_x },
    { s_typed_x,       s_click_save },
    { s_saved_2,       0 },
};

static int s_shows_saved_text(void) { return has("hXi") && has("there") && has("note.txt") && !has("note.txt *"); }
static void s_make_dirty(void) { type("Z"); }
static int s_is_dirty(void) { return has("note.txt *"); }
static void s_ask_open_other(void) { edit_open("other.txt"); }
static int s_asks(void) { return has("Unsaved changes"); }
static void s_discard(void) { click_text("Discard"); }
static int s_other_open(void) { return has("other.txt") && !has("Unsaved changes"); }

static const step_t editor_reopen[] = {
    { s_shows_saved_text, s_make_dirty },
    { s_is_dirty,         s_ask_open_other },
    { s_asks,             s_discard },
    { s_other_open,       0 },
};

static int s_untitled(void) { return has("[untitled]"); }
static void s_type_abc(void) { type("abc"); }
static int s_has_abc(void) { return has("abc") && has("[untitled] *"); }
static void s_click_saveas(void) { click_text("Save as"); }
static int s_prompt(void) { return has("Save as: "); }
static void s_type_bad(void) { type("n2.txt"); key('\b', 0); key('\b', 0); key('\b', 0); key('\b', 0); key('\b', 0); key('\b', 0); type("bad name"); }
static int s_prompt_has_bad(void) { return has("badname"); }
static void s_cancel(void) { click_text("Cancel"); }
static int s_back_to_normal(void) { return has("Close") && !has("Save as: "); }
static void s_saveas_again(void) { click_text("Save as"); }
static void s_type_n2(void) { type("n2.txt"); click_text("OK"); }
static int s_n2_saved(void) { return store_is("n2.txt", "abc") && has("n2.txt") && !has("Save as: "); }

static const step_t editor_saveas[] = {
    { s_untitled,         s_type_abc },
    { s_has_abc,          s_click_saveas },
    { s_prompt,           s_type_bad },
    { s_prompt_has_bad,   s_cancel },
    { s_back_to_normal,   s_saveas_again },
    { s_prompt,           s_type_n2 },
    { s_n2_saved,         0 },
};

static int s_files_listed(void) { return has("a.txt") && has("b.txt") && has("prog") && has("3 files"); }
static void s_open_b(void) { last_created[0] = 0; click_text("b.txt"); }
static int s_edit_started(void) { return created("edit"); }
static void s_rm_a(void)
{
    int c;
    CHECK(find_on_row_of("a.txt", "[rm]", &c));
    int r; find_text("a.txt", &r, 0);
    click(c + 1, r);
}
static int s_armed(void) { return has("[delete?]"); }
static void s_rm_again(void) { click_text("[delete?]"); }
static int s_a_gone(void) { return !has("a.txt") && has("2 files") && !store_find("a.txt"); }
static void s_run_prog(void)
{
    int c, r; find_text("prog", &r, 0);
    CHECK(find_on_row_of("prog", "[run]", &c));
    click(c + 1, r);
}
static int s_started(void) { return strcmp(run_req, "prog") == 0 && has("started"); }

static const step_t files_steps[] = {
    { s_files_listed, s_open_b },
    { s_edit_started, s_rm_a },
    { s_armed,        s_rm_again },
    { s_a_gone,       s_run_prog },
    { s_started,      0 },
};

static int s_mon_up(void) { return has("uptime") && has("memory") && has("10.0.2.15") && has("tasks"); }
static void s_copy_ip(void) { click_text("10.0.2.15"); }
static int s_copied(void) { char b[64]; uint32_t n = clip_get(b, sizeof b - 1); b[n] = 0; return strstr(b, "10.0.2.15") != 0 && has("copied"); }

static const step_t mon_steps[] = {
    { s_mon_up, s_copy_ip },
    { s_copied, 0 },
};

static int s_prompt_up(void) { return has("Shell> ") && has("Kairox shell"); }
static void s_type_ls(void) { type("ls"); key('\n', 0); }
static int s_ls_out(void) { return has("note.txt (5 bytes)"); }
static void s_click_name(void) { nran = 0; click_text("note.txt"); }
static int s_ran_edit(void) { return nran >= 1 && strcmp(ran[nran - 1], "edit note.txt") == 0; }
static void s_ping_line(void) { type("ping 10.0.2.2"); key('\n', 0); }
static int s_ping_out(void) { return has("reply from 10.0.2.2"); }
static void s_click_ip(void) { nran = 0; click(0, 0);   int r, c; if (find_text("from 10.0.2.2", &r, &c)) click(c + 6, r); }
static int s_ran_ping(void) { return nran >= 1 && strcmp(ran[nran - 1], "ping 10.0.2.2") == 0; }
static void s_clear(void) { type("evtest"); key('\n', 0); }
static int s_refused(void) { return has("needs the whole console"); }

static const step_t term_steps[] = {
    { s_prompt_up, s_type_ls },
    { s_ls_out,    s_click_name },
    { s_ran_edit,  s_ping_line },
    { s_ping_out,  s_click_ip },
    { s_ran_ping,  s_clear },
    { s_refused,   0 },
};

int main(void)
{
    CHECK(screen_init());
    actions_init();
    target_set_exists(fake_exists);
    screen_clear(cell_make(' ', 0xAAAAAA, 0, 0));
    screen_present();

    printf("editor: write, save, click to place the cursor, save from the bar\n");
    store_reset();
    edit_open("note.txt");
    CHECK(created("edit") && strcmp(last_created, "edit") == 0);
    run("edit", editor_write, (int)(sizeof editor_write / sizeof editor_write[0]));
    CHECK(store_is("note.txt", "hXi\nthere"));

    printf("editor: reopen the saved file, ask before replacing unsaved work\n");
    edit_open("note.txt");
    run("edit", editor_reopen, (int)(sizeof editor_reopen / sizeof editor_reopen[0]));
    CHECK(store_is("note.txt", "hXi\nthere"));

    printf("editor: Save as from the mouse, name rules, cancel\n");
    edit_open(0);
    run("edit", editor_saveas, (int)(sizeof editor_saveas / sizeof editor_saveas[0]));

    printf("editor: names SFS cannot hold are ignored\n");
    {
        int before = 0; for (int i = 0; i < ntasks; i++) before += tasks[i].alive;
        edit_open("no/slash");
        edit_open("has space");
        int after = 0; for (int i = 0; i < ntasks; i++) after += tasks[i].alive;
        CHECK(before == after);
    }

    printf("file manager: open, delete with a second click, run\n");
    store_reset();
    store_put("a.txt", "aaa"); store_put("b.txt", "bbbbb"); store_put("prog", "\x90");
    files_open();
    CHECK(created("files"));
    run("files", files_steps, (int)(sizeof files_steps / sizeof files_steps[0]));
    CHECK(!store_find("a.txt") && store_find("b.txt"));

    printf("monitor: rows copy to the clipboard\n");
    mon_open();
    CHECK(created("mon"));
    run("mon", mon_steps, (int)(sizeof mon_steps / sizeof mon_steps[0]));

    printf("terminal: output is tagged, clicking a file opens it, console-only commands refuse\n");
    term_open();
    CHECK(created("term"));
    run("term", term_steps, (int)(sizeof term_steps / sizeof term_steps[0]));
    CHECK(sink_fn == 0);

    printf("\napps_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
