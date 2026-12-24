#include "point.h"
#include "target.h"
#include "clip.h"
#include "screen.h"
#include "cursor.h"
#include "mouse.h"
#include "keyboard.h"
#include "win.h"
#include "heap.h"
#include "io.h"

#pragma GCC optimize ("O2", "no-tree-vectorize", "no-tree-slp-vectorize", "no-tree-loop-distribute-patterns")
#pragma GCC target ("general-regs-only")

#define CELL_W 8
#define CELL_H 16

_Static_assert(TGT_PATH == WIN_TAG_PATH && TGT_CUSTOM == WIN_TAG_CUSTOM && TGT_COMMAND == WIN_TAG_COMMAND,
               "TGT_* must match WIN_TAG_*");

enum { G_HOVER = 1, G_SEL, G_MENU, G_HINT };

typedef struct { uint16_t row, col; uint8_t grp; cell_t orig, shown; } ov_t;

#define OV_MAX (CLIP_MAX + 512)
static ov_t    *ov = 0;
static uint32_t nov = 0;

#define ENGINE_BIT 0x80000000u
static int same_cell(cell_t a, cell_t b)
{
    return a.cp == b.cp && (a.fg & ~ENGINE_BIT) == (b.fg & ~ENGINE_BIT) && (a.bg & ~ENGINE_BIT) == (b.bg & ~ENGINE_BIT);
}

static int ov_paint(int grp, uint32_t row, uint32_t col, cell_t shown)
{
    if (row >= screen_rows() || col >= screen_cols()) return 0;
    if (!ov) {
        ov = (ov_t *)kmalloc(sizeof(ov_t) * OV_MAX);
        if (!ov) return 0;
    }
    if (nov >= OV_MAX) return 0;
    uint64_t f = irq_save();
    ov_t *e = &ov[nov++];
    e->row = (uint16_t)row; e->col = (uint16_t)col; e->grp = (uint8_t)grp;
    e->orig = screen_get(row, col);
    e->shown = shown;
    screen_put(row, col, shown);
    e->shown = screen_get(row, col);
    irq_restore(f);
    return 1;
}

static void ov_clear(int grp)
{
    if (!ov || nov == 0) return;
    uint64_t f = irq_save();
    for (uint32_t i = nov; i-- > 0; ) {
        if (grp && ov[i].grp != grp) continue;
        if (same_cell(screen_get(ov[i].row, ov[i].col), ov[i].shown)) screen_put(ov[i].row, ov[i].col, ov[i].orig);
    }
    uint32_t keep = 0;
    for (uint32_t i = 0; i < nov; i++) {
        if (grp && ov[i].grp != grp) { if (keep != i) ov[keep] = ov[i]; keep++; }
    }
    nov = keep;
    irq_restore(f);
}

static int ov_intact(int grp)
{
    int any = 0;
    for (uint32_t i = 0; i < nov; i++) {
        if (ov[i].grp != grp) continue;
        any = 1;
        if (!same_cell(screen_get(ov[i].row, ov[i].col), ov[i].shown)) return 0;
    }
    return any;
}

static void (*run_line)(const char *, int) = 0;
static int  (*exists_cb)(const char *) = 0;
static int  ready = 0;
static int  dirty = 0;
static void do_paste(void);

static volatile int req_hint = 0, req_paste = 0, req_cancel = 0, req_clearsel = 0;
static volatile int hint_key = 0;
static volatile int f_hint = 0, f_menu = 0, f_sel = 0;

static int  left_down = 0, dragging = 0;
static int  press_row = 0, press_col = 0;
static int  swallow_until_up = 0;
static int  shape_now = -1;

typedef struct { int valid, row, col, len; } hover_t;
static hover_t hov;

static uint32_t rowbuf[SCREEN_MAX_COLS];

static int  max_row(void) { return (int)screen_rows() - 1; }
static int  max_col(void) { return (int)screen_cols() - 1; }

