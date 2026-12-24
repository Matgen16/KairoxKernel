#include "wm.h"

#pragma GCC optimize ("O2", "no-tree-vectorize", "no-tree-slp-vectorize", "no-tree-loop-distribute-patterns")
#pragma GCC target ("general-regs-only")

#define BORDER_DIM    0x555555u
#define BORDER_FOCUS  0x55FFFFu
#define TITLE_FG      0xAAAAAAu
#define TITLE_BG      0x303030u
#define TITLE_FOCUS_FG 0x000000u
#define TITLE_FOCUS_BG 0x55FFFFu
#define BAR_FG        0xAAAAAAu
#define BAR_BG        0x202020u
#define BAR_DIM       0x777777u
#define BAR_HOT       0xFFFFFFu

#define NODE_MAX      (2 * WM_MAX_WIN)
#define LEAF_W        (WM_MIN_COLS + 2)
#define LEAF_H        (WM_MIN_ROWS + 2)
#define RATIO_STEP_COLS 2
#define RATIO_STEP_ROWS 1
#define BAR_ITEMS     (WM_WORKSPACES + WM_MAX_LAUNCH)

typedef struct {
    int used;
    int parent, a, b;
    int id;
    int split;
    int ratio;
    wm_rect_t r;
} node_t;

typedef struct {
    int used;
    int ws;
    int node;
    char title[WM_TITLE_MAX];
    wm_rect_t outer, content;
} wmwin_t;

typedef struct { int root, focus; } space_t;

typedef struct { int x0, x1, kind, index; } bar_item_t;

static node_t   nodes[NODE_MAX];
static wmwin_t  wins[WM_MAX_WIN];
static space_t  spaces[WM_WORKSPACES];
static int      cur_ws = 0;
static int      scr_cols = 0, scr_rows = 0, work_h = 0;
static int      next_split = -1;
static int      dirty = 1, host_pending = 0;

static wm_status_t status;
static wm_ops_t    ops;
static char        launchers[WM_MAX_LAUNCH][WM_TITLE_MAX];
static int         nlaunch = 0;

static int drag_node = -1, drag_off = 0, swallow = 0;

static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }

static void scopy(char *dst, const char *src, int max)
{
    int n = 0;
    if (src) while (n + 1 < max && src[n]) { dst[n] = src[n]; n++; }
    dst[n] = 0;
}

