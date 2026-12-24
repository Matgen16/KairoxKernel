#include "edit.h"
#include "edbuf.h"
#include "app.h"
#include "files.h"
#include "sfs.h"
#include "scheduler.h"
#include "kstring.h"
#include "input.h"

static edbuf_t buf;
static char    io[EDBUF_MAX + 1];
static char    name[SFS_NAME_MAX];
static int     top, left;
static char    msg[72];
static uint32_t msg_fg;

#define GUTTER 5

enum { M_NORMAL, M_SAVEAS, M_CONFIRM };
static int mode;

enum { A_NONE, A_OPEN, A_NEW, A_CLOSE };
static int  act;
static char act_name[SFS_NAME_MAX];

static char prompt[SFS_NAME_MAX];
static int  plen;

enum { B_SAVE = 1, B_SAVEAS, B_NEW, B_FILES, B_CLOSE, B_OK, B_CANCEL, B_DISCARD };

static int  edit_tid = -1;
static volatile int req_pending = 0;
static char req_name[SFS_NAME_MAX];
static int  req_line;
static int  act_line;

static void say(const char *s, uint32_t fg)
{
    int i = 0;
    for (; s[i] && i < (int)sizeof msg - 1; i++) msg[i] = s[i];
    msg[i] = 0;
    msg_fg = fg;
}

static int clean_name(char *out, const char *in)
{
    int n = 0;
    for (; in[n]; n++) {
        char c = in[n];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
        if (!ok || n >= (int)SFS_NAME_MAX - 1) return 0;
        out[n] = c;
    }
    out[n] = 0;
    return n;
}

static void set_name(const char *n) { kstrcopy(name, n, sizeof name); }

static int do_save(const char *to)
{
    sfs_file_t f;
    if (sfs_open(to, &f) != 0) {
        if (sfs_create(to) != 0 || sfs_open(to, &f) != 0) return -1;
    }
    if (sfs_write(&f, buf.text, (uint32_t)buf.len) != 0) return -1;
    set_name(to);
    edbuf_mark_clean(&buf);
    return 0;
}

static void do_new(void)
{
    edbuf_init(&buf);
    name[0] = 0; top = left = 0;
    say("new file", APP_DIM);
}

static void do_open(const char *n, int line)
{
    sfs_file_t f;
    if (sfs_open(n, &f) != 0) {
        edbuf_init(&buf);
        set_name(n); top = left = 0;
        say("new file", APP_DIM);
        return;
    }
    if (f.size > EDBUF_MAX) { say("file too big for the editor (16 KB)", APP_ERR); return; }
    uint32_t got = f.size ? sfs_read(&f, io, f.size) : 0;
    if (edbuf_load(&buf, io, (int)got) != 0) { say("file too big for the editor (16 KB)", APP_ERR); return; }
    set_name(n); top = left = 0;
    if (line > 0) edbuf_goto(&buf, line - 1, 0);
    say("opened", APP_DIM);
}

static int want_exit = 0;

static void run_act(void)
{
    int a = act; act = A_NONE;
    if (a == A_OPEN) do_open(act_name, act_line);
    else if (a == A_NEW) do_new();
    else if (a == A_CLOSE) want_exit = 1;
    mode = M_NORMAL;
}

static void request(int what, const char *n, int line)
{
    act = what;
    act_line = line;
    if (n) kstrcopy(act_name, n, sizeof act_name);
    if (buf.dirty) { mode = M_CONFIRM; say("unsaved changes", APP_WARN); }
    else run_act();
}

static void begin_saveas(void)
{
    mode = M_SAVEAS;
    kstrcopy(prompt, name, sizeof prompt);
    plen = (int)kstrlen(prompt);
}

static void save_now(void)
{
    if (!name[0]) { begin_saveas(); return; }
    if (do_save(name) != 0) { say("save failed (disk full?)", APP_ERR); mode = M_NORMAL; return; }
    say("saved", APP_OK);
    mode = M_NORMAL;
    if (act != A_NONE) run_act();
}

