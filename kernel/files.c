#include "files.h"
#include "app.h"
#include "edit.h"
#include "shell.h"
#include "sfs.h"
#include "scheduler.h"
#include "kstring.h"
#include "input.h"
#include "pit.h"

#define FILES_MAX 64
#define NAME_COL  2
#define SIZE_COL  30
#define RUN_COL   32
#define RM_COL    38

enum { B_NEW = 1, B_REFRESH = 2 };
#define ID_OPEN 100
#define ID_RM   1000
#define ID_RUN  2000

static sfs_info_t list[FILES_MAX];
static int  nfiles = -1;
static int  first = 0;
static int  armed = -1;
static char armed_name[SFS_NAME_MAX];
static char note[64];
static uint32_t note_fg;
static int  files_tid = -1;
static volatile int focus_req = 0;

static void say(const char *s, uint32_t fg)
{
    int i = 0;
    for (; s[i] && i < (int)sizeof note - 1; i++) note[i] = s[i];
    note[i] = 0; note_fg = fg;
}

static int reload(void)
{
    static sfs_info_t fresh[FILES_MAX];
    int n = sfs_list_into(fresh, FILES_MAX);
    int changed = (n != nfiles);
    for (int i = 0; !changed && i < n; i++)
        if (fresh[i].size != list[i].size || !kstreq(fresh[i].name, list[i].name)) changed = 1;
    if (changed) {
        nfiles = n;
        for (int i = 0; i < n; i++) list[i] = fresh[i];
        if (armed >= 0 && (armed >= n || !kstreq(list[armed].name, armed_name))) armed = -1;
        if (first > n - 1) first = n > 0 ? n - 1 : 0;
    }
    return changed;
}

static void draw(app_t *a)
{
    app_tags_clear(a);
    app_clear(a);

    app_fill(a, 0, 0, a->cols, 1, APP_BAR_FG, APP_BAR_BG, 0);
    int c = 1;
    c += app_text(a, 0, c, "files", APP_BAR_FG, APP_BAR_BG, STYLE_BOLD);
    if (nfiles >= 0) {
        char t[12]; int n = app_utoa(t, (uint32_t)nfiles);
        c += 2;
        app_textn(a, 0, c, t, n, APP_BAR_FG, APP_BAR_BG, 0);
        app_text(a, 0, c + n, nfiles == 1 ? " file" : " files", APP_BAR_FG, APP_BAR_BG, 0);
    }

    int body = a->rows - 3;
    if (body < 1) body = 1;
    app_text(a, 1, NAME_COL, "name", APP_DIM, APP_BG, 0);
    app_text(a, 1, SIZE_COL - 4, "bytes", APP_DIM, APP_BG, 0);

    if (nfiles < 0) app_text(a, 2, NAME_COL, "no filesystem mounted", APP_ERR, APP_BG, 0);
    else if (nfiles == 0) app_text(a, 2, NAME_COL, "(no files yet: click New to write one)", APP_DIM, APP_BG, 0);

    for (int r = 0; r < body && first + r < nfiles; r++) {
        int i = first + r, row = 2 + r;
        int nl = (int)kstrlen(list[i].name);
        app_textn(a, row, NAME_COL, list[i].name, nl, APP_ACCENT, APP_BG, 0);
        app_tag(a, row, NAME_COL, nl, (uint32_t)(ID_OPEN + i));

        char t[12]; int n = app_utoa(t, list[i].size);
        app_textn(a, row, SIZE_COL - n + 1, t, n, APP_FG, APP_BG, 0);

        app_text(a, row, RUN_COL, "[run]", APP_DIM, APP_BG, 0);
        app_tag(a, row, RUN_COL, 5, (uint32_t)(ID_RUN + i));

        if (armed == i) {
            app_text(a, row, RM_COL, "[delete?]", APP_ERR, APP_BG, STYLE_BOLD);
            app_tag(a, row, RM_COL, 9, (uint32_t)(ID_RM + i));
        } else {
            app_text(a, row, RM_COL, "[rm]", APP_DIM, APP_BG, 0);
            app_tag(a, row, RM_COL, 4, (uint32_t)(ID_RM + i));
        }
    }
    if (nfiles > first + body) app_text(a, a->rows - 2, NAME_COL, "... scroll for more", APP_DIM, APP_BG, 0);

    int br = a->rows - 1, x = 0;
    x += app_button(a, br, x, "New", B_NEW) + 1;
    x += app_button(a, br, x, "Refresh", B_REFRESH) + 2;
    if (note[0]) app_text(a, br, x, note, note_fg, APP_BG, 0);
    app_flush(a);
}