static int seq(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

void wm_init(int cols, int rows)
{
    for (int i = 0; i < NODE_MAX; i++) nodes[i].used = 0;
    for (int i = 0; i < WM_MAX_WIN; i++) wins[i].used = 0;
    for (int i = 0; i < WM_WORKSPACES; i++) { spaces[i].root = -1; spaces[i].focus = -1; }
    cur_ws = 0;
    scr_cols = cols;
    scr_rows = rows;
    work_h = rows - 1;
    next_split = -1;
    drag_node = -1;
    swallow = 0;
    dirty = 1;
    host_pending = 1;
}

void wm_set_status(const wm_status_t *s)
{
    if (s) status = *s;
    else { status.mem_percent = 0; status.cpu_percent = 0; status.net_ip = 0; status.clock_now = 0; }
}

void wm_set_ops(const wm_ops_t *o)
{
    if (o) ops = *o;
    else { ops.close_request = 0; ops.launch_request = 0; }
}

void wm_clear_launchers(void) { nlaunch = 0; }

int wm_add_launcher(const char *name)
{
    if (!name || !name[0] || nlaunch >= WM_MAX_LAUNCH) return -1;
    scopy(launchers[nlaunch], name, WM_TITLE_MAX);
    return nlaunch++;
}

static int alloc_node(void)
{
    for (int i = 0; i < NODE_MAX; i++) {
        if (!nodes[i].used) {
            node_t *n = &nodes[i];
            n->used = 1; n->parent = n->a = n->b = -1; n->id = -1;
            n->split = WM_SPLIT_COLS; n->ratio = 500;
            n->r.x = n->r.y = n->r.w = n->r.h = 0;
            return i;
        }
    }
    return -1;
}

static void free_node(int i) { nodes[i].used = 0; }

static int min_w(int n)
{
    node_t *t = &nodes[n];
    if (t->a < 0) return LEAF_W;
    if (t->split == WM_SPLIT_COLS) return min_w(t->a) + min_w(t->b);
    return imax(min_w(t->a), min_w(t->b));
}

static int min_h(int n)
{
    node_t *t = &nodes[n];
    if (t->a < 0) return LEAF_H;
    if (t->split == WM_SPLIT_ROWS) return min_h(t->a) + min_h(t->b);
    return imax(min_h(t->a), min_h(t->b));
}

static int fits(int w)
{
    int r = spaces[w].root;
    if (r < 0) return 1;
    return min_w(r) <= scr_cols && min_h(r) <= work_h;
}

static int leftmost_node(int n)
{
    while (nodes[n].a >= 0) n = nodes[n].a;
    return n;
}

static void layout_node(int n, wm_rect_t r)
{
    node_t *t = &nodes[n];
    t->r = r;
    if (t->a < 0) return;

    int cols = (t->split == WM_SPLIT_COLS);
    int L  = cols ? r.w : r.h;
    int mA = cols ? min_w(t->a) : min_h(t->a);
    int mB = cols ? min_w(t->b) : min_h(t->b);
    int first = (L * t->ratio + 500) / 1000;
    if (L >= mA + mB) {
        int f = first;
        if (f < mA) f = mA;
        if (f > L - mB) f = L - mB;
        if (f != first && L > 0) t->ratio = (f * 1000 + L / 2) / L;
        first = f;
    } else {
        first = L * mA / (mA + mB);
    }

    wm_rect_t ra = r, rb = r;
    if (cols) { ra.w = first; rb.x = r.x + first; rb.w = r.w - first; }
    else      { ra.h = first; rb.y = r.y + first; rb.h = r.h - first; }
    layout_node(t->a, ra);
    layout_node(t->b, rb);
}

void wm_layout(void)
{
    if (scr_cols <= 0) return;
    for (int w = 0; w < WM_WORKSPACES; w++) {
        if (spaces[w].root >= 0) {
            wm_rect_t all = { 0, 0, scr_cols, work_h };
            layout_node(spaces[w].root, all);
        }
    }
    for (int i = 0; i < WM_MAX_WIN; i++) {
        if (!wins[i].used) continue;
        wm_rect_t o = nodes[wins[i].node].r;
        wins[i].outer = o;
        wins[i].content.x = o.x + 1;
        wins[i].content.y = o.y + 1;
        wins[i].content.w = imax(o.w - 2, 0);
        wins[i].content.h = imax(o.h - 2, 0);
    }
    dirty = 0;
    host_pending = 0;
}

static void ensure_layout(void)
{
    if (dirty) { wm_layout(); host_pending = 1; }
}

int wm_dirty(void) { return dirty || host_pending; }

int wm_outer_rect(int id, wm_rect_t *r)
{
    if (id < 0 || id >= WM_MAX_WIN || !wins[id].used) return -1;
    ensure_layout();
    *r = wins[id].outer;
    return 0;
}

int wm_content_rect(int id, wm_rect_t *r)
{
    if (id < 0 || id >= WM_MAX_WIN || !wins[id].used) return -1;
    ensure_layout();
    *r = wins[id].content;
    return 0;
}

int wm_visible(int id)
{
    return id >= 0 && id < WM_MAX_WIN && wins[id].used && wins[id].ws == cur_ws;
}

int wm_has_window(int id) { return id >= 0 && id < WM_MAX_WIN && wins[id].used; }

void wm_set_title(int id, const char *title)
{
    if (!wm_has_window(id)) return;
    scopy(wins[id].title, title, WM_TITLE_MAX);
    dirty = 1;
}

static int split_attach(int w, int leaf, int pref)
{
    space_t *sp = &spaces[w];
    if (sp->root < 0) {
        sp->root = leaf;
        nodes[leaf].parent = -1;
        if (!fits(w)) { sp->root = -1; return -1; }
        return 0;
    }

    int tgt = (sp->focus >= 0 && wins[sp->focus].used) ? wins[sp->focus].node : leftmost_node(sp->root);
    wm_rect_t tr = nodes[tgt].r;
    int dir0 = pref >= 0 ? pref : (tr.w >= 2 * tr.h ? WM_SPLIT_COLS : WM_SPLIT_ROWS);

    for (int k = 0; k < 2; k++) {
        int dir = k == 0 ? dir0 : 1 - dir0;
        int p = alloc_node();
        if (p < 0) return -1;
        node_t *P = &nodes[p];
        int gp = nodes[tgt].parent;
        P->parent = gp; P->a = tgt; P->b = leaf; P->split = dir; P->ratio = 500;
        if (gp < 0) sp->root = p;
        else if (nodes[gp].a == tgt) nodes[gp].a = p;
        else nodes[gp].b = p;
        nodes[tgt].parent = p;
        nodes[leaf].parent = p;
        if (fits(w)) return 0;

        if (gp < 0) sp->root = tgt;
        else if (nodes[gp].a == p) nodes[gp].a = tgt;
        else nodes[gp].b = tgt;
        nodes[tgt].parent = gp;
        nodes[leaf].parent = -1;
        free_node(p);
    }
    return -1;
}

static int detach_leaf(int w, int n)
{
    space_t *sp = &spaces[w];
    int p = nodes[n].parent;
    if (p < 0) {
        sp->root = -1;
        free_node(n);
        return -1;
    }
    int sib = (nodes[p].a == n) ? nodes[p].b : nodes[p].a;
    int gp = nodes[p].parent;
    nodes[sib].parent = gp;
    if (gp < 0) sp->root = sib;
    else if (nodes[gp].a == p) nodes[gp].a = sib;
    else nodes[gp].b = sib;
    int repl = nodes[leftmost_node(sib)].id;
    free_node(n);
    free_node(p);
    return repl;
}

int wm_add_window(int id, const char *title)
{
    if (id < 0 || id >= WM_MAX_WIN || wins[id].used || scr_cols <= 0) return -1;
    ensure_layout();
    int leaf = alloc_node();
    if (leaf < 0) return -1;
    nodes[leaf].id = id;
    int pref = next_split;
    next_split = -1;
    if (split_attach(cur_ws, leaf, pref) != 0) { free_node(leaf); return -1; }
    wins[id].used = 1;
    wins[id].ws = cur_ws;
    wins[id].node = leaf;
    scopy(wins[id].title, title, WM_TITLE_MAX);
    spaces[cur_ws].focus = id;
    dirty = 1;
    ensure_layout();
    return 0;
}

int wm_remove_window(int id)
{
    if (!wm_has_window(id)) return -1;
    int w = wins[id].ws;
    int repl = detach_leaf(w, wins[id].node);
    wins[id].used = 0;
    if (spaces[w].focus == id) spaces[w].focus = repl;
    if (drag_node >= 0 && !nodes[drag_node].used) { drag_node = -1; swallow = 0; }
    dirty = 1;
    return 0;
}

int wm_focused(void) { return spaces[cur_ws].focus; }

int wm_workspace(void) { return cur_ws; }

int wm_workspace_of(int id) { return wm_has_window(id) ? wins[id].ws : -1; }

int wm_ws_count(int w)
{
    int n = 0;
    if (w < 0 || w >= WM_WORKSPACES) return 0;
    for (int i = 0; i < WM_MAX_WIN; i++) if (wins[i].used && wins[i].ws == w) n++;
    return n;
}

void wm_switch_workspace(int w)
{
    if (w < 0 || w >= WM_WORKSPACES || w == cur_ws) return;
    cur_ws = w;
    drag_node = -1;
    dirty = 1;
}

void wm_set_focus(int id)
{
    if (!wm_has_window(id)) return;
    if (wins[id].ws != cur_ws) wm_switch_workspace(wins[id].ws);
    if (spaces[cur_ws].focus != id) { spaces[cur_ws].focus = id; dirty = 1; }
}

static int collect_leaves(int n, int *out, int cnt)
{
    if (nodes[n].a < 0) { out[cnt++] = nodes[n].id; return cnt; }
    cnt = collect_leaves(nodes[n].a, out, cnt);
    return collect_leaves(nodes[n].b, out, cnt);
}

void wm_focus_next(void)
{
    int root = spaces[cur_ws].root;
    if (root < 0) return;
    int ids[WM_MAX_WIN];
    int n = collect_leaves(root, ids, 0);
    if (n < 2) return;
    int f = spaces[cur_ws].focus;
    for (int k = 0; k < n; k++) {
        if (ids[k] == f) { wm_set_focus(ids[(k + 1) % n]); return; }
    }
    wm_set_focus(ids[0]);
}

static int neighbour(wm_dir_t d)
{
    int root = spaces[cur_ws].root, f = spaces[cur_ws].focus;
    if (root < 0 || f < 0) return -1;
    ensure_layout();
    wm_rect_t a = wins[f].outer;
    int ids[WM_MAX_WIN];
    int n = collect_leaves(root, ids, 0);
    int best = -1, best_dist = 0, best_ov = 0;
    for (int k = 0; k < n; k++) {
        int id = ids[k];
        if (id == f) continue;
        wm_rect_t b = wins[id].outer;
        int dist, ov;
        switch (d) {
        case WM_DIR_LEFT:  dist = a.x - (b.x + b.w); ov = imin(a.y + a.h, b.y + b.h) - imax(a.y, b.y); break;
        case WM_DIR_RIGHT: dist = b.x - (a.x + a.w); ov = imin(a.y + a.h, b.y + b.h) - imax(a.y, b.y); break;
        case WM_DIR_UP:    dist = a.y - (b.y + b.h); ov = imin(a.x + a.w, b.x + b.w) - imax(a.x, b.x); break;
        default:           dist = b.y - (a.y + a.h); ov = imin(a.x + a.w, b.x + b.w) - imax(a.x, b.x); break;
        }
        if (dist < 0 || ov <= 0) continue;
        if (best < 0 || dist < best_dist || (dist == best_dist && ov > best_ov)) {
            best = id; best_dist = dist; best_ov = ov;
        }
    }
    return best;
}

void wm_focus_dir(wm_dir_t d)
{
    int n = neighbour(d);
    if (n >= 0) wm_set_focus(n);
}

void wm_swap_dir(wm_dir_t d)
{
    int f = spaces[cur_ws].focus;
    int o = neighbour(d);
    if (f < 0 || o < 0) return;
    int nf = wins[f].node, no = wins[o].node;
    nodes[nf].id = o;
    nodes[no].id = f;
    wins[f].node = no;
    wins[o].node = nf;
    dirty = 1;
}

static void set_first(int n, int first)
{
    node_t *t = &nodes[n];
    int cols = (t->split == WM_SPLIT_COLS);
    int L  = cols ? t->r.w : t->r.h;
    int mA = cols ? min_w(t->a) : min_h(t->a);
    int mB = cols ? min_w(t->b) : min_h(t->b);
    if (L < mA + mB || L <= 0) return;
    if (first < mA) first = mA;
    if (first > L - mB) first = L - mB;
    int ratio = (first * 1000 + L / 2) / L;
    if (ratio != t->ratio) { t->ratio = ratio; dirty = 1; }
}

void wm_resize_dir(wm_dir_t d, int cells)
{
    int f = spaces[cur_ws].focus;
    if (f < 0) return;
    ensure_layout();
    int axis = (d == WM_DIR_LEFT || d == WM_DIR_RIGHT) ? WM_SPLIT_COLS : WM_SPLIT_ROWS;
    int grow = (d == WM_DIR_RIGHT || d == WM_DIR_DOWN);
    int n = nodes[wins[f].node].parent;
    while (n >= 0 && nodes[n].split != axis) n = nodes[n].parent;
    if (n < 0) return;
    int cur = axis == WM_SPLIT_COLS ? nodes[nodes[n].a].r.w : nodes[nodes[n].a].r.h;
    set_first(n, cur + (grow ? cells : -cells));
}

void wm_set_next_split(wm_split_t s) { next_split = (int)s; }

void wm_move_to_workspace(int id, int w)
{
    if (!wm_has_window(id) || w < 0 || w >= WM_WORKSPACES || wins[id].ws == w) return;
    ensure_layout();
    int leaf = alloc_node();
    if (leaf < 0) return;
    nodes[leaf].id = id;
    if (split_attach(w, leaf, -1) != 0) { free_node(leaf); return; }
    int from = wins[id].ws;
    int repl = detach_leaf(from, wins[id].node);
    if (spaces[from].focus == id) spaces[from].focus = repl;
    wins[id].ws = w;
    wins[id].node = leaf;
    spaces[w].focus = id;
    dirty = 1;
}

enum { C_NEXT, C_CLOSE, C_SPLIT_COLS, C_SPLIT_ROWS, C_FOCUS, C_RESIZE, C_SWAP, C_WS, C_MOVE };

typedef struct { uint16_t key; uint8_t mods; uint8_t cmd; uint8_t arg; uint8_t repeat_ok; } binding_t;

#define A  MOD_ALT
#define AS (MOD_ALT | MOD_SHIFT)
#define AC (MOD_ALT | MOD_CTRL)

static const binding_t bindings[] = {
    { KEY_TAB,   A,  C_NEXT,       0,            0 },
    { 'w',       A,  C_CLOSE,      0,            0 },
    { 'h',       A,  C_SPLIT_COLS, 0,            0 },
    { 'v',       A,  C_SPLIT_ROWS, 0,            0 },

    { KEY_LEFT,  A,  C_FOCUS, WM_DIR_LEFT,  0 }, { KEY_RIGHT, A,  C_FOCUS, WM_DIR_RIGHT, 0 },
    { KEY_UP,    A,  C_FOCUS, WM_DIR_UP,    0 }, { KEY_DOWN,  A,  C_FOCUS, WM_DIR_DOWN,  0 },

    { KEY_LEFT,  AS, C_RESIZE, WM_DIR_LEFT, 1 }, { KEY_RIGHT, AS, C_RESIZE, WM_DIR_RIGHT, 1 },
    { KEY_UP,    AS, C_RESIZE, WM_DIR_UP,   1 }, { KEY_DOWN,  AS, C_RESIZE, WM_DIR_DOWN,  1 },

    { KEY_LEFT,  AC, C_SWAP,   WM_DIR_LEFT, 0 }, { KEY_RIGHT, AC, C_SWAP,   WM_DIR_RIGHT, 0 },
    { KEY_UP,    AC, C_SWAP,   WM_DIR_UP,   0 }, { KEY_DOWN,  AC, C_SWAP,   WM_DIR_DOWN,  0 },

    { '1', A, C_WS, 0, 0 }, { '2', A, C_WS, 1, 0 }, { '3', A, C_WS, 2, 0 }, { '4', A, C_WS, 3, 0 },
    { '1', AS, C_MOVE, 0, 0 }, { '2', AS, C_MOVE, 1, 0 }, { '3', AS, C_MOVE, 2, 0 }, { '4', AS, C_MOVE, 3, 0 },
};

int wm_key(const key_event_t *k)
{
    if (!k || !(k->mods & MOD_ALT)) return 0;
    uint8_t mods = k->mods & (MOD_SHIFT | MOD_CTRL | MOD_ALT);
    for (unsigned i = 0; i < sizeof bindings / sizeof bindings[0]; i++) {
        const binding_t *b = &bindings[i];
        if (b->key != k->key || b->mods != mods) continue;
        if (!k->pressed) return 1;
        if (k->repeat && !b->repeat_ok) return 1;
        switch (b->cmd) {
        case C_NEXT:       wm_focus_next(); break;
        case C_CLOSE: {
            int f = spaces[cur_ws].focus;
            if (f >= 0 && ops.close_request) ops.close_request(f);
            break;
        }
        case C_SPLIT_COLS: wm_set_next_split(WM_SPLIT_COLS); break;
        case C_SPLIT_ROWS: wm_set_next_split(WM_SPLIT_ROWS); break;
        case C_FOCUS:      wm_focus_dir((wm_dir_t)b->arg); break;
        case C_RESIZE:     wm_resize_dir((wm_dir_t)b->arg, (b->arg <= WM_DIR_RIGHT) ? RATIO_STEP_COLS : RATIO_STEP_ROWS); break;
        case C_SWAP:       wm_swap_dir((wm_dir_t)b->arg); break;
        case C_WS:         wm_switch_workspace(b->arg); break;
        case C_MOVE: {
            int f = spaces[cur_ws].focus;
            if (f >= 0) wm_move_to_workspace(f, b->arg);
            break;
        }
        }
        return 1;
    }
    return 0;
}

#undef A
#undef AS
#undef AC

static bar_item_t bar[BAR_ITEMS];
static int nbar = 0, bar_left_end = 0;

static int launcher_window(int idx)
{
    for (int i = 0; i < WM_MAX_WIN; i++)
        if (wins[i].used && seq(wins[i].title, launchers[idx])) return i;
    return -1;
}

static int str_len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void bar_layout(void)
{
    nbar = 0;
    int x = 1;
    for (int w = 0; w < WM_WORKSPACES; w++) {
        bar[nbar].x0 = x; bar[nbar].x1 = x + 3; bar[nbar].kind = WM_BAR_WS; bar[nbar].index = w; nbar++;
        x += 3;
    }
    x += 1;
    for (int l = 0; l < nlaunch; l++) {
        int len = str_len(launchers[l]) + 3;
        bar[nbar].x0 = x; bar[nbar].x1 = x + len; bar[nbar].kind = WM_BAR_LAUNCH; bar[nbar].index = l; nbar++;
        x += len + 1;
    }
    bar_left_end = x;
}

wm_bar_kind_t wm_bar_hit(int col, int *index)
{
    bar_layout();
    for (int i = 0; i < nbar; i++) {
        if (col >= bar[i].x0 && col < bar[i].x1) {
            if (index) *index = bar[i].index;
            return (wm_bar_kind_t)bar[i].kind;
        }
    }
    return WM_BAR_NONE;
}

static void activate_launcher(int idx)
{
    int id = launcher_window(idx);
    if (id >= 0) wm_set_focus(id);
    else if (ops.launch_request) ops.launch_request(launchers[idx]);
}

typedef struct { char s[96]; int n; } sb_t;
static void sb_str(sb_t *b, const char *s) { while (*s && b->n + 1 < (int)sizeof b->s) b->s[b->n++] = *s++; b->s[b->n] = 0; }
static void sb_int(sb_t *b, int v)
{
    char t[12]; int n = 0;
    if (v < 0) v = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 11);
    while (n) { if (b->n + 1 < (int)sizeof b->s) b->s[b->n++] = t[--n]; else n--; }
    b->s[b->n] = 0;
}