static void commit_saveas(void)
{
    char clean[SFS_NAME_MAX];
    if (!clean_name(clean, prompt) ) { say("name: letters, digits . _ - (max 26)", APP_ERR); return; }
    if (do_save(clean) != 0) { say("save failed (disk full?)", APP_ERR); mode = M_NORMAL; return; }
    say("saved", APP_OK);
    mode = M_NORMAL;
    if (act != A_NONE) run_act();
}

static int text_rows(const app_t *a) { int r = a->rows - 2; return r < 1 ? 1 : r; }
static int text_cols(const app_t *a) { int c = a->cols - GUTTER; return c < 1 ? 1 : c; }

static void num_str(char *out, int n)
{
    out[0] = out[1] = out[2] = ' ';
    out[3] = '0'; out[4] = ' ';
    char t[12]; int k = 0;
    if (n <= 0) t[k++] = '0';
    while (n > 0 && k < 11) { t[k++] = (char)('0' + n % 10); n /= 10; }
    for (int i = 0; i < k && i < 4; i++) out[3 - i] = t[i];
    if (k < 1) out[3] = '0';
    out[5] = 0;
}

static void keep_cursor_visible(const app_t *a)
{
    int line, col;
    edbuf_cursor_pos(&buf, &line, &col);
    int th = text_rows(a), tw = text_cols(a);
    if (line < top) top = line;
    if (line >= top + th) top = line - th + 1;
    if (col < left) left = col;
    if (col >= left + tw) left = col - tw + 1;
    int last = edbuf_line_count(&buf) - 1;
    if (top > last) top = last;
    if (top < 0) top = 0;
}

static void draw_int(app_t *a, int row, int col, int n, uint32_t fg, uint32_t bg)
{
    char t[12]; int k = 0;
    if (n <= 0) t[k++] = '0';
    char r[12]; int m = 0;
    while (n > 0 && m < 11) { r[m++] = (char)('0' + n % 10); n /= 10; }
    while (m > 0) t[k++] = r[--m];
    t[k] = 0;
    app_text(a, row, col, t, fg, bg, 0);
}

