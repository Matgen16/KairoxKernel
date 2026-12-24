#include "win.h"
#include "keyboard.h"
#include "mouse.h"
#include "cursor.h"
#include "tty.h"
#include "heap.h"
#include "glyph.h"
#include "io.h"
#include "wm.h"
#include "pit.h"

#pragma GCC optimize ("O2", "no-tree-vectorize", "no-tree-slp-vectorize", "no-tree-loop-distribute-patterns")
#pragma GCC target ("general-regs-only")

#define LOCK()   uint64_t lock_flags_ = irq_save()
#define UNLOCK() irq_restore(lock_flags_)

#define CELL_W 8
#define CELL_H 16

typedef struct {
    int32_t  row, col;
    uint32_t len, type, id;
    char     value[WIN_TAG_VALUE];
} tag_t;

typedef struct {
    int       used;
    int       owner;
    uint32_t  gen;
    uint32_t  seq;
    char      title[WIN_TITLE_MAX];
    int       rx, ry;
    uint32_t  cols, rows;
    cell_t   *grid;
    win_event_t q[WIN_QUEUE_SIZE];
    uint32_t  qh, qt;
    tag_t     tags[WIN_TAG_MAX];
    uint32_t  ntags;
} win_t;

static win_t    wins[WIN_MAX];
static int      nwins = 0;
static uint32_t seq_counter = 0;
static uint32_t gen_counter = 0;

static int      order[WIN_MAX];
static int      focus = -1;
static int      capture = -1;
static int      last_shape = -1;

static cell_t  *console_snap = 0;
static uint32_t snap_cols = 0, snap_rows = 0;

static int      need_present = 0;
static const win_hooks_t *hooks = 0;

void win_set_hooks(const win_hooks_t *h) { hooks = h; }
void win_request_present(void) { need_present = 1; }

static void (*launcher_fn)(const char *name) = 0;
static char  pending_launch[WM_TITLE_MAX];
static int   have_launch = 0;
static uint64_t bar_sec = ~0ULL;
void win_set_launcher(void (*fn)(const char *name)) { launcher_fn = fn; }

static inline cell_t blank_cell(void)
{
    const theme_t *t = theme_get();
    return cell_make(' ', t->fg, t->bg, 0);
}

static inline uint32_t handle_of(int i) { return (wins[i].gen << 4) | (uint32_t)i; }

static int lookup(int task, int h)
{
    if (h <= 0 || task < 0) return -1;
    int i = h & 15;
    if (i >= WIN_MAX) return -1;
    win_t *w = &wins[i];
    if (!w->used || w->owner != task) return -1;
    if (w->gen != ((uint32_t)h >> 4)) return -1;
    return i;
}

static void qpush(int i, const win_event_t *e)
{
    win_t *w = &wins[i];

    if (e->type == WIN_EV_MOUSE && e->kind == MOUSE_EV_MOVE && w->qh != w->qt) {
        uint32_t last = (w->qh - 1) & (WIN_QUEUE_SIZE - 1);
        if (w->q[last].type == WIN_EV_MOUSE && w->q[last].kind == MOUSE_EV_MOVE) {
            w->q[last] = *e;
            return;
        }
    }
    uint32_t next = (w->qh + 1) & (WIN_QUEUE_SIZE - 1);
    if (next == w->qt) return;
    w->q[w->qh] = *e;
    w->qh = next;
}

static void ev_clear(win_event_t *e)
{
    e->type = 0; e->win = 0; e->x = 0; e->y = 0;
    e->mods = e->pressed = e->repeat = e->text = 0;
    e->kind = e->buttons = e->changed = 0; e->wheel = 0;
    e->tag = e->tag_type = 0;
}

static void push_simple(int i, uint32_t type, int32_t x, int32_t y)
{
    win_event_t e;
    ev_clear(&e);
    e.type = type; e.win = handle_of(i); e.x = x; e.y = y;
    qpush(i, &e);
}

static int tag_find(const win_t *w, int row, int col)
{
    for (int k = (int)w->ntags - 1; k >= 0; k--) {
        const tag_t *t = &w->tags[k];
        if (t->row == row && col >= t->col && col < t->col + (int32_t)t->len) return k;
    }
    return -1;
}

