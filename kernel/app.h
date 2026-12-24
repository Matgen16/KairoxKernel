#ifndef APP_H
#define APP_H

#include <stdint.h>
#include "win.h"

#define APP_FG      0xD8D8D8u
#define APP_BG      0x14181Cu
#define APP_DIM     0x808890u
#define APP_ACCENT  0x55FFFFu
#define APP_BAR_FG  0x000000u
#define APP_BAR_BG  0x7AA2F7u
#define APP_BTN_BG  0x3B4252u
#define APP_WARN    0xFFCC55u
#define APP_ERR     0xFF6666u
#define APP_OK      0x88E08Au

typedef struct {
    int task;
    int win;
    int cols, rows;
} app_t;

int  app_open(app_t *a, int task, const char *title);
void app_close(app_t *a);

void app_fill(app_t *a, int row, int col, int w, int h, uint32_t fg, uint32_t bg, uint32_t style);
void app_clear(app_t *a);

int  app_text(app_t *a, int row, int col, const char *s, uint32_t fg, uint32_t bg, uint32_t style);
int  app_textn(app_t *a, int row, int col, const char *s, int n, uint32_t fg, uint32_t bg, uint32_t style);

int  app_button(app_t *a, int row, int col, const char *label, uint32_t id);

void app_tag(app_t *a, int row, int col, int len, uint32_t id);
void app_tags_clear(app_t *a);
void app_flush(app_t *a);

int  app_wait(app_t *a, win_event_t *ev, uint32_t timeout_ms);

int  app_task_alive(int id, const char *name);

void app_focus(app_t *a);

int  app_utoa(char *out, uint32_t v);

int  app_is_left_press(const win_event_t *ev);

#endif