static void draw_bar(void)
{
    int row = scr_rows - 1;
    if (row < 0) return;
    screen_fill((uint32_t)row, 0, 1, (uint32_t)scr_cols, cell_make(' ', BAR_FG, BAR_BG, 0));
    bar_layout();

    for (int i = 0; i < nbar; i++) {
        if (bar[i].kind == WM_BAR_WS) {
            int w = bar[i].index;
            char txt[4] = { ' ', (char)('1' + w), ' ', 0 };
            if (w == cur_ws)               screen_puts((uint32_t)row, (uint32_t)bar[i].x0, txt, TITLE_FOCUS_FG, TITLE_FOCUS_BG, STYLE_BOLD);
            else if (wm_ws_count(w) > 0)   screen_puts((uint32_t)row, (uint32_t)bar[i].x0, txt, BAR_HOT, BAR_BG, STYLE_BOLD);
            else                           screen_puts((uint32_t)row, (uint32_t)bar[i].x0, txt, BAR_DIM, BAR_BG, 0);
        } else {
            int l = bar[i].index;
            int running = launcher_window(l) >= 0;
            char txt[WM_TITLE_MAX + 4];
            int n = 0;
            txt[n++] = ' ';
            txt[n++] = running ? '*' : ' ';
            for (int k = 0; launchers[l][k] && n < WM_TITLE_MAX + 2; k++) txt[n++] = launchers[l][k];
            txt[n++] = ' ';
            txt[n] = 0;
            screen_puts((uint32_t)row, (uint32_t)bar[i].x0, txt, running ? BAR_HOT : BAR_FG, running ? 0x404040u : BAR_BG, running ? STYLE_BOLD : 0);
        }
    }

    char seg[4][40];
    int nseg = 0;
    {
        sb_t b = { {0}, 0 };
        sb_str(&b, "net ");
        const char *ip = status.net_ip ? status.net_ip() : 0;
        sb_str(&b, ip && ip[0] ? ip : "--");
        scopy(seg[nseg++], b.s, 40);
    }
    {
        sb_t b = { {0}, 0 };
        int m = status.mem_percent ? status.mem_percent() : -1;
        sb_str(&b, "mem ");
        if (m < 0) sb_str(&b, "--"); else { sb_int(&b, m); sb_str(&b, "%"); }
        scopy(seg[nseg++], b.s, 40);
    }
    {
        sb_t b = { {0}, 0 };
        int c = status.cpu_percent ? status.cpu_percent() : -1;
        sb_str(&b, "cpu ");
        if (c < 0) sb_str(&b, "--"); else { sb_int(&b, c); sb_str(&b, "%"); }
        scopy(seg[nseg++], b.s, 40);
    }
    {
        char clk[9] = { '-', '-', ':', '-', '-', ':', '-', '-', 0 };
        if (status.clock_now) status.clock_now(clk);
        scopy(seg[nseg++], clk, 40);
    }
    int first = 0;
    for (;;) {
        int total = 1;
        for (int i = first; i < nseg; i++) total += str_len(seg[i]) + 2;
        if (scr_cols - 1 - total >= bar_left_end || first >= nseg - 1) break;
        first++;
    }
    int total = 0;
    for (int i = first; i < nseg; i++) total += str_len(seg[i]) + 2;
    int x = scr_cols - 1 - total;
    for (int i = first; i < nseg; i++) {
        if (x >= bar_left_end)
            screen_puts((uint32_t)row, (uint32_t)x, seg[i], i == nseg - 1 ? BAR_HOT : BAR_FG, BAR_BG, 0);
        x += str_len(seg[i]) + 2;
    }
}

