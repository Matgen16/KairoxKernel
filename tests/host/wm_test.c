#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "wm.h"
#include "screen.h"
#include "glyph.h"
#include "gfx.h"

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
    for (int r = 0; r < 16; r++) for (int c = 0; c < 8; c++) fb[(y + r) * FW + x + c] = (rows[r] & (0x80 >> c)) ? fg : bg;
}

static int f_mem = 42, f_cpu = 7;
static const char *f_ip = "10.0.2.15";
static int  g_mem(void) { return f_mem; }
static int  g_cpu(void) { return f_cpu; }
static const char *g_ip(void) { return f_ip; }
static void g_clock(char out[9]) { memcpy(out, "12:34:56", 9); }

static int closes[16], nclose = 0;
static char launched[WM_TITLE_MAX]; static int nlaunch = 0;
static void on_close(int id) { if (nclose < 16) closes[nclose++] = id; }
static void on_launch(const char *n) { strncpy(launched, n, WM_TITLE_MAX - 1); nlaunch++; }

#define SC 80
#define SR 25
#define WORK (SR - 1)

static void fresh(void)
{
    wm_init(SC, SR);
    wm_set_status(&(wm_status_t){ g_mem, g_cpu, g_ip, g_clock });
    wm_set_ops(&(wm_ops_t){ on_close, on_launch });
    wm_clear_launchers();
    nclose = nlaunch = 0;
    launched[0] = 0;
}

static key_event_t K(uint16_t key, uint8_t mods, int pressed, int repeat)
{
    key_event_t e; memset(&e, 0, sizeof e);
    e.key = key; e.mods = mods; e.pressed = (uint8_t)pressed; e.repeat = (uint8_t)repeat;
    return e;
}
static int cmd(uint16_t key, uint8_t mods) { key_event_t e = K(key, mods, 1, 0); return wm_key(&e); }

static mouse_event_t M(int type, int col, int row, uint8_t buttons, uint8_t changed)
{
    mouse_event_t e; memset(&e, 0, sizeof e);
    e.type = (uint8_t)type; e.x = (int16_t)(col * 8 + 3); e.y = (int16_t)(row * 16 + 5);
    e.buttons = buttons; e.changed = changed;
    return e;
}
static int mpress(int col, int row)   { mouse_event_t e = M(MOUSE_EV_BUTTON, col, row, MOUSE_BTN_LEFT, MOUSE_BTN_LEFT); return wm_mouse(&e, col, row); }
static int mmove(int col, int row)    { mouse_event_t e = M(MOUSE_EV_MOVE, col, row, MOUSE_BTN_LEFT, 0); return wm_mouse(&e, col, row); }
static int mrelease(int col, int row) { mouse_event_t e = M(MOUSE_EV_BUTTON, col, row, 0, MOUSE_BTN_LEFT); return wm_mouse(&e, col, row); }
static int mhover(int col, int row)   { mouse_event_t e = M(MOUSE_EV_MOVE, col, row, 0, 0); return wm_mouse(&e, col, row); }

static int tiles_exactly(void)
{
    static int owner[SR][SC];
    for (int r = 0; r < SR; r++) for (int c = 0; c < SC; c++) owner[r][c] = -1;
    int n = 0;
    wm_layout();
    for (int id = 0; id < WM_MAX_WIN; id++) {
        if (!wm_visible(id)) continue;
        wm_rect_t o, c;
        if (wm_outer_rect(id, &o) != 0 || wm_content_rect(id, &c) != 0) return 0;
        if (c.w < WM_MIN_COLS || c.h < WM_MIN_ROWS) return 0;
        if (c.x != o.x + 1 || c.y != o.y + 1 || c.w != o.w - 2 || c.h != o.h - 2) return 0;
        if (o.x < 0 || o.y < 0 || o.x + o.w > SC || o.y + o.h > WORK) return 0;
        for (int r = o.y; r < o.y + o.h; r++)
            for (int cc = o.x; cc < o.x + o.w; cc++) { if (owner[r][cc] != -1) return 0; owner[r][cc] = id; }
        n++;
    }
    for (int r = 0; r < WORK; r++) for (int c = 0; c < SC; c++) if (n > 0 && owner[r][c] == -1) return 0;
    return 1;
}

