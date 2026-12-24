#include "mon.h"
#include "app.h"
#include "clip.h"
#include "scheduler.h"
#include "pmm.h"
#include "heap.h"
#include "net.h"
#include "e1000.h"
#include "kstring.h"
#include "pit.h"

#define MAX_LINES 40
#define LINE_LEN  80

static char lines[MAX_LINES][LINE_LEN];
static uint8_t kind[MAX_LINES];
static int  nlines;
static int  mon_tid = -1;
static volatile int focus_req = 0;
static char note[48];

typedef struct { char *p; int n; } sb_t;
static void sb_s(sb_t *b, const char *s) { while (*s && b->n < LINE_LEN - 1) { b->p[b->n++] = *s++; } b->p[b->n] = 0; }
static void sb_u(sb_t *b, uint32_t v) { char t[12]; app_utoa(t, v); sb_s(b, t); }
static void sb_pad(sb_t *b, int width) { while (b->n < width && b->n < LINE_LEN - 1) b->p[b->n++] = ' '; b->p[b->n] = 0; }

static sb_t add(int k)
{
    sb_t b = { lines[nlines < MAX_LINES ? nlines : MAX_LINES - 1], 0 };
    if (nlines < MAX_LINES) { kind[nlines] = (uint8_t)k; nlines++; }
    b.p[0] = 0;
    return b;
}

static void bar(sb_t *b, uint32_t pct)
{
    sb_s(b, "[");
    for (uint32_t i = 0; i < 20; i++) sb_s(b, (i * 5 < pct) ? "#" : "-");
    sb_s(b, "] ");
    sb_u(b, pct); sb_s(b, "%");
}

static void build(void)
{
    nlines = 0;
    sb_t b;

    uint64_t s = pit_get_millis() / 1000;
    b = add(2);
    sb_s(&b, "uptime  "); sb_u(&b, (uint32_t)(s / 3600)); sb_s(&b, "h ");
    sb_u(&b, (uint32_t)((s / 60) % 60)); sb_s(&b, "m "); sb_u(&b, (uint32_t)(s % 60)); sb_s(&b, "s");

    b = add(1); sb_s(&b, "memory");
    uint64_t total = pmm_total_frames(), used = pmm_used_frames();
    uint32_t pct = total ? (uint32_t)(used * 100 / total) : 0;
    b = add(2); sb_s(&b, "phys    "); bar(&b, pct);
    b = add(2); sb_s(&b, "        "); sb_u(&b, (uint32_t)(used * PMM_FRAME_SIZE / 1024));
    sb_s(&b, " KB used of "); sb_u(&b, (uint32_t)(total * PMM_FRAME_SIZE / 1024)); sb_s(&b, " KB");
    b = add(2); sb_s(&b, "heap    "); sb_u(&b, (uint32_t)(heap_used_bytes() / 1024)); sb_s(&b, " KB used, ");
    sb_u(&b, (uint32_t)(heap_free_bytes() / 1024)); sb_s(&b, " KB free");

    b = add(1); sb_s(&b, "network");
    b = add(2);
    if (e1000_present()) {
        sb_s(&b, "ip      "); sb_s(&b, net_ip_string());
        sb_s(&b, e1000_link_up() ? "   link up" : "   link down");
    } else {
        sb_s(&b, "no network card");
    }

    b = add(1); sb_s(&b, "tasks");
    b = add(0); sb_s(&b, "  id  state    name");
    int count = scheduler_task_count();
    for (int i = 0; i < count; i++) {
        task_info_t t;
        if (scheduler_get_task(i, &t) != 0 || kstreq(t.state, "UNUSED")) continue;
        b = add(2);
        sb_s(&b, "  "); sb_u(&b, (uint32_t)t.id); sb_pad(&b, 6);
        sb_s(&b, t.state); sb_pad(&b, 15);
        sb_s(&b, t.name);
    }
}

static void draw(app_t *a)
{
    app_tags_clear(a);
    app_clear(a);
    app_fill(a, 0, 0, a->cols, 1, APP_BAR_FG, APP_BAR_BG, 0);
    app_text(a, 0, 1, "monitor", APP_BAR_FG, APP_BAR_BG, STYLE_BOLD);
    app_text(a, 0, 10, "click a row to copy it", APP_BAR_FG, APP_BAR_BG, 0);

    int room = a->rows - 2;
    for (int i = 0; i < nlines && i < room; i++) {
        int row = 1 + i;
        if (kind[i] == 1) app_text(a, row, 1, lines[i], APP_ACCENT, APP_BG, STYLE_BOLD);
        else if (kind[i] == 0) app_text(a, row, 1, lines[i], APP_DIM, APP_BG, 0);
        else {
            int n = (int)kstrlen(lines[i]);
            app_textn(a, row, 1, lines[i], n, APP_FG, APP_BG, 0);
            app_tag(a, row, 1, n, (uint32_t)(i + 1));
        }
    }
    if (note[0]) app_text(a, a->rows - 1, 1, note, APP_OK, APP_BG, 0);
    app_flush(a);
}

static void copy_row(int i)
{

    char out[LINE_LEN];
    const char *s = lines[i];
    while (*s == ' ') s++;
    int n = 0;
    while (*s && n < LINE_LEN - 1) out[n++] = *s++;
    while (n > 0 && out[n - 1] == ' ') n--;
    clip_set(out, (uint32_t)n);
    kstrcopy(note, "copied", sizeof note);
}

void mon_task(void)
{
    app_t a;
    int me = scheduler_current_task_id();
    if (app_open(&a, me, "mon") != 0) { mon_tid = -1; task_exit(); return; }

    note[0] = 0;
    build(); draw(&a);
    for (;;) {
        win_event_t e;
        int r = app_wait(&a, &e, 500);
        if (r < 0) break;
        while (r > 0) {
            if (e.type == WIN_EV_CLOSE) goto out;
            if (app_is_left_press(&e) && e.tag_type == WIN_TAG_CUSTOM && e.tag >= 1 && e.tag <= (uint32_t)nlines)
                copy_row((int)e.tag - 1);
            r = app_wait(&a, &e, 0);
        }
        if (focus_req) { focus_req = 0; app_focus(&a); }
        build();
        draw(&a);
    }
out:
    app_close(&a);
    mon_tid = -1;
    task_exit();
}

void mon_open(void)
{
    if (app_task_alive(mon_tid, "mon")) { focus_req = 1; return; }
    mon_tid = task_create(mon_task, "mon");
}
