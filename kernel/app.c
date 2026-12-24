#include "app.h"
#include "pit.h"
#include "io.h"
#include "scheduler.h"
#include "kstring.h"

int app_open(app_t *a, int task, const char *title)
{
    a->task = task; a->win = -1; a->cols = a->rows = 0;
    int h = win_create(task, title, 0);
    if (h < 0) return -1;
    a->win = h;
    win_size_t sz;
    if (win_size(task, h, &sz) == 0) { a->cols = (int)sz.cols; a->rows = (int)sz.rows; }
    return 0;
}

void app_close(app_t *a)
{
    if (a->win >= 0) win_close(a->task, a->win);
    a->win = -1;
}

void app_fill(app_t *a, int row, int col, int w, int h, uint32_t fg, uint32_t bg, uint32_t style)
{
    if (a->win < 0 || w <= 0 || h <= 0) return;
    win_put_t p = { row, col, fg, bg, style, WIN_PUT_FILL, (uint32_t)w, (uint32_t)h, 0 };
    win_put(a->task, a->win, &p, 0);
}

void app_clear(app_t *a)
{
    app_fill(a, 0, 0, a->cols, a->rows, APP_FG, APP_BG, 0);
}

int app_textn(app_t *a, int row, int col, const char *s, int n, uint32_t fg, uint32_t bg, uint32_t style)
{
    if (a->win < 0 || n <= 0) return 0;
    if (row < 0 || row >= a->rows || col >= a->cols) return n;
    if (col < 0) {
        if (-col >= n) return n;
        s += -col; n -= -col; col = 0;
    }
    win_put_t p = { row, col, fg, bg, style, WIN_PUT_TEXT, (uint32_t)n, 0, 0 };
    win_put(a->task, a->win, &p, s);
    return n;
}

int app_text(app_t *a, int row, int col, const char *s, uint32_t fg, uint32_t bg, uint32_t style)
{
    int n = 0;
    while (s[n]) n++;
    return app_textn(a, row, col, s, n, fg, bg, style);
}

void app_tag(app_t *a, int row, int col, int len, uint32_t id)
{
    if (a->win < 0 || id == 0 || len <= 0 || row < 0 || row >= a->rows || col < 0 || col >= a->cols) return;
    if (col + len > a->cols) len = a->cols - col;
    win_tag_t t = { row, col, (uint32_t)len, WIN_TAG_CUSTOM, id, 0, 0, 0, 0 };
    win_tag(a->task, a->win, &t, 0);
}

void app_tags_clear(app_t *a)
{
    if (a->win < 0) return;
    win_tag_t t = {0};
    t.flags = WIN_TAG_CLEAR_ALL;
    win_tag(a->task, a->win, &t, 0);
}

int app_button(app_t *a, int row, int col, const char *label, uint32_t id)
{
    int n = 0;
    while (label[n]) n++;
    int w = n + 2;
    app_fill(a, row, col, w, 1, APP_FG, APP_BTN_BG, 0);
    app_text(a, row, col + 1, label, APP_FG, APP_BTN_BG, STYLE_BOLD);
    app_tag(a, row, col, w, id);
    return w;
}

void app_flush(app_t *a)
{
    if (a->win >= 0) win_flush(a->task, a->win);
}

int app_is_left_press(const win_event_t *ev)
{
    return ev->type == WIN_EV_MOUSE && ev->kind == MOUSE_EV_BUTTON &&
           (ev->changed & MOUSE_BTN_LEFT) && (ev->buttons & MOUSE_BTN_LEFT);
}

int app_wait(app_t *a, win_event_t *ev, uint32_t timeout_ms)
{
    uint64_t deadline = pit_get_millis() + timeout_ms;
    for (;;) {
        int r = win_event_next(a->task, ev);
        if (r < 0) { a->win = -1; return -1; }
        if (r > 0) {
            if (ev->type == WIN_EV_RESIZE) { a->cols = ev->x; a->rows = ev->y; }
            return 1;
        }
        if (pit_get_millis() >= deadline) return 0;
        cpu_idle();
    }
}

int app_task_alive(int id, const char *name)
{
    if (id < 0) return 0;
    task_info_t info;
    if (scheduler_get_task(id, &info) != 0) return 0;
    return !kstreq(info.state, "UNUSED") && kstreq(info.name, name);
}

void app_focus(app_t *a)
{
    if (a->win >= 0) win_focus(a->task, a->win);
}

int app_utoa(char *out, uint32_t v)
{
    char t[11]; int k = 0;
    do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < 10);
    for (int i = 0; i < k; i++) out[i] = t[k - 1 - i];
    out[k] = 0;
    return k;
}