static char *row_text(int r, char *out)
{
    for (int c = 0; c < SC; c++) { uint32_t cp = screen_get((uint32_t)r, (uint32_t)c).cp; out[c] = (cp >= 0x20 && cp < 0x7F) ? (char)cp : (cp == 0x2502 ? '|' : cp == 0x2500 ? '-' : (cp == 0x2514 || cp == 0x2518) ? '+' : '?'); }
    out[SC] = 0;
    return out;
}

static void paint(void)
{
    screen_clear(cell_make(' ', 0xAAAAAA, 0, 0));
    wm_draw();
}

int main(void)
{
    CHECK(screen_init());
    CHECK(screen_cols() == SC && screen_rows() == SR);

    printf("split tree: one, two, three windows tile the work area\n");
    fresh();
    CHECK(wm_focused() == -1 && wm_add_window(0, "alpha") == 0);
    CHECK(tiles_exactly());
    wm_rect_t o; CHECK(wm_outer_rect(0, &o) == 0 && o.x == 0 && o.y == 0 && o.w == SC && o.h == WORK);
    CHECK(wm_add_window(0, "dup") == -1);
    CHECK(wm_add_window(1, "beta") == 0 && wm_focused() == 1);
    CHECK(tiles_exactly());
    wm_rect_t a, b; wm_outer_rect(0, &a); wm_outer_rect(1, &b);
    CHECK(a.x == 0 && a.w + b.w == SC && b.x == a.w && a.h == WORK && b.h == WORK);
    CHECK(wm_add_window(2, "gamma") == 0 && tiles_exactly());
    wm_rect_t c2; wm_outer_rect(2, &c2); wm_outer_rect(1, &b);
    CHECK(c2.h + b.h == WORK);

    printf("split direction set from the keyboard\n");
    fresh();
    wm_add_window(0, "a");
    cmd('v', MOD_ALT);
    wm_add_window(1, "b");
    wm_outer_rect(0, &a); wm_outer_rect(1, &b);
    CHECK(a.w == SC && b.w == SC && a.h + b.h == WORK && b.y == a.h && tiles_exactly());
    cmd('h', MOD_ALT);
    wm_add_window(2, "c");
    wm_outer_rect(1, &b); wm_outer_rect(2, &c2);
    CHECK(b.h == c2.h && b.w + c2.w == SC && tiles_exactly());

    printf("limits: refuses a window that cannot keep the minimum size\n");
    fresh();
    int added = 0;
    for (int i = 0; i < WM_MAX_WIN + 2; i++) if (wm_add_window(i, "w") == 0) { added++; CHECK(tiles_exactly()); }
    CHECK(added >= 4 && added <= WM_MAX_WIN);
    CHECK(wm_add_window(WM_MAX_WIN + 3, "x") == -1);

    printf("close: the neighbour takes the space, focus moves, no gaps\n");
    fresh();
    wm_add_window(0, "a"); wm_add_window(1, "b"); wm_add_window(2, "c");
    CHECK(wm_remove_window(1) == 0 && !wm_has_window(1) && tiles_exactly());
    CHECK(wm_focused() >= 0 && wm_has_window(wm_focused()));
    CHECK(wm_remove_window(1) == -1);
    wm_remove_window(2); CHECK(tiles_exactly());
    wm_outer_rect(0, &a); CHECK(a.w == SC && a.h == WORK);
    wm_remove_window(0);
    CHECK(wm_focused() == -1 && wm_ws_count(0) == 0);
    for (int round = 0; round < 3; round++) {
        for (int i = 0; i < 5; i++) wm_add_window(i, "w");
        CHECK(tiles_exactly());
        for (int i = 4; i >= 0; i -= 2) { wm_remove_window(i); CHECK(tiles_exactly()); }
        for (int i = 0; i < 5; i++) wm_remove_window(i);
        CHECK(wm_focused() == -1);
    }

    printf("focus: next, directional\n");
    fresh();
    wm_add_window(0, "left"); wm_add_window(1, "right");
    CHECK(wm_focused() == 1);
    cmd(KEY_LEFT, MOD_ALT);  CHECK(wm_focused() == 0);
    cmd(KEY_LEFT, MOD_ALT);  CHECK(wm_focused() == 0);
    cmd(KEY_RIGHT, MOD_ALT); CHECK(wm_focused() == 1);
    cmd(KEY_TAB, MOD_ALT);   CHECK(wm_focused() == 0);
    cmd(KEY_TAB, MOD_ALT);   CHECK(wm_focused() == 1);
    wm_set_focus(0);         CHECK(wm_focused() == 0);

    printf("swap and resize by keyboard\n");
    wm_outer_rect(0, &a); wm_outer_rect(1, &b);
    int a_w = a.w;
    cmd(KEY_RIGHT, MOD_ALT | MOD_CTRL);
    wm_outer_rect(0, &a); wm_outer_rect(1, &b);
    CHECK(a.x > b.x && wm_focused() == 0 && tiles_exactly());
    cmd(KEY_LEFT, MOD_ALT | MOD_CTRL);
    wm_outer_rect(0, &a);
    CHECK(a.x == 0 && a.w == a_w);
    cmd(KEY_RIGHT, MOD_ALT | MOD_SHIFT);
    wm_outer_rect(0, &a);
    CHECK(a.w > a_w && tiles_exactly());
    for (int i = 0; i < 100; i++) cmd(KEY_RIGHT, MOD_ALT | MOD_SHIFT);
    wm_outer_rect(1, &b); wm_content_rect(1, &c2);
    CHECK(c2.w >= WM_MIN_COLS && tiles_exactly());
    for (int i = 0; i < 200; i++) cmd(KEY_LEFT, MOD_ALT | MOD_SHIFT);
    wm_content_rect(0, &c2);
    CHECK(c2.w >= WM_MIN_COLS && tiles_exactly());

    printf("binding table: exact modifiers, releases swallowed, repeats only where allowed\n");
    fresh();
    wm_add_window(0, "a"); wm_add_window(1, "b");
    CHECK(cmd('x', MOD_ALT) == 0 && cmd('h', 0) == 0 && cmd(KEY_LEFT, 0) == 0);
    CHECK(cmd(KEY_TAB, MOD_ALT | MOD_CAPS) == 1);
    { key_event_t up = K(KEY_TAB, MOD_ALT, 0, 0); CHECK(wm_key(&up) == 1); }
    { int f = wm_focused(); key_event_t rep = K(KEY_TAB, MOD_ALT, 1, 1); CHECK(wm_key(&rep) == 1 && wm_focused() == f); }
    { key_event_t rep = K(KEY_RIGHT, MOD_ALT | MOD_SHIFT, 1, 1); CHECK(wm_key(&rep) == 1); }
    CHECK(cmd('w', MOD_ALT) == 1 && nclose == 1 && closes[0] == wm_focused());
    CHECK(wm_has_window(wm_focused()));

    printf("workspaces: separate trees, move, switch\n");
    fresh();
    wm_add_window(0, "a"); wm_add_window(1, "b");
    CHECK(wm_workspace() == 0 && wm_ws_count(0) == 2);
    cmd('2', MOD_ALT);
    CHECK(wm_workspace() == 1 && wm_focused() == -1 && !wm_visible(0) && !wm_visible(1));
    wm_add_window(2, "c");
    wm_outer_rect(2, &a); CHECK(a.w == SC && a.h == WORK && wm_workspace_of(2) == 1 && tiles_exactly());
    cmd('1', MOD_ALT);
    CHECK(wm_workspace() == 0 && wm_visible(0) && !wm_visible(2) && tiles_exactly());
    cmd('1', MOD_ALT | MOD_SHIFT);
    CHECK(wm_ws_count(0) == 2);
    cmd('3', MOD_ALT | MOD_SHIFT);
    CHECK(wm_ws_count(0) == 1 && wm_ws_count(2) == 1 && wm_workspace_of(1) == 2 && tiles_exactly());
    wm_outer_rect(0, &a); CHECK(a.w == SC);
    wm_set_focus(1);
    CHECK(wm_workspace() == 2 && wm_focused() == 1);
    wm_switch_workspace(9); CHECK(wm_workspace() == 2);
    wm_switch_workspace(0);
    wm_remove_window(0);
    CHECK(wm_ws_count(0) == 0 && wm_focused() == -1);

    printf("dirty flag: layout runs once per frame\n");
    fresh();
    wm_add_window(0, "a");
    CHECK(wm_dirty());
    wm_layout(); CHECK(!wm_dirty());
    cmd('h', MOD_ALT); CHECK(!wm_dirty());
    wm_add_window(1, "b"); CHECK(wm_dirty());
    wm_layout(); CHECK(!wm_dirty());
    wm_set_title(1, "renamed"); CHECK(wm_dirty());
    wm_layout();

    printf("chrome: title strip, border, focus look, name clipping\n");
    fresh();
    wm_add_window(0, "alpha"); wm_add_window(1, "beta");
    wm_layout(); paint();
    char t[SC + 1];
    row_text(0, t);
    CHECK(strncmp(t + 1, "alpha", 5) == 0 && strncmp(t + SC / 2 + 1, "beta", 4) == 0);
    CHECK(strncmp(t + SC / 2 - 4, "[x]", 3) == 0 && strncmp(t + SC - 4, "[x]", 3) == 0);
    row_text(WORK - 1, t);
    CHECK(t[0] == '+' && t[1] == '-' && t[SC / 2 - 1] == '+' && t[SC - 1] == '+');
    CHECK(screen_get(5, 0).cp == 0x2502 && screen_get(5, SC - 1).cp == 0x2502);
    CHECK(screen_get(0, SC / 2 + 1).bg != screen_get(0, 1).bg);
    CHECK(screen_get(5, SC / 2).fg != screen_get(5, 0).fg);
    wm_set_title(0, "a-very-long-title-that-cannot-possibly-fit-in-the-strip!!");
    wm_layout(); paint(); row_text(0, t);
    CHECK(strncmp(t + SC / 2 - 4, "[x]", 3) == 0);

    printf("bar: workspaces, launchers, running marker, status, never covered\n");
    fresh();
    wm_add_launcher("sh"); wm_add_launcher("files"); wm_add_launcher("mon");
    CHECK(wm_add_launcher("") == -1);
    wm_add_window(0, "files");
    wm_layout(); paint();
    row_text(SR - 1, t);
    CHECK(strstr(t, "1") && strstr(t, "4"));
    CHECK(strstr(t, "sh") && strstr(t, "files") && strstr(t, "mon"));
    CHECK(strstr(t, "*files") && !strstr(t, "*sh"));
    CHECK(strstr(t, "net 10.0.2.15") && strstr(t, "mem 42%") && strstr(t, "cpu 7%") && strstr(t, "12:34:56"));
    CHECK(strstr(t, "net") < strstr(t, "mem") && strstr(t, "mem") < strstr(t, "cpu") && strstr(t, "cpu") < strstr(t, "12:34"));
    for (int c = 0; c < SC; c++) CHECK(screen_get(SR - 1, (uint32_t)c).cp != 0);
    f_ip = 0; f_mem = -1;
    paint(); row_text(SR - 1, t);
    CHECK(strstr(t, "net --") && strstr(t, "mem --"));
    f_ip = "10.0.2.15"; f_mem = 42;
    wm_set_status(&(wm_status_t){ 0, 0, 0, 0 });
    paint(); row_text(SR - 1, t);
    CHECK(strstr(t, "mem --") && strstr(t, "cpu --"));
    wm_set_status(&(wm_status_t){ g_mem, g_cpu, g_ip, g_clock });

    for (int c = 0; c < SC; c++) CHECK(screen_get(WORK - 1, (uint32_t)c).cp != 0);

    printf("bar hit-testing matches what was drawn\n");
    int idx = -1;
    CHECK(wm_bar_hit(0, &idx) == WM_BAR_NONE);
    int found_ws = 0, found_l = 0;
    for (int c = 0; c < SC; c++) {
        wm_bar_kind_t k = wm_bar_hit(c, &idx);
        if (k == WM_BAR_WS) found_ws++;
        if (k == WM_BAR_LAUNCH) found_l++;
    }
    CHECK(found_ws > 0 && found_l > 0 && wm_bar_hit(SC - 1, &idx) == WM_BAR_NONE);
    int c_ws2 = -1, c_files = -1, c_shell = -1;
    for (int c = 0; c < SC; c++) {
        wm_bar_kind_t k = wm_bar_hit(c, &idx);
        if (k == WM_BAR_WS && idx == 1 && c_ws2 < 0) c_ws2 = c;
        if (k == WM_BAR_LAUNCH && idx == 1 && c_files < 0) c_files = c;
        if (k == WM_BAR_LAUNCH && idx == 0 && c_shell < 0) c_shell = c;
    }
    CHECK(c_ws2 >= 0 && c_files >= 0 && c_shell >= 0);
    CHECK(mpress(c_ws2, SR - 1) == 1);
    CHECK(wm_workspace() == 1);
    CHECK(mrelease(c_ws2, SR - 1) == 1);
    CHECK(mhover(c_ws2, SR - 1) == 0);
    wm_switch_workspace(0);
    wm_set_focus(0);
    nlaunch = 0;
    CHECK(mpress(c_shell, SR - 1) == 1 && mrelease(c_shell, SR - 1) == 1);
    CHECK(nlaunch == 1 && strcmp(launched, "sh") == 0);
    nlaunch = 0;
    wm_add_window(1, "other"); CHECK(wm_focused() == 1);
    CHECK(mpress(c_files, SR - 1) == 1 && mrelease(c_files, SR - 1) == 1);
    CHECK(nlaunch == 0 && wm_focused() == 0);

    printf("mouse: title click focuses, [x] closes, content clicks go to the app\n");
    fresh();
    wm_add_window(0, "left"); wm_add_window(1, "right");
    wm_layout();
    wm_rect_t l, r; wm_outer_rect(0, &l); wm_outer_rect(1, &r);
    CHECK(wm_focused() == 1);
    CHECK(mpress(l.x + 3, l.y) == 1 && wm_focused() == 0 && nclose == 0);
    CHECK(mrelease(l.x + 3, l.y) == 1);
    CHECK(mpress(r.x + 3, r.y + 3) == 0 && wm_focused() == 0);
    mrelease(r.x + 3, r.y + 3);
    CHECK(mpress(r.x + r.w - 3, r.y) == 1 && nclose == 1 && closes[0] == 1);
    mrelease(r.x + r.w - 3, r.y);
    CHECK(wm_has_window(1));
    CHECK(mhover(10, 10) == 0);

    printf("mouse: dragging a border moves the split\n");
    fresh();
    wm_add_window(0, "left"); wm_add_window(1, "right");
    wm_layout(); wm_outer_rect(0, &l);
    int bx = l.x + l.w - 1;
    CHECK(wm_dragging() == 0);
    CHECK(mpress(bx, 6) == 1 && wm_dragging() == 1);
    int target = bx - 10;
    CHECK(mmove(bx - 5, 6) == 1 && mmove(target, 6) == 1);
    wm_outer_rect(0, &a);
    CHECK(a.w < l.w && tiles_exactly());
    CHECK(mrelease(target, 6) == 1 && !wm_dragging());
    wm_outer_rect(0, &a); int dragged_w = a.w;
    CHECK(mhover(5, 6) == 0);
    wm_outer_rect(0, &a); CHECK(a.w == dragged_w);

    wm_layout(); wm_outer_rect(0, &l); bx = l.x + l.w - 1;
    mpress(bx, 6); mmove(0, 6); mmove(1, 6); mrelease(1, 6);
    wm_content_rect(0, &c2); CHECK(c2.w >= WM_MIN_COLS && tiles_exactly());
    wm_layout(); wm_outer_rect(0, &l); bx = l.x + l.w - 1;
    mpress(bx, 6); mmove(SC - 1, 6); mrelease(SC - 1, 6);
    wm_content_rect(1, &c2); CHECK(c2.w >= WM_MIN_COLS && tiles_exactly());

    fresh();
    wm_add_window(0, "top"); cmd('v', MOD_ALT); wm_add_window(1, "bottom");
    wm_layout(); wm_outer_rect(0, &a);
    int by = a.y + a.h - 1;
    CHECK(mpress(20, by) == 1 && wm_dragging());
    mmove(20, by + 4); mrelease(20, by + 4);
    wm_outer_rect(0, &b);
    CHECK(b.h > a.h && tiles_exactly());

    printf("redraw: switching workspaces repaints chrome of the shown one only\n");
    fresh();
    wm_add_window(0, "one"); cmd('2', MOD_ALT); wm_add_window(1, "two");
    wm_layout(); paint(); row_text(0, t);
    CHECK(strncmp(t + 1, "two", 3) == 0 && !strstr(t, "one"));
    cmd('1', MOD_ALT); paint(); row_text(0, t);
    CHECK(strncmp(t + 1, "one", 3) == 0 && !strstr(t, "two"));

    printf("closing everything leaves no chrome behind in the model\n");
    fresh();
    wm_add_window(0, "a"); wm_add_window(1, "b"); wm_add_window(2, "c");
    wm_remove_window(0); wm_remove_window(1); wm_remove_window(2);
    CHECK(wm_ws_count(0) == 0 && wm_focused() == -1 && !wm_visible(0));
    paint(); row_text(0, t);
    CHECK(strspn(t, " ") == SC);

    printf("\n%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