static int actionable(int type)
{
    return type != TGT_NONE && type != TGT_WORD && type != TGT_NUMBER;
}

static int read_row(int row)
{
    int cols = (int)screen_cols();
    if (row < 0 || row >= (int)screen_rows()) return 0;
    for (int c = 0; c < cols; c++) rowbuf[c] = screen_get((uint32_t)row, (uint32_t)c).cp;
    return cols;
}

static int resolve(int row, int col, const win_pointer_info_t *info, target_t *t)
{
    if (info && info->tag_type >= WIN_TAG_PATH && info->tag_type <= WIN_TAG_CUSTOM && info->tag_row == row) {
        t->type = info->tag_type;
        t->col = info->tag_col;
        t->len = info->tag_len;
        int n = 0;
        if (info->tag_value) while (info->tag_value[n] && n < TGT_VALUE_MAX - 1) { t->value[n] = info->tag_value[n]; n++; }
        t->value[n] = 0;
        if (n == 0) {
            int cols = read_row(row);
            for (int i = 0; i < t->len && t->col + i < cols && n < TGT_VALUE_MAX - 1; i++) {
                uint32_t cp = rowbuf[t->col + i];
                t->value[n++] = (cp > 31 && cp < 127) ? (char)cp : ' ';
            }
            t->value[n] = 0;
        }
        return 1;
    }
    int cols = read_row(row);
    if (!cols) return 0;
    return target_detect(rowbuf, cols, col, t);
}

#define HOVER_FG 0x55FFFFu

static void hover_clear(void)
{
    if (hov.valid) { ov_clear(G_HOVER); hov.valid = 0; dirty = 1; }
}

static void hover_set(const target_t *t, int row)
{
    for (int i = 0; i < t->len; i++) {
        cell_t c = screen_get((uint32_t)row, (uint32_t)(t->col + i));
        ov_paint(G_HOVER, (uint32_t)row, (uint32_t)(t->col + i),
                 cell_make(c.cp, HOVER_FG, c.bg, (uint8_t)(CELL_STYLE(c) | STYLE_UNDERLINE)));
    }
    hov.valid = 1; hov.row = row; hov.col = t->col; hov.len = t->len;
    dirty = 1;
}

static int hover_update(int row, int col, const win_pointer_info_t *info)
{
    target_t t;
    int hit = resolve(row, col, info, &t) && actionable(t.type);
    if (!hit) { hover_clear(); return 0; }
    if (hov.valid && hov.row == row && col >= hov.col && col < hov.col + hov.len && ov_intact(G_HOVER)) return 1;
    hover_clear();
    hover_set(&t, row);
    return 1;
}

static void set_shape(int want)
{
    if (want != shape_now) { cursor_set_shape((cursor_shape_t)want); shape_now = want; }
}

static int sel_ar, sel_ac, sel_br, sel_bc;