uint32_t win_tag_at(int task, int h, int row, int col, uint32_t *type, char *value, uint32_t value_max)
{
    LOCK();
    uint32_t id = 0;
    int i = lookup(task, h);
    if (i >= 0) {
        int k = tag_find(&wins[i], row, col);
        if (k >= 0) {
            const tag_t *t = &wins[i].tags[k];
            id = t->id;
            if (type) *type = t->type;
            if (value && value_max) {
                uint32_t n = 0;
                while (n + 1 < value_max && t->value[n]) { value[n] = t->value[n]; n++; }
                value[n] = 0;
            }
        }
    }
    UNLOCK();
    return id;
}

static void sort_order(void)
{
    int n = 0;
    for (int i = 0; i < WIN_MAX; i++) if (wins[i].used) order[n++] = i;
    for (int a = 1; a < n; a++) {
        int v = order[a], b = a - 1;
        while (b >= 0 && wins[order[b]].seq > wins[v].seq) { order[b + 1] = order[b]; b--; }
        order[b + 1] = v;
    }
    for (int k = n; k < WIN_MAX; k++) order[k] = -1;
}

static int regrid(int i, uint32_t ncols, uint32_t nrows)
{
    win_t *w = &wins[i];
    if (w->grid && w->cols == ncols && w->rows == nrows) return 1;

    cell_t *g = (cell_t *)kmalloc((size_t)ncols * nrows * sizeof(cell_t));
    if (!g) return 0;

    cell_t blank = blank_cell();
    for (uint32_t k = 0; k < ncols * nrows; k++) g[k] = blank;
    if (w->grid) {
        uint32_t cc = w->cols < ncols ? w->cols : ncols;
        uint32_t cr = w->rows < nrows ? w->rows : nrows;
        for (uint32_t r = 0; r < cr; r++)
            for (uint32_t c = 0; c < cc; c++)
                g[r * ncols + c] = w->grid[r * w->cols + c];
        kfree(w->grid);
    }
    w->grid = g;
    w->cols = ncols;
    w->rows = nrows;
    return 1;
}

static int content_of(int i, wm_rect_t *c)
{
    if (i < 0 || i >= WIN_MAX || !wins[i].used || !wm_visible(i)) return 0;
    if (wm_content_rect(i, c) != 0) return 0;
    return c->w > 0 && c->h > 0;
}

static void win_layout(void)
{
    sort_order();
    wm_layout();
    for (int i = 0; i < WIN_MAX; i++) {
        win_t *w = &wins[i];
        if (!w->used) continue;
        wm_rect_t c;
        if (wm_content_rect(i, &c) != 0 || c.w <= 0 || c.h <= 0) continue;
        uint32_t oc = w->cols, orows = w->rows;
        int had = w->grid != 0;
        if (regrid(i, (uint32_t)c.w, (uint32_t)c.h) && had && (oc != w->cols || orows != w->rows))
            push_simple(i, WIN_EV_RESIZE, (int32_t)w->cols, (int32_t)w->rows);
        w->rx = c.x;
        w->ry = c.y;
    }
}

static void compose_window(int i)
{
    win_t *w = &wins[i];
    wm_rect_t c;
    if (!w->grid || !content_of(i, &c)) return;
    uint32_t rows = w->rows < (uint32_t)c.h ? w->rows : (uint32_t)c.h;
    uint32_t cols = w->cols < (uint32_t)c.w ? w->cols : (uint32_t)c.w;
    for (uint32_t r = 0; r < rows; r++)
        for (uint32_t k = 0; k < cols; k++)
            screen_put((uint32_t)c.y + r, (uint32_t)c.x + k, w->grid[r * w->cols + k]);
}

static void compose_all(void)
{
    screen_clear(blank_cell());
    for (int k = 0; k < nwins; k++) compose_window(order[k]);
    wm_draw();
    need_present = 1;
}

static void sync_focus(void)
{
    int want = wm_focused();
    if (want == focus) return;
    int old = focus;
    focus = want;
    if (old >= 0 && wins[old].used) push_simple(old, WIN_EV_FOCUS, 0, 0);
    if (want >= 0 && wins[want].used) push_simple(want, WIN_EV_FOCUS, 1, 0);
    need_present = 1;
}

