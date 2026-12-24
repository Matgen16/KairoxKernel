#include "term.h"
#include "app.h"
#include "shell.h"
#include "target.h"
#include "clip.h"
#include "tty.h"
#include "kstring.h"
#include "scheduler.h"
#include "input.h"

#define PROMPT      "Shell> "
#define INPUT_MAX   128
#define HISTORY     8
#define LTAGS       3

typedef struct { uint8_t col, len, type; char value[WIN_TAG_VALUE]; } ltag_t;
typedef struct { uint32_t id; int n; ltag_t tag[LTAGS]; } lline_t;

static tscroll_t sc;
static lline_t   lt[TS_LINES];
static uint32_t  scanned;
static char      inp[INPUT_MAX];
static int       ilen;
static char      hist[HISTORY][INPUT_MAX];
static int       nhist, hpos;
static int       back;
static int       term_tid = -1;
static volatile int focus_req = 0;
static app_t     *the_app;
static int       in_draw;

static int in_exec = 0;
static void draw_all(app_t *a);

static int sink(char c)
{
    if (term_tid < 0 || scheduler_current_task_id() != term_tid || in_draw) return 0;
    ts_putc(&sc, c);

    if (c == '\n' && in_exec && the_app) draw_all(the_app);
    return 1;
}

static int tag_type_for(int tgt)
{
    switch (tgt) {
    case TGT_PATH: case TGT_DIR: case TGT_URL: case TGT_FILELINE: return tgt;
    default: return 0;
    }
}

static void scan_line(const char *text, lline_t *out)
{
    uint32_t cps[TS_COLS];
    int n = 0;
    while (text[n] && n < TS_COLS) { cps[n] = (unsigned char)text[n]; n++; }
    out->n = 0;
    int col = 0;
    while (col < n && out->n < LTAGS) {
        if (cps[col] == ' ') { col++; continue; }
        target_t t;
        if (!target_detect(cps, n, col, &t) || t.len <= 0) { col++; continue; }
        int end = t.col + t.len;
        if (end <= col) end = col + 1;
        int type = tag_type_for(t.type);
        char value[WIN_TAG_VALUE];
        int ok = 0;
        if (type) {
            int v = 0;
            while (t.value[v] && v < WIN_TAG_VALUE - 1) { value[v] = t.value[v]; v++; }
            value[v] = 0;
            ok = v == (int)kstrlen(t.value);
        } else if (t.type == TGT_IP) {
            const char *pre = "ping ";
            int v = 0;
            for (; pre[v]; v++) value[v] = pre[v];
            for (int k = 0; t.value[k] && v < WIN_TAG_VALUE - 1; k++) value[v++] = t.value[k];
            value[v] = 0;
            type = WIN_TAG_COMMAND; ok = 1;
        }
        if (ok && t.col < 256 && t.len < 256) {
            ltag_t *g = &out->tag[out->n++];
            g->col = (uint8_t)t.col; g->len = (uint8_t)t.len; g->type = (uint8_t)type;
            kstrcopy(g->value, value, sizeof g->value);
        }
        col = end;
    }
}

static void scan_new(void)
{
    for (int bk = 1; bk < sc.count; bk++) {
        uint32_t id = sc.newlines - (uint32_t)bk;
        if (id < scanned) break;
        lline_t *l = &lt[id % TS_LINES];
        l->id = id + 1;
        scan_line(ts_line(&sc, bk), l);
    }
    scanned = sc.newlines;
}

static void put_tags(app_t *a, int row, int bk)
{
    uint32_t id = sc.newlines - (uint32_t)bk;
    lline_t *l = &lt[id % TS_LINES];
    if (l->id != id + 1) return;
    for (int i = 0; i < l->n; i++) {
        ltag_t *g = &l->tag[i];
        if (g->col >= a->cols) continue;
        win_tag_t t = { row, g->col, g->len, g->type, (id % 1000) * LTAGS + (uint32_t)i + 1, 0, kstrlen(g->value), 0, 0 };
        if (g->col + (int)t.len > a->cols) t.len = (uint32_t)(a->cols - g->col);
        win_tag(a->task, a->win, &t, g->value);
    }
}