static int utf8_put(char *out, uint32_t cp)
{
    if (cp < 0x80)    { out[0] = (char)cp; return 1; }
    if (cp < 0x800)   { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) { out[0] = (char)(0xE0 | (cp >> 12)); out[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
    out[0] = (char)(0xF0 | (cp >> 18)); out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static void sel_order(int *sr, int *sc, int *er, int *ec)
{
    if (sel_ar < sel_br || (sel_ar == sel_br && sel_ac <= sel_bc)) { *sr = sel_ar; *sc = sel_ac; *er = sel_br; *ec = sel_bc; }
    else                                                           { *sr = sel_br; *sc = sel_bc; *er = sel_ar; *ec = sel_ac; }
}

static void sel_clear(void)
{
    if (f_sel) { ov_clear(G_SEL); f_sel = 0; dirty = 1; }
}

static void sel_paint(void)
{
    ov_clear(G_SEL);
    int sr, sc, er, ec;
    sel_order(&sr, &sc, &er, &ec);
    int cols = (int)screen_cols();
    uint32_t painted = 0;
    for (int r = sr; r <= er && painted < CLIP_MAX; r++) {
        int c0 = (r == sr) ? sc : 0, c1 = (r == er) ? ec : cols - 1;
        for (int c = c0; c <= c1 && painted < CLIP_MAX; c++) {
            cell_t cell = screen_get((uint32_t)r, (uint32_t)c);
            ov_paint(G_SEL, (uint32_t)r, (uint32_t)c,
                     cell_make(cell.cp, CELL_RGB(cell.fg), cell.bg, (uint8_t)(CELL_STYLE(cell) ^ STYLE_REVERSE)));
            painted++;
        }
    }
    f_sel = 1;
    dirty = 1;
}

static void sel_copy(void)
{
    int sr, sc, er, ec;
    sel_order(&sr, &sc, &er, &ec);
    int cols = (int)screen_cols();
    char text[CLIP_MAX];
    uint32_t n = 0;
    for (int r = sr; r <= er && n + 4 < CLIP_MAX; r++) {
        int c0 = (r == sr) ? sc : 0, c1 = (r == er) ? ec : cols - 1;
        uint32_t seg_start = n;
        for (int c = c0; c <= c1 && n + 4 < CLIP_MAX; c++) {
            uint32_t cp = screen_get((uint32_t)r, (uint32_t)c).cp;
            n += (uint32_t)utf8_put(text + n, cp ? cp : ' ');
        }
        if (c1 == cols - 1) while (n > seg_start && text[n - 1] == ' ') n--;
        if (r < er && n < CLIP_MAX) text[n++] = '\n';
    }
    clip_set(text, n);
}

static void sel_set(int r0, int c0, int r1, int c1)
{
    sel_ar = r0; sel_ac = c0; sel_br = r1; sel_bc = c1;
    sel_paint();
    sel_copy();
}

static void run_action(const char *tmpl, const target_t *t, int row, int console)
{
    if (!tmpl || !*tmpl) return;
    if (tmpl[0] == '@') {
        if (tmpl[1] == 'c' || tmpl[1] == 's') {
            sel_clear();
            sel_set(row, t->col, row, t->col + t->len - 1);

            uint32_t n = 0; while (t->value[n]) n++;
            clip_set(t->value, n);
        } else if (tmpl[1] == 't' && console && run_line) {
            const char *rest = tmpl + 1;
            while (*rest && *rest != ' ') rest++;
            while (*rest == ' ') rest++;
            char line[128];
            if (actions_expand(rest, t, line, sizeof line) >= 0) run_line(line, PT_REPLACE);
        } else if (tmpl[1] == 'p' && console) {
            do_paste();
        }
        return;
    }
    if (!console || !run_line) return;
    char line[128];
    if (actions_expand(tmpl, t, line, sizeof line) >= 0) run_line(line, PT_RUN);
}

static void do_click(int row, int col)
{
    target_t t;
    if (!resolve(row, col, 0, &t)) return;
    hover_clear();
    run_action(actions_click(t.type), &t, row, 1);
}

#define MENU_BG     0x2A2A3Cu
#define MENU_FG     0xE0E0E0u
#define MENU_EDGE   0x55FFFFu

static struct {
    int open;
    int row, col, w, h, n;
    int hover;
    int console;
    const char *label[ACT_MENU_MAX];
    const char *cmd[ACT_MENU_MAX];
    target_t t;
    int t_row;
} menu;

static void menu_draw(void)
{
    ov_clear(G_MENU);
    int r0 = menu.row, c0 = menu.col, w = menu.w;
    for (int c = 0; c < w; c++) {
        uint32_t tl = c == 0 ? 0x250C : c == w - 1 ? 0x2510 : 0x2500;
        uint32_t bl = c == 0 ? 0x2514 : c == w - 1 ? 0x2518 : 0x2500;
        ov_paint(G_MENU, (uint32_t)r0, (uint32_t)(c0 + c), cell_make(tl, MENU_EDGE, MENU_BG, 0));
        ov_paint(G_MENU, (uint32_t)(r0 + menu.h - 1), (uint32_t)(c0 + c), cell_make(bl, MENU_EDGE, MENU_BG, 0));
    }
    for (int i = 0; i < menu.n; i++) {
        int r = r0 + 1 + i;
        uint8_t st = (i == menu.hover) ? STYLE_REVERSE : 0;
        ov_paint(G_MENU, (uint32_t)r, (uint32_t)c0, cell_make(0x2502, MENU_EDGE, MENU_BG, 0));
        ov_paint(G_MENU, (uint32_t)r, (uint32_t)(c0 + w - 1), cell_make(0x2502, MENU_EDGE, MENU_BG, 0));
        const char *s = menu.label[i];
        int k = 0; while (s[k]) k++;
        for (int c = 1; c < w - 1; c++) {
            uint32_t cp = (c - 2 >= 0 && c - 2 < k) ? (uint8_t)s[c - 2] : ' ';
            ov_paint(G_MENU, (uint32_t)r, (uint32_t)(c0 + c), cell_make(cp, MENU_FG, MENU_BG, st));
        }
    }
    dirty = 1;
}

static void menu_close(void)
{
    if (!menu.open) return;
    ov_clear(G_MENU);
    menu.open = 0; f_menu = 0;
    dirty = 1;
}

static int menu_open_at(int row, int col, const target_t *t, int t_row, int console)
{
    int n = 0;
    for (int i = 0; i < ACT_MENU_MAX; i++) {
        const char *label, *cmd;
        if (!actions_menu(t->type, i, &label, &cmd)) break;

        if (!console && (cmd[0] != '@' || cmd[1] == 't' || cmd[1] == 'p')) continue;
        menu.label[n] = label; menu.cmd[n] = cmd; n++;
    }
    if (n == 0) return 0;

    int w = 0;
    for (int i = 0; i < n; i++) { int k = 0; while (menu.label[i][k]) k++; if (k > w) w = k; }
    w += 4;
    int h = n + 2;
    if (col + w > (int)screen_cols()) col = (int)screen_cols() - w;
    if (row + h > (int)screen_rows()) row = (int)screen_rows() - h;
    if (col < 0) col = 0;
    if (row < 0) row = 0;

    hover_clear();
    menu.open = 1; f_menu = 1;
    menu.row = row; menu.col = col; menu.w = w; menu.h = h; menu.n = n;
    menu.hover = -1; menu.console = console;
    menu.t = *t; menu.t_row = t_row;
    menu_draw();
    return 1;
}

static int menu_item_at(int row, int col)
{
    if (col <= menu.col || col >= menu.col + menu.w - 1) return -1;
    int i = row - menu.row - 1;
    return (i >= 0 && i < menu.n) ? i : -1;
}

static void menu_mouse(const mouse_event_t *m, int row, int col)
{
    if (m->type == MOUSE_EV_MOVE) {
        int i = menu_item_at(row, col);
        if (i != menu.hover) { menu.hover = i; menu_draw(); }
    } else if (m->type == MOUSE_EV_BUTTON && (m->buttons & m->changed)) {
        int i = menu_item_at(row, col);
        if ((m->changed & MOUSE_BTN_LEFT) && i >= 0) {
            target_t t = menu.t; int tr = menu.t_row, con = menu.console;
            const char *cmd = menu.cmd[i];
            menu_close();
            run_action(cmd, &t, tr, con);
        } else {
            menu_close();
        }
        swallow_until_up = 1;
    }
}

#define HINT_MAX 26
static struct { target_t t; int row; } hints[HINT_MAX];
static int nhints = 0;

static void hint_end(void)
{
    if (!f_hint) return;
    ov_clear(G_HINT);
    f_hint = 0; nhints = 0; dirty = 1;
}

static void hint_begin(void)
{
    hover_clear();
    sel_clear();
    menu_close();
    nhints = 0;
    target_set_exists(0);
    int cols = (int)screen_cols();
    for (int r = 0; r <= max_row() && nhints < HINT_MAX; r++) {
        read_row(r);
        for (int c = 0; c < cols && nhints < HINT_MAX; ) {
            target_t t;
            if (target_detect(rowbuf, cols, c, &t) && actionable(t.type)) {
                hints[nhints].t = t;
                hints[nhints].row = r;
                nhints++;
                c = t.col + t.len;
            } else if (t.type != TGT_NONE && t.len > 0) {
                c = t.col + t.len;
            } else {
                c++;
            }
        }
    }
    target_set_exists(exists_cb);
    for (int i = 0; i < nhints; i++) {
        for (int k = 0; k < hints[i].t.len; k++) {
            uint32_t col = (uint32_t)(hints[i].t.col + k);
            cell_t c = screen_get((uint32_t)hints[i].row, col);
            if (k == 0) ov_paint(G_HINT, (uint32_t)hints[i].row, col, cell_make((uint32_t)('a' + i), 0x000000, 0xFFFF55, STYLE_BOLD));
            else        ov_paint(G_HINT, (uint32_t)hints[i].row, col, cell_make(c.cp, 0xFFFF55, c.bg, (uint8_t)(CELL_STYLE(c) | STYLE_UNDERLINE)));
        }
    }
    f_hint = nhints > 0;
    dirty = 1;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void console_mouse(const mouse_event_t *m)
{
    int col = clampi(m->x / CELL_W, 0, max_col()), row = clampi(m->y / CELL_H, 0, max_row());

    if (swallow_until_up) {
        if (m->type == MOUSE_EV_BUTTON && m->buttons == 0) swallow_until_up = 0;
        return;
    }
    if (menu.open) { menu_mouse(m, row, col); set_shape(CURSOR_ARROW); return; }

    if (m->type == MOUSE_EV_MOVE) {
        if (left_down) {
            if (row != press_row || col != press_col) dragging = 1;
            if (dragging) sel_set(press_row, press_col, row, col);
        } else {
            set_shape(hover_update(row, col, 0) ? CURSOR_HAND : CURSOR_ARROW);
        }
        return;
    }
    if (m->type != MOUSE_EV_BUTTON) return;

    if (m->changed & MOUSE_BTN_LEFT) {
        if (m->buttons & MOUSE_BTN_LEFT) {
            left_down = 1; dragging = 0;
            press_row = row; press_col = col;
            sel_clear();
            hover_clear();
        } else if (left_down) {
            left_down = 0;
            if (dragging || row != press_row || col != press_col) { sel_set(press_row, press_col, row, col); dragging = 0; }
            else do_click(press_row, press_col);
        }
    }
    if ((m->changed & MOUSE_BTN_RIGHT) && (m->buttons & MOUSE_BTN_RIGHT)) {
        target_t t;
        sel_clear();

        if (!resolve(row, col, 0, &t)) {
            t.type = TGT_NONE;
            t.col = col;
            t.len = 0;
            t.value[0] = 0;
        }
        if (menu_open_at(row, col, &t, row, 1)) set_shape(CURSOR_ARROW);
    }
}

static int hook_mouse(const mouse_event_t *m, int col, int row, const win_pointer_info_t *info)
{
    col = clampi(col, 0, max_col()); row = clampi(row, 0, max_row());

    if (swallow_until_up) {
        if (m->type == MOUSE_EV_BUTTON && m->buttons == 0) swallow_until_up = 0;
        return 1;
    }
    if (menu.open) { menu_mouse(m, row, col); return 1; }

    if (m->type == MOUSE_EV_MOVE) {
        if (m->buttons == 0) hover_update(row, col, info);
        else hover_clear();
        return 0;
    }
    if (m->type == MOUSE_EV_BUTTON && (m->changed & MOUSE_BTN_RIGHT) && (m->buttons & MOUSE_BTN_RIGHT)) {
        target_t t;
        if (info->hit >= 0 && resolve(row, col, info, &t) && actionable(t.type) && menu_open_at(row, col, &t, row, 0)) {
            swallow_until_up = 1;
            win_request_present();
            return 1;
        }
    }
    return 0;
}

static int hook_want_hand(int col, int row, const win_pointer_info_t *info)
{
    target_t t;
    return resolve(row, col, info, &t) && actionable(t.type);
}

static void hook_layout_changed(void)
{
    ov_clear(0);
    hov.valid = 0; menu.open = 0; f_menu = 0; f_sel = 0; f_hint = 0; nhints = 0;
    left_down = dragging = 0;
}

int point_key_hook(const key_event_t *e)
{
    if (!ready || !e->pressed) return 0;

    if ((e->mods & MOD_ALT) && e->key == 'h') { if (!e->repeat) req_hint = 1; return 1; }
    if ((e->mods & MOD_CTRL) && e->key == 'v' && win_count() == 0) { if (!e->repeat) req_paste = 1; return 1; }

    if (f_hint) {
        if (e->key == KEY_ESC) req_cancel = 1;
        else if (e->key >= 'a' && e->key <= 'z') hint_key = e->key;
        else req_cancel = 1;
        return 1;
    }
    if (f_menu && e->key == KEY_ESC) { req_cancel = 1; return 1; }
    if (f_sel) {
        if (e->key == KEY_ESC) { req_clearsel = 1; return 1; }
        if (e->text) req_clearsel = 1;
    }
    return 0;
}

static void do_paste(void)
{
    if (win_count() != 0 || !run_line) return;
    char clip[CLIP_MAX + 1], line[121];
    uint32_t n = clip_get(clip, sizeof clip), o = 0;
    for (uint32_t i = 0; i < n && o < sizeof line - 1; i++) {
        unsigned char ch = (unsigned char)clip[i];
        if (ch == '\n' || ch == '\r' || ch == '\t') line[o++] = ' ';
        else if (ch >= 32 && ch < 127) line[o++] = (char)ch;
    }
    line[o] = 0;
    if (o) run_line(line, PT_APPEND);
}

void point_service(void)
{
    if (!ready) return;

    if (req_cancel)   { req_cancel = 0; hint_end(); menu_close(); }
    if (req_clearsel) { req_clearsel = 0; sel_clear(); }
    if (req_hint)     { req_hint = 0; if (f_hint) hint_end(); else hint_begin(); }
    if (hint_key) {
        int k = hint_key - 'a';
        hint_key = 0;
        if (f_hint && k >= 0 && k < nhints) {
            target_t t = hints[k].t; int row = hints[k].row;
            hint_end();
            screen_present();
            dirty = 0;
            int console = (win_count() == 0);
            const char *tm = actions_click(t.type);
            if (!console && tm[0] != '@') tm = "@copy";
            run_action(tm, &t, row, console);
        } else {
            hint_end();
        }
    }
    if (req_paste)    { req_paste = 0; do_paste(); }

    if (win_count() == 0) {
        mouse_event_t m;
        while (mouse_poll_event(&m)) console_mouse(&m);
    }

    if (dirty) { dirty = 0; screen_present(); }
}

static const win_hooks_t whooks = { hook_mouse, hook_want_hand, hook_layout_changed, point_service };

void point_init(void (*run)(const char *, int), int (*file_exists)(const char *))
{
    if (!screen_active()) return;
    run_line = run;
    exists_cb = file_exists;
    target_set_exists(file_exists);
    actions_init();
    nov = 0; hov.valid = 0; menu.open = 0;
    f_hint = f_menu = f_sel = 0;
    ready = 1;
    keyboard_set_key_hook(point_key_hook);
    keyboard_set_idle_hook(point_service);
    win_set_hooks(&whooks);
}

int point_menu_open(void)         { return menu.open; }
int point_hint_active(void)       { return f_hint; }
int point_selection_active(void)  { return f_sel; }
