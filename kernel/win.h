#ifndef WIN_H
#define WIN_H

#include <stdint.h>
#include "input.h"
#include "screen.h"

#define WIN_MAX         8
#define WIN_TAG_MAX     64
#define WIN_TAG_VALUE   48
#define WIN_TITLE_MAX   32
#define WIN_QUEUE_SIZE  32

#define WIN_EV_NONE     0
#define WIN_EV_KEY      1
#define WIN_EV_MOUSE    2
#define WIN_EV_RESIZE   3
#define WIN_EV_FOCUS    4
#define WIN_EV_CLOSE    5

typedef struct {
    uint32_t type;
    uint32_t win;
    int32_t  x;
    int32_t  y;
    uint8_t  mods;
    uint8_t  pressed;
    uint8_t  repeat;
    uint8_t  text;
    uint8_t  kind;
    uint8_t  buttons;
    uint8_t  changed;
    int8_t   wheel;
    uint32_t tag;
    uint32_t tag_type;
} win_event_t;

#define WIN_PUT_TEXT    0
#define WIN_PUT_CELLS   1
#define WIN_PUT_FILL    2

typedef struct {
    int32_t  row, col;
    uint32_t fg, bg;
    uint32_t style;
    uint32_t flags;
    uint32_t len;
    uint32_t height;
    uint64_t text;
} win_put_t;

#define WIN_TAG_NONE      0
#define WIN_TAG_PATH      1
#define WIN_TAG_DIR       2
#define WIN_TAG_URL       3
#define WIN_TAG_FILELINE  4
#define WIN_TAG_COMMAND   5
#define WIN_TAG_WORD      6
#define WIN_TAG_CUSTOM    7

#define WIN_TAG_CLEAR_ALL 0x1

typedef struct {
    int32_t  row, col;
    uint32_t len;
    uint32_t type;
    uint32_t id;
    uint32_t flags;
    uint32_t vlen;
    uint32_t pad;
    uint64_t value;
} win_tag_t;

typedef struct {
    uint32_t cols, rows;
    uint32_t cell_w, cell_h;
    uint32_t x, y;
    uint32_t focused;
} win_size_t;

typedef struct {
    int         hit;
    int         tag_type;
    const char *tag_value;
    int         tag_row, tag_col, tag_len;
} win_pointer_info_t;

typedef struct {

    int  (*mouse)(const mouse_event_t *m, int col, int row, const win_pointer_info_t *info);

    int  (*want_hand)(int col, int row, const win_pointer_info_t *info);

    void (*layout_changed)(void);

    void (*service)(void);
} win_hooks_t;

void win_set_hooks(const win_hooks_t *h);

void win_set_launcher(void (*fn)(const char *name));
void win_request_present(void);

int  win_create(int task, const char *title, uint32_t flags);
int  win_close(int task, int h);
void win_release_task(int task);

int  win_put(int task, int h, const win_put_t *p, const void *data);

int  win_flush(int task, int h);

int  win_tag(int task, int h, const win_tag_t *t, const char *value);
int  win_size(int task, int h, win_size_t *out);

int  win_focus(int task, int h);

int  win_event_next(int task, win_event_t *out);

void win_pump(void);

int  win_count(void);
int  win_owns_any(int task);

int  win_pixel_rect(int task, uint32_t *x, uint32_t *y, uint32_t *w, uint32_t *h);

uint32_t win_tag_at(int task, int h, int row, int col, uint32_t *type, char *value, uint32_t value_max);

#endif