static void set_focus(int i)
{
    if (i >= 0) wm_set_focus(i);
    sync_focus();
}

static void frame_update(void)
{
    if (nwins == 0) return;
    sync_focus();
    if (wm_dirty()) {
        if (hooks && hooks->layout_changed) hooks->layout_changed();
        win_layout();
        sync_focus();
        compose_all();
    }
}

static void wm_on_close(int id)
{
    if (id >= 0 && id < WIN_MAX && wins[id].used) push_simple(id, WIN_EV_CLOSE, 0, 0);
}

static void wm_on_launch(const char *name)
{
    uint32_t n = 0;
    while (n + 1 < WM_TITLE_MAX && name[n]) { pending_launch[n] = name[n]; n++; }
    pending_launch[n] = 0;
    have_launch = 1;
}

static const wm_ops_t wmops = { wm_on_close, wm_on_launch };

int win_create(int task, const char *title, uint32_t flags)
{
    (void)flags;
    if (task < 0 || !screen_active()) return -1;

    LOCK();
    int slot = -1;
    for (int i = 0; i < WIN_MAX; i++) if (!wins[i].used) { slot = i; break; }
    if (slot < 0) { UNLOCK(); return -1; }

    if (hooks && hooks->layout_changed) hooks->layout_changed();
    int first = (nwins == 0);
    if (first) {

        uint32_t sc = screen_cols(), sr = screen_rows();
        cell_t *snap = (cell_t *)kmalloc((size_t)sc * sr * sizeof(cell_t));
        if (!snap) { UNLOCK(); return -1; }
        for (uint32_t r = 0; r < sr; r++)
            for (uint32_t c = 0; c < sc; c++)
                snap[r * sc + c] = screen_get(r, c);
        console_snap = snap;
        snap_cols = sc;
        snap_rows = sr;
        wm_init((int)sc, (int)sr);
        wm_set_ops(&wmops);
    }
    if (wm_add_window(slot, title) != 0) {
        if (first) { kfree(console_snap); console_snap = 0; }
        UNLOCK();
        return -1;
    }

    win_t *w = &wins[slot];
    w->used = 1;
    w->owner = task;
    w->gen = (++gen_counter & 0x07FFFFFFu);
    if (w->gen == 0) w->gen = ++gen_counter;
    w->seq = ++seq_counter;
    w->grid = 0; w->cols = w->rows = 0;
    w->qh = w->qt = 0;
    w->ntags = 0;
    uint32_t n = 0;
    if (title) while (n + 1 < WIN_TITLE_MAX && title[n]) { w->title[n] = title[n]; n++; }
    w->title[n] = 0;
    nwins++;

    sort_order();

    if (!regrid(slot, 1, 1)) {
        w->used = 0; nwins--;
        wm_remove_window(slot);
        if (first) { kfree(console_snap); console_snap = 0; }
        sort_order();
        UNLOCK();
        return -1;
    }
    win_layout();
    w->qh = w->qt = 0;

    if (first) {
        tty_set_deferred(1);
        screen_set_cursor(-1, -1, 0);
        keyboard_set_grab(1);
    }

    int h = (int)handle_of(slot);
    sync_focus();
    compose_all();
    UNLOCK();

    screen_present();
    return h;
}

static int close_slot(int i)
{
    win_t *w = &wins[i];
    if (hooks && hooks->layout_changed) hooks->layout_changed();
    if (w->grid) kfree(w->grid);
    w->grid = 0;
    w->used = 0;
    w->ntags = 0;
    w->qh = w->qt = 0;
    nwins--;
    wm_remove_window(i);
    if (capture == i) capture = -1;

    if (nwins == 0) {
        focus = -1;
        capture = -1;
        sort_order();

        if (console_snap) {
            for (uint32_t r = 0; r < snap_rows; r++)
                for (uint32_t c = 0; c < snap_cols; c++)
                    screen_put(r, c, console_snap[r * snap_cols + c]);
            kfree(console_snap);
            console_snap = 0;
        }
        keyboard_set_grab(0);
        if (last_shape != CURSOR_ARROW) { cursor_set_shape(CURSOR_ARROW); last_shape = CURSOR_ARROW; }
        need_present = 1;
        return 1;
    }

    sort_order();
    win_layout();
    sync_focus();
    compose_all();
    return 0;
}