static void clip_utf8(char *out, int outsz, const char *s, int max)
{
    int n = 0, cps = 0;
    while (*s && cps < max) {
        unsigned char c = (unsigned char)*s;
        int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        if (n + len + 1 > outsz) break;
        for (int k = 0; k < len && *s; k++) out[n++] = *s++;
        cps++;
    }
    out[n] = 0;
}

static void draw_chrome(int id, int focused)
{
    wmwin_t *w = &wins[id];
    wm_rect_t o = w->outer;
    if (o.w < 4 || o.h < 2) return;
    uint32_t bg = theme_get()->bg;
    uint32_t bc = focused ? BORDER_FOCUS : BORDER_DIM;
    uint32_t tf = focused ? TITLE_FOCUS_FG : TITLE_FG;
    uint32_t tb = focused ? TITLE_FOCUS_BG : TITLE_BG;
    uint8_t  ts = focused ? STYLE_BOLD : 0;

    screen_fill((uint32_t)o.y, (uint32_t)o.x, 1, (uint32_t)o.w, cell_make(' ', tf, tb, 0));
    char buf[WM_TITLE_MAX * 4];
    clip_utf8(buf, sizeof buf, w->title, o.w - 6);
    screen_puts((uint32_t)o.y, (uint32_t)(o.x + 1), buf, tf, tb, ts);
    screen_puts((uint32_t)o.y, (uint32_t)(o.x + o.w - 4), "[x]", tf, tb, ts);

    for (int r = 1; r < o.h - 1; r++) {
        screen_put((uint32_t)(o.y + r), (uint32_t)o.x, cell_make(0x2502, bc, bg, 0));
        screen_put((uint32_t)(o.y + r), (uint32_t)(o.x + o.w - 1), cell_make(0x2502, bc, bg, 0));
    }
    if (o.h >= 2) {
        int by = o.y + o.h - 1;
        screen_fill((uint32_t)by, (uint32_t)o.x, 1, (uint32_t)o.w, cell_make(0x2500, bc, bg, 0));
        screen_put((uint32_t)by, (uint32_t)o.x, cell_make(0x2514, bc, bg, 0));
        screen_put((uint32_t)by, (uint32_t)(o.x + o.w - 1), cell_make(0x2518, bc, bg, 0));
    }
}