static void draw(app_t *a)
{
    keep_cursor_visible(a);
    app_tags_clear(a);
    app_clear(a);
    int th = text_rows(a), tw = text_cols(a);

    app_fill(a, 0, 0, a->cols, 1, APP_BAR_FG, APP_BAR_BG, 0);
    int c = 1;
    c += app_text(a, 0, c, name[0] ? name : "[untitled]", APP_BAR_FG, APP_BAR_BG, STYLE_BOLD);
    if (buf.dirty) app_text(a, 0, c + 1, "*", APP_BAR_FG, APP_BAR_BG, STYLE_BOLD);
    int line, col;
    edbuf_cursor_pos(&buf, &line, &col);
    if (a->cols > 24) {
        int x = a->cols - 18;
        app_text(a, 0, x, "Ln ", APP_BAR_FG, APP_BAR_BG, 0);
        draw_int(a, 0, x + 3, line + 1, APP_BAR_FG, APP_BAR_BG);
        app_text(a, 0, x + 9, "Col ", APP_BAR_FG, APP_BAR_BG, 0);
        draw_int(a, 0, x + 13, col + 1, APP_BAR_FG, APP_BAR_BG);
    }

    for (int r = 0; r < th; r++) {
        int ln = top + r;
        int start = edbuf_line_start(&buf, ln);
        if (start < 0) { app_text(a, 1 + r, 1, "~", APP_DIM, APP_BG, 0); continue; }
        char g[6]; num_str(g, ln + 1);
        app_text(a, 1 + r, 0, g, APP_DIM, APP_BG, 0);
        int len = edbuf_line_len(&buf, ln);
        if (len > left) {
            int n = len - left; if (n > tw) n = tw;
            app_textn(a, 1 + r, GUTTER, buf.text + start + left, n, APP_FG, APP_BG, 0);
        }
        if (len - left > tw) app_text(a, 1 + r, a->cols - 1, ">", APP_ACCENT, APP_BG, STYLE_BOLD);
    }

    if (mode == M_NORMAL) {
        int cr = 1 + line - top, cc = GUTTER + col - left;
        if (cr >= 1 && cr <= th && cc >= GUTTER && cc < a->cols) {
            char ch = (buf.cur < buf.len && buf.text[buf.cur] != '\n') ? buf.text[buf.cur] : ' ';
            app_textn(a, cr, cc, &ch, 1, APP_FG, APP_BG, STYLE_REVERSE);
        }
    }

    int br = a->rows - 1;
    app_fill(a, br, 0, a->cols, 1, APP_FG, APP_BG, 0);
    int x = 0;
    if (mode == M_NORMAL) {
        x += app_button(a, br, x, "Save", B_SAVE) + 1;
        x += app_button(a, br, x, "Save as", B_SAVEAS) + 1;
        x += app_button(a, br, x, "New", B_NEW) + 1;
        x += app_button(a, br, x, "Files", B_FILES) + 1;
        x += app_button(a, br, x, "Close", B_CLOSE) + 2;
        if (msg[0]) app_text(a, br, x, msg, msg_fg, APP_BG, 0);
    } else if (mode == M_SAVEAS) {
        x += app_text(a, br, x, "Save as: ", APP_ACCENT, APP_BG, STYLE_BOLD);
        app_textn(a, br, x, prompt, plen, APP_FG, APP_BG, 0);
        app_text(a, br, x + plen, " ", APP_FG, APP_BG, STYLE_REVERSE);
        int bx = x + 28;
        if (bx + 14 < a->cols) {
            bx += app_button(a, br, bx, "OK", B_OK) + 1;
            bx += app_button(a, br, bx, "Cancel", B_CANCEL) + 2;
            if (msg[0] && msg_fg == APP_ERR) app_text(a, br, bx, msg, APP_ERR, APP_BG, 0);
        }
    } else {
        x += app_text(a, br, x, "Unsaved changes: ", APP_WARN, APP_BG, STYLE_BOLD);
        x += app_button(a, br, x, "Save", B_SAVE) + 1;
        x += app_button(a, br, x, "Discard", B_DISCARD) + 1;
        app_button(a, br, x, "Cancel", B_CANCEL);
    }
    app_flush(a);
}

static void click_text(const app_t *a, int x, int y)
{
    int th = text_rows(a);
    if (y < 1 || y > th || x < GUTTER) return;
    edbuf_goto(&buf, top + y - 1, left + x - GUTTER);
}

static void button(int id)
{
    switch (id) {
    case B_SAVE:    save_now(); break;
    case B_SAVEAS:  act = A_NONE; begin_saveas(); break;
    case B_NEW:     request(A_NEW, 0, 0); break;
    case B_FILES:   files_open(); break;
    case B_CLOSE:   request(A_CLOSE, 0, 0); break;
    case B_OK:      commit_saveas(); break;
    case B_CANCEL:  act = A_NONE; mode = M_NORMAL; say("", APP_DIM); break;
    case B_DISCARD: buf.dirty = 0; run_act(); break;
    }
}

static void key_prompt(const win_event_t *e)
{
    if (e->x == KEY_ESC) { button(B_CANCEL); return; }
    if (e->x == KEY_ENTER) { commit_saveas(); return; }
    if (e->x == KEY_BACKSPACE) { if (plen > 0) prompt[--plen] = 0; return; }
    char c = (char)e->text;
    if (c > 32 && c < 127 && plen < (int)SFS_NAME_MAX - 1) { prompt[plen++] = c; prompt[plen] = 0; }
}