static void on_click(uint32_t id)
{
    if (id == B_NEW) { edit_open(0); armed = -1; return; }
    if (id == B_REFRESH) { nfiles = -2; reload(); say("refreshed", APP_DIM); armed = -1; return; }
    if (id >= ID_RUN && id < ID_RUN + FILES_MAX) {
        int i = (int)(id - ID_RUN);
        if (i >= nfiles) return;
        armed = -1;
        int r = shell_run_program(list[i].name);
        if (r == 0) say("started", APP_OK);
        else if (r == -1) say("another program is still running", APP_WARN);
        else if (r == -2) say("not a program (see the console)", APP_ERR);
        else say("no free task slot", APP_ERR);
        return;
    }
    if (id >= ID_RM && id < ID_RM + FILES_MAX) {
        int i = (int)(id - ID_RM);
        if (i >= nfiles) return;
        if (armed != i) { armed = i; kstrcopy(armed_name, list[i].name, sizeof armed_name); say("click again to delete", APP_WARN); return; }
        if (sfs_delete(list[i].name) == 0) say("deleted", APP_OK); else say("could not delete", APP_ERR);
        armed = -1;
        nfiles = -2; reload();
        return;
    }
    if (id >= ID_OPEN && id < ID_OPEN + FILES_MAX) {
        int i = (int)(id - ID_OPEN);
        if (i >= nfiles) return;
        edit_open(list[i].name);
        armed = -1;
        say("sent to the editor", APP_DIM);
    }
}

void files_task(void)
{
    app_t a;
    int me = scheduler_current_task_id();
    if (app_open(&a, me, "files") != 0) { files_tid = -1; task_exit(); return; }

    nfiles = -2; note[0] = 0; first = 0; armed = -1;
    reload();
    draw(&a);
    uint64_t next_scan = pit_get_millis() + 1000;

    for (;;) {
        win_event_t e;
        int r = app_wait(&a, &e, 200);
        if (r < 0) break;
        int redraw = 0;
        while (r > 0) {
            if (e.type == WIN_EV_CLOSE) goto out;
            if (e.type == WIN_EV_RESIZE || e.type == WIN_EV_FOCUS) redraw = 1;
            if (e.type == WIN_EV_MOUSE) {
                if (e.kind == MOUSE_EV_WHEEL) {
                    first += e.wheel * 2;
                    if (first > nfiles - 1) first = nfiles - 1;
                    if (first < 0) first = 0;
                    redraw = 1;
                } else if (app_is_left_press(&e)) {
                    if (e.tag_type == WIN_TAG_CUSTOM && e.tag) on_click(e.tag);
                    else if (armed >= 0) { armed = -1; note[0] = 0; }
                    redraw = 1;
                }
            }
            r = app_wait(&a, &e, 0);
        }
        if (focus_req) { focus_req = 0; app_focus(&a); }
        if (pit_get_millis() >= next_scan) {
            next_scan = pit_get_millis() + 1000;
            if (reload()) redraw = 1;
        }
        if (redraw) draw(&a);
    }
out:
    app_close(&a);
    files_tid = -1;
    task_exit();
}

void files_open(void)
{
    if (app_task_alive(files_tid, "files")) { focus_req = 1; return; }
    files_tid = task_create(files_task, "files");
}