void wm_draw(void)
{
    ensure_layout();
    int f = spaces[cur_ws].focus;
    for (int i = 0; i < WM_MAX_WIN; i++)
        if (wins[i].used && wins[i].ws == cur_ws) draw_chrome(i, i == f);
    draw_bar();
}

static int window_at(int col, int row)
{
    for (int i = 0; i < WM_MAX_WIN; i++) {
        if (!wins[i].used || wins[i].ws != cur_ws) continue;
        wm_rect_t o = wins[i].outer;
        if (col >= o.x && col < o.x + o.w && row >= o.y && row < o.y + o.h) return i;
    }
    return -1;
}

static int divider_at(int col, int row, int *off)
{
    int root = spaces[cur_ws].root;
    if (root < 0) return -1;
    for (int n = 0; n < NODE_MAX; n++) {
        node_t *t = &nodes[n];
        if (!t->used || t->a < 0) continue;

        int top = n;
        while (nodes[top].parent >= 0) top = nodes[top].parent;
        if (top != root) continue;
        if (t->split == WM_SPLIT_COLS) {
            int b = nodes[t->a].r.x + nodes[t->a].r.w;
            if ((col == b - 1 || col == b) && row >= t->r.y && row < t->r.y + t->r.h) { *off = col - b; return n; }
        } else {
            int b = nodes[t->a].r.y + nodes[t->a].r.h;
            if (row == b - 1 && col >= t->r.x && col < t->r.x + t->r.w) { *off = -1; return n; }
        }
    }
    return -1;
}