int win_close(int task, int h)
{
    LOCK();
    int i = lookup(task, h);
    if (i < 0) { UNLOCK(); return -1; }
    int last = close_slot(i);
    UNLOCK();

    if (last) tty_set_deferred(0);
    else screen_present();
    return 0;
}

void win_release_task(int task)
{
    int last = 0, any = 0;
    LOCK();
    for (int i = 0; i < WIN_MAX; i++) {
        if (wins[i].used && wins[i].owner == task) { last = close_slot(i); any = 1; }
    }
    UNLOCK();
    if (!any) return;
    if (last) tty_set_deferred(0);
    else screen_present();
}

int win_put(int task, int h, const win_put_t *p, const void *data)
{
    LOCK();
    int i = lookup(task, h);
    if (i < 0 || !p) { UNLOCK(); return -1; }
    win_t *w = &wins[i];

    if (p->row < 0 || p->col < 0) { UNLOCK(); return -1; }
    uint32_t row = (uint32_t)p->row, col = (uint32_t)p->col;
    uint32_t fg = p->fg & 0x00FFFFFFu, bg = p->bg & 0x00FFFFFFu;
    uint8_t style = (uint8_t)(p->style & 0x7F);
    int written = 0;

    if (p->flags == WIN_PUT_TEXT) {
        if (row < w->rows && col < w->cols && p->len) {
            if (!data) { UNLOCK(); return -1; }
            uint32_t room = w->cols - col;
            uint32_t len = p->len;
            if (len > room * 4) len = room * 4;
            char buf[SCREEN_MAX_COLS * 4 + 1];
            const char *src = (const char *)data;
            for (uint32_t k = 0; k < len; k++) buf[k] = src[k];
            buf[len] = 0;
            const char *s = buf;
            while (col + (uint32_t)written < w->cols) {
                uint32_t cp = utf8_next(&s);
                if (!cp) break;
                w->grid[row * w->cols + col + (uint32_t)written] = cell_make(cp, fg, bg, style);
                written++;
            }
        }
    } else if (p->flags == WIN_PUT_CELLS) {
        if (row < w->rows && col < w->cols && p->len) {
            if (!data) { UNLOCK(); return -1; }
            const cell_t *src = (const cell_t *)data;
            uint32_t room = w->cols - col;
            uint32_t n = p->len < room ? p->len : room;
            for (uint32_t k = 0; k < n; k++) {
                cell_t c = src[k];
                w->grid[row * w->cols + col + k] = cell_make(c.cp, c.fg & 0x00FFFFFFu, c.bg, (uint8_t)((c.fg >> 24) & 0x7F));
            }
            written = (int)n;
        }
    } else if (p->flags == WIN_PUT_FILL) {
        cell_t blank = cell_make(' ', fg, bg, style);
        uint32_t fw = p->len, fh = p->height;
        if (row < w->rows && col < w->cols) {
            if (row + fh > w->rows) fh = w->rows - row;
            if (col + fw > w->cols) fw = w->cols - col;
            for (uint32_t r = 0; r < fh; r++)
                for (uint32_t c = 0; c < fw; c++)
                    w->grid[(row + r) * w->cols + col + c] = blank;
            written = (int)(fw * fh);
        }
    } else {
        written = -1;
    }
    UNLOCK();
    return written;
}

int win_flush(int task, int h)
{
    LOCK();
    int i = lookup(task, h);
    if (i < 0) { UNLOCK(); return -1; }
    if (wm_dirty()) frame_update();
    else compose_window(i);
    UNLOCK();
    return (int)screen_present();
}