static void key_normal(const app_t *a, const win_event_t *e)
{
    int th = text_rows(a);
    if ((e->mods & MOD_CTRL) && e->x == 's') { save_now(); return; }
    if (e->mods & (MOD_CTRL | MOD_ALT)) return;
    switch (e->x) {
    case KEY_LEFT:      edbuf_left(&buf); return;
    case KEY_RIGHT:     edbuf_right(&buf); return;
    case KEY_UP:        edbuf_up(&buf); return;
    case KEY_DOWN:      edbuf_down(&buf); return;
    case KEY_HOME:      edbuf_home(&buf); return;
    case KEY_END:       edbuf_end(&buf); return;
    case KEY_PAGEUP:    edbuf_page(&buf, -th); return;
    case KEY_PAGEDOWN:  edbuf_page(&buf, th); return;
    case KEY_DELETE:    edbuf_delete(&buf); return;
    case KEY_BACKSPACE: edbuf_backspace(&buf); return;
    case KEY_TAB:       if (!edbuf_tab(&buf)) say("buffer full", APP_ERR); return;
    default: break;
    }
    char c = (char)e->text;
    if (c == '\n' || (c >= 32 && c < 127)) {
        if (!edbuf_insert(&buf, c)) say("buffer full (16 KB)", APP_ERR);
        else if (msg[0]) say("", APP_DIM);
    }
}

static void handle(app_t *a, const win_event_t *e)
{
    if (e->type == WIN_EV_CLOSE) { if (mode == M_NORMAL) request(A_CLOSE, 0, 0); else button(B_CANCEL); return; }
    if (e->type == WIN_EV_KEY) {
        if (!e->pressed) return;
        if (mode == M_SAVEAS) key_prompt(e);
        else if (mode == M_CONFIRM) { if (e->x == KEY_ESC) button(B_CANCEL); }
        else key_normal(a, e);
        return;
    }
    if (e->type != WIN_EV_MOUSE) return;
    if (e->kind == MOUSE_EV_WHEEL && mode == M_NORMAL) {
        top += e->wheel * 3;
        int last = edbuf_line_count(&buf) - 1;
        if (top > last) top = last;
        if (top < 0) top = 0;
        return;
    }
    if (!app_is_left_press(e)) return;
    if (e->tag_type == WIN_TAG_CUSTOM && e->tag) { button((int)e->tag); return; }
    if (mode == M_NORMAL) click_text(a, e->x, e->y);
}

void edit_task(void)
{
    app_t a;
    int me = scheduler_current_task_id();
    if (app_open(&a, me, "edit") != 0) { edit_tid = -1; task_exit(); return; }

    edbuf_init(&buf);
    name[0] = 0; msg[0] = 0; top = left = 0; mode = M_NORMAL; act = A_NONE; want_exit = 0;

    if (req_pending) { req_pending = 0; if (req_name[0]) do_open(req_name, req_line); }
    draw(&a);

    for (;;) {
        win_event_t e;
        int r = app_wait(&a, &e, 100);
        if (r < 0) break;
        if (r > 0) {
            handle(&a, &e);
            if (want_exit) break;

            while (app_wait(&a, &e, 0) > 0) { handle(&a, &e); if (want_exit) break; }
            if (want_exit) break;
        }
        if (req_pending) {
            char n[SFS_NAME_MAX];
            kstrcopy(n, req_name, sizeof n);
            int ln = req_line;
            req_pending = 0;
            app_focus(&a);
            if (n[0]) request(A_OPEN, n, ln); else request(A_NEW, 0, 0);
            if (want_exit) break;
        }
        draw(&a);
    }
    app_close(&a);
    edit_tid = -1;
    task_exit();
}

void edit_open(const char *n) { edit_open_at(n, 0); }

void edit_open_at(const char *n, int line)
{
    char clean[SFS_NAME_MAX];
    clean[0] = 0;
    if (n && n[0] && !clean_name(clean, n)) return;
    kstrcopy(req_name, clean, sizeof req_name);
    req_line = line;
    req_pending = 1;
    if (app_task_alive(edit_tid, "edit")) return;
    edit_tid = task_create(edit_task, "edit");
    if (edit_tid < 0) req_pending = 0;
}