int wm_dragging(void) { return drag_node >= 0; }

int wm_mouse(const mouse_event_t *m, int col, int row)
{
    if (scr_cols <= 0) return 0;
    ensure_layout();

    int press = (m->type == MOUSE_EV_BUTTON) && (m->changed & MOUSE_BTN_LEFT) && (m->buttons & MOUSE_BTN_LEFT);

    if (press) {
        if (row == scr_rows - 1) {
            int idx = 0;
            wm_bar_kind_t k = wm_bar_hit(col, &idx);
            if (k == WM_BAR_WS) wm_switch_workspace(idx);
            else if (k == WM_BAR_LAUNCH) activate_launcher(idx);
            swallow = 1;
            return 1;
        }
        int off = 0;
        int dn = divider_at(col, row, &off);
        if (dn >= 0) { drag_node = dn; drag_off = off; swallow = 1; return 1; }

        int id = window_at(col, row);
        if (id >= 0) {
            wm_rect_t c = wins[id].content;
            int inside = col >= c.x && col < c.x + c.w && row >= c.y && row < c.y + c.h;
            if (inside) return 0;
            wm_set_focus(id);
            wm_rect_t o = wins[id].outer;
            if (row == o.y && col >= o.x + o.w - 4 && col <= o.x + o.w - 2 && ops.close_request) ops.close_request(id);
            swallow = 1;
            return 1;
        }
        return 0;
    }

    if (drag_node >= 0) {
        if (m->type == MOUSE_EV_BUTTON && m->buttons == 0) { drag_node = -1; swallow = 0; return 1; }
        if (m->type == MOUSE_EV_MOVE && (m->buttons & MOUSE_BTN_LEFT)) {
            node_t *t = &nodes[drag_node];
            int pos = (t->split == WM_SPLIT_COLS) ? col : row;
            int origin = (t->split == WM_SPLIT_COLS) ? t->r.x : t->r.y;
            set_first(drag_node, pos - drag_off - origin);
        }
        return 1;
    }

    if (swallow) {
        if (m->type == MOUSE_EV_BUTTON && m->buttons == 0) swallow = 0;
        return 1;
    }
    return 0;
}