int win_tag(int task, int h, const win_tag_t *t, const char *value)
{
    LOCK();
    int i = lookup(task, h);
    if (i < 0 || !t) { UNLOCK(); return -1; }
    win_t *w = &wins[i];

    if (t->flags & WIN_TAG_CLEAR_ALL) { w->ntags = 0; UNLOCK(); return 0; }

    if (t->id == 0 || t->type < WIN_TAG_PATH || t->type > WIN_TAG_CUSTOM ||
        t->row < 0 || t->col < 0 || t->len == 0 ||
        (uint32_t)t->row >= w->rows || (uint32_t)t->col >= w->cols) {
        UNLOCK();
        return -1;
    }
    uint32_t len = t->len;
    if ((uint32_t)t->col + len > w->cols) len = w->cols - (uint32_t)t->col;

    int slot = -1;
    for (uint32_t k = 0; k < w->ntags; k++) {
        if (w->tags[k].row == t->row && w->tags[k].col == t->col && w->tags[k].len == len) { slot = (int)k; break; }
    }
    if (slot < 0) {
        if (w->ntags >= WIN_TAG_MAX) { UNLOCK(); return -1; }
        slot = (int)w->ntags++;
    }
    tag_t *g = &w->tags[slot];
    g->row = t->row; g->col = t->col; g->len = len; g->type = t->type; g->id = t->id;
    uint32_t n = 0;
    if (value) while (n < t->vlen && n + 1 < WIN_TAG_VALUE && value[n]) { g->value[n] = value[n]; n++; }
    g->value[n] = 0;
    UNLOCK();
    return 0;
}

int win_focus(int task, int h)
{
    LOCK();
    int i = lookup(task, h);
    if (i >= 0) set_focus(i);
    UNLOCK();
    return i < 0 ? -1 : 0;
}

int win_size(int task, int h, win_size_t *out)
{
    LOCK();
    int i = lookup(task, h);
    if (i < 0 || !out) { UNLOCK(); return -1; }
    out->cols = wins[i].cols;
    out->rows = wins[i].rows;
    out->cell_w = CELL_W;
    out->cell_h = CELL_H;
    wm_rect_t c;
    int vis = content_of(i, &c);
    out->x = (uint32_t)(vis ? c.x : wins[i].rx);
    out->y = (uint32_t)(vis ? c.y : wins[i].ry);
    out->focused = (wm_focused() == i);
    UNLOCK();
    return 0;
}

static int window_at(int col, int row)
{
    for (int k = 0; k < nwins; k++) {
        wm_rect_t c;
        if (!content_of(order[k], &c)) continue;
        if (col >= c.x && col < c.x + c.w && row >= c.y && row < c.y + c.h) return order[k];
    }
    return -1;
}

static void route_key(const key_event_t *k)
{
    if (wm_key(k)) { sync_focus(); return; }
    int f = wm_focused();
    if (f < 0 || !wins[f].used) return;

    win_event_t e;
    ev_clear(&e);
    e.type = WIN_EV_KEY;
    e.win = handle_of(f);
    e.x = k->key;
    e.mods = k->mods;
    e.pressed = k->pressed;
    e.repeat = k->repeat;
    e.text = (uint8_t)k->text;
    qpush(f, &e);
}

static void make_info(win_pointer_info_t *info, int hit, int col, int row)
{
    info->hit = hit;
    info->tag_type = 0;
    info->tag_value = 0;
    info->tag_row = info->tag_col = info->tag_len = 0;
    if (hit < 0) return;
    win_t *w = &wins[hit];
    wm_rect_t c;
    if (!content_of(hit, &c)) return;
    int k = tag_find(w, row - c.y, col - c.x);
    if (k < 0) return;
    info->tag_type = (int)w->tags[k].type;
    info->tag_value = w->tags[k].value;
    info->tag_row = c.y + w->tags[k].row;
    info->tag_col = c.x + w->tags[k].col;
    info->tag_len = (int)w->tags[k].len;
}

static void update_shape(int hit, int col, int row)
{
    int want = CURSOR_ARROW;
    win_pointer_info_t info;
    make_info(&info, hit, col, row);
    if (info.tag_type) want = CURSOR_HAND;
    else if (row == (int)screen_rows() - 1 && wm_bar_hit(col, 0) != WM_BAR_NONE) want = CURSOR_HAND;
    else if (hooks && hooks->want_hand && hooks->want_hand(col, row, &info)) want = CURSOR_HAND;
    if (want != last_shape) { cursor_set_shape((cursor_shape_t)want); last_shape = want; }
}