static void draw_input(app_t *a)
{
    int row = a->rows - 1;
    app_fill(a, row, 0, a->cols, 1, APP_FG, APP_BG, 0);
    int x = app_text(a, row, 0, PROMPT, APP_OK, APP_BG, STYLE_BOLD);
    int room = a->cols - x - 1;
    int start = ilen > room ? ilen - room : 0;
    int n = ilen - start;
    app_textn(a, row, x, inp + start, n, APP_FG, APP_BG, 0);
    app_text(a, row, x + n, " ", APP_FG, APP_BG, STYLE_REVERSE);
    app_flush(a);
}

static void draw_all(app_t *a)
{
    in_draw = 1;
    scan_new();
    app_tags_clear(a);
    app_clear(a);
    int text_rows = a->rows - 1;
    int max_back = sc.count - 2;
    if (back > max_back) back = max_back;
    if (back < 0) back = 0;
    for (int r = 0; r < text_rows; r++) {
        int bk = (text_rows - r) + back;
        const char *s = ts_line(&sc, bk);
        if (!s) continue;
        int row = r;
        app_text(a, row, 0, s, APP_FG, APP_BG, 0);
        put_tags(a, row, bk);
    }
    if (back > 0) app_text(a, 0, a->cols - 12, " scrolled ^ ", APP_BAR_FG, APP_WARN, 0);
    draw_input(a);
    in_draw = 0;
}

static const char *console_only[] = { "evtest", "griddemo", "ring3", 0 };

static void ensure_line_start(void) { if (sc.col != 0) ts_putc(&sc, '\n'); }

static void run_line(const char *text)
{
    char line[INPUT_MAX];
    kstrcopy(line, text, sizeof line);

    ensure_line_start();
    ts_puts(&sc, PROMPT); ts_puts(&sc, line); ts_putc(&sc, '\n');

    char *p = line;
    while (*p == ' ') p++;
    char word[16]; int n = 0;
    while (p[n] && p[n] != ' ' && n < 15) { word[n] = p[n]; n++; }
    word[n] = 0;
    back = 0;

    if (word[0] == 0) return;
    if (kstreq(word, "clear")) { ts_init(&sc); scanned = 0; ts_putc(&sc, '\n'); return; }
    for (int i = 0; console_only[i]; i++) {
        if (kstreq(word, console_only[i])) {
            ts_puts(&sc, word); ts_puts(&sc, " needs the whole console: it is not available in a window\n");
            return;
        }
    }
    in_exec = 1;
    shell_exec(p);
    in_exec = 0;
    ensure_line_start();
}

static void remember(const char *text)
{
    if (!text[0]) return;
    if (nhist > 0 && kstreq(hist[(nhist - 1) % HISTORY], text)) { hpos = nhist; return; }
    kstrcopy(hist[nhist % HISTORY], text, INPUT_MAX);
    nhist++; hpos = nhist;
}

static void set_input(const char *s)
{
    ilen = 0;
    for (; s[ilen] && ilen < INPUT_MAX - 1; ilen++) inp[ilen] = s[ilen];
    inp[ilen] = 0;
}

static void submit(void)
{
    inp[ilen] = 0;
    char text[INPUT_MAX];
    kstrcopy(text, inp, sizeof text);
    remember(text);
    ilen = 0; inp[0] = 0;
    run_line(text);
}

static void paste(void)
{
    char b[INPUT_MAX];
    uint32_t n = clip_get(b, sizeof b - 1);
    for (uint32_t i = 0; i < n && ilen < INPUT_MAX - 1; i++)
        if (b[i] >= 32 && b[i] < 127) inp[ilen++] = b[i];
    inp[ilen] = 0;
}