static void route_mouse(const mouse_event_t *m)
{
    int col = m->x / CELL_W, row = m->y / CELL_H;
    int hit = window_at(col, row);

    int consumed = 0;
    if (hooks && hooks->mouse) {
        win_pointer_info_t info;
        make_info(&info, hit, col, row);
        consumed = hooks->mouse(m, col, row, &info);
    }
    if (!consumed && capture < 0) {
        consumed = wm_mouse(m, col, row);
        if (consumed) sync_focus();
    }

    if (!consumed && m->type == MOUSE_EV_BUTTON && (m->buttons & m->changed) && capture < 0 && hit >= 0) {
        capture = hit;
        set_focus(hit);
    }

    int target = capture >= 0 ? capture : hit;
    wm_rect_t c;
    if (!consumed && target >= 0 && content_of(target, &c)) {
        win_t *w = &wins[target];
        win_event_t e;
        ev_clear(&e);
        e.type = WIN_EV_MOUSE;
        e.win = handle_of(target);
        e.x = col - c.x;
        e.y = row - c.y;
        e.kind = m->type;
        e.buttons = m->buttons;
        e.changed = m->changed;
        e.wheel = m->wheel;
        int k = tag_find(w, e.y, e.x);
        if (k >= 0) { e.tag = w->tags[k].id; e.tag_type = w->tags[k].type; }
        qpush(target, &e);
    }

    if (m->type == MOUSE_EV_BUTTON && m->buttons == 0) capture = -1;
    if (m->type != MOUSE_EV_WHEEL) update_shape(hit, col, row);
}

void win_pump(void)
{

    if (nwins == 0) return;

    key_event_t k;
    while (nwins > 0 && keyboard_poll_event(&k)) {
        LOCK();
        route_key(&k);
        UNLOCK();
    }
    mouse_event_t m;
    while (nwins > 0 && mouse_poll_event(&m)) {
        LOCK();
        route_mouse(&m);
        UNLOCK();
    }

    LOCK();
    frame_update();
    if (nwins > 0) {
        uint64_t sec = pit_get_millis() / 1000;
        if (sec != bar_sec) { bar_sec = sec; wm_draw(); need_present = 1; }
    }
    char launch[WM_TITLE_MAX];
    int do_launch = 0;
    if (have_launch) {
        for (int n = 0; n < WM_TITLE_MAX; n++) launch[n] = pending_launch[n];
        have_launch = 0;
        do_launch = 1;
    }
    UNLOCK();

    if (hooks && hooks->service) hooks->service();
    if (do_launch && launcher_fn) launcher_fn(launch);

    if (need_present) {
        need_present = 0;
        screen_present();
    }
}

int win_event_next(int task, win_event_t *out)
{
    if (!win_owns_any(task)) return -1;
    win_pump();

    LOCK();
    int got = 0;
    for (int k = 0; k < nwins && !got; k++) {
        win_t *w = &wins[order[k]];
        if (w->owner != task || w->qh == w->qt) continue;
        *out = w->q[w->qt];
        w->qt = (w->qt + 1) & (WIN_QUEUE_SIZE - 1);
        got = 1;
    }
    UNLOCK();
    return got;
}

int win_count(void) { return nwins; }

int win_owns_any(int task)
{
    LOCK();
    int yes = 0;
    for (int i = 0; i < WIN_MAX; i++) if (wins[i].used && wins[i].owner == task) { yes = 1; break; }
    UNLOCK();
    return yes;
}

int win_pixel_rect(int task, uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h)
{
    LOCK();
    int found = 0;
    for (int k = 0; k < nwins; k++) {
        win_t *win = &wins[order[k]];
        if (win->owner != task) continue;
        wm_rect_t c;
        int vis = content_of(order[k], &c);
        *x = (uint32_t)(vis ? c.x : win->rx) * CELL_W;
        *y = (uint32_t)(vis ? c.y : win->ry) * CELL_H;
        *w = win->cols * CELL_W;
        *h = win->rows * CELL_H;
        found = 1;
        break;
    }
    UNLOCK();
    return found;
}