static void click_tag(app_t *a, const win_event_t *e)
{
    uint32_t type = 0;
    char val[WIN_TAG_VALUE];
    if (!win_tag_at(a->task, a->win, e->y, e->x, &type, val, sizeof val)) return;
    const char *tmpl = actions_click((int)type);
    if (!tmpl || !*tmpl) return;

    target_t t;
    t.type = (int)type; t.col = 0;
    int n = 0;
    while (val[n] && n < TGT_VALUE_MAX - 1) { t.value[n] = val[n]; n++; }
    t.value[n] = 0; t.len = n;

    if (tmpl[0] == '@') {
        if (tmpl[1] == 'c' || tmpl[1] == 's') clip_set(t.value, (uint32_t)n);
        else if (tmpl[1] == 't') {
            const char *rest = tmpl + 1;
            while (*rest && *rest != ' ') rest++;
            while (*rest == ' ') rest++;
            char line[INPUT_MAX];
            if (actions_expand(rest, &t, line, sizeof line) >= 0) set_input(line);
        } else if (tmpl[1] == 'p') paste();
        return;
    }
    char line[INPUT_MAX];
    if (actions_expand(tmpl, &t, line, sizeof line) >= 0) run_line(line);
}

static void on_key(const win_event_t *e, int text_rows)
{
    if (!e->pressed) return;
    if (e->mods & MOD_CTRL) {
        if (e->x == 'u') { ilen = 0; inp[0] = 0; }
        else if (e->x == 'l') { run_line("clear"); }
        else if (e->x == 'v') paste();
        return;
    }
    if (e->mods & MOD_ALT) return;
    switch (e->x) {
    case KEY_ENTER:     submit(); return;
    case KEY_BACKSPACE: if (ilen > 0) inp[--ilen] = 0; return;
    case KEY_UP:        if (hpos > 0 && hpos > nhist - HISTORY) { hpos--; set_input(hist[hpos % HISTORY]); } return;
    case KEY_DOWN:      if (hpos < nhist - 1) { hpos++; set_input(hist[hpos % HISTORY]); } else { hpos = nhist; ilen = 0; inp[0] = 0; } return;
    case KEY_PAGEUP:    back += text_rows - 1; return;
    case KEY_PAGEDOWN:  back -= text_rows - 1; return;
    default: break;
    }
    char c = (char)e->text;
    if (c >= 32 && c < 127 && ilen < INPUT_MAX - 1) { inp[ilen++] = c; inp[ilen] = 0; back = 0; }
}

void term_task(void)
{
    app_t a;
    int me = scheduler_current_task_id();
    if (app_open(&a, me, "term") != 0) { term_tid = -1; task_exit(); return; }

    ts_init(&sc); ts_putc(&sc, '\n');
    scanned = 0; ilen = 0; inp[0] = 0; nhist = hpos = 0; back = 0; in_exec = 0; in_draw = 0;
    for (int i = 0; i < TS_LINES; i++) lt[i].id = 0;
    the_app = &a;
    term_tid = me;
    tty_set_sink(sink);

    ts_puts(&sc, "Kairox shell. Click names in the output to open them. `help` lists commands.\n");
    draw_all(&a);

    for (;;) {
        win_event_t e;
        int r = app_wait(&a, &e, 200);
        if (r < 0) break;
        int full = 0, input = 0;
        while (r > 0) {
            if (e.type == WIN_EV_CLOSE) goto out;
            if (e.type == WIN_EV_RESIZE || e.type == WIN_EV_FOCUS) full = 1;
            else if (e.type == WIN_EV_KEY) {
                uint32_t v = sc.version;
                on_key(&e, a.rows - 1);
                if (sc.version != v || e.x == KEY_PAGEUP || e.x == KEY_PAGEDOWN || e.x == KEY_UP || e.x == KEY_DOWN) full = 1;
                input = 1;
            } else if (e.type == WIN_EV_MOUSE) {
                if (e.kind == MOUSE_EV_WHEEL) { back -= e.wheel * 3; full = 1; }
                else if (app_is_left_press(&e) && e.tag && e.tag_type >= WIN_TAG_PATH && e.tag_type <= WIN_TAG_CUSTOM) {
                    uint32_t v = sc.version;
                    click_tag(&a, &e);
                    full = 1; (void)v;
                }
            }
            r = app_wait(&a, &e, 0);
        }
        if (focus_req) { focus_req = 0; app_focus(&a); }
        if (full) draw_all(&a);
        else if (input) draw_input(&a);
    }
out:
    tty_set_sink(0);
    the_app = 0;
    term_tid = -1;
    app_close(&a);
    task_exit();
}

void term_open(void)
{
    if (app_task_alive(term_tid, "term")) { focus_req = 1; return; }
    term_tid = task_create(term_task, "term");
}
