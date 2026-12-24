#ifndef WM_H
#define WM_H

#include <stdint.h>
#include "input.h"
#include "screen.h"

#define WM_MAX_WIN      8
#define WM_WORKSPACES   4
#define WM_MIN_COLS     10
#define WM_MIN_ROWS     3
#define WM_TITLE_MAX    32
#define WM_MAX_LAUNCH   6

typedef struct { int x, y, w, h; } wm_rect_t;

typedef enum { WM_SPLIT_COLS = 0, WM_SPLIT_ROWS = 1 } wm_split_t;

typedef enum { WM_DIR_LEFT = 0, WM_DIR_RIGHT, WM_DIR_UP, WM_DIR_DOWN } wm_dir_t;

typedef struct {
    int         (*mem_percent)(void);
    int         (*cpu_percent)(void);
    const char *(*net_ip)(void);
    void        (*clock_now)(char out[9]);
} wm_status_t;

typedef struct {
    void (*close_request)(int id);
    void (*launch_request)(const char *name);
} wm_ops_t;

void wm_init(int cols, int rows);
void wm_set_status(const wm_status_t *s);
void wm_set_ops(const wm_ops_t *o);

void wm_clear_launchers(void);
int  wm_add_launcher(const char *name);

int  wm_add_window(int id, const char *title);
int  wm_remove_window(int id);
int  wm_has_window(int id);
void wm_set_title(int id, const char *title);

void wm_layout(void);
int  wm_dirty(void);
int  wm_outer_rect(int id, wm_rect_t *r);
int  wm_content_rect(int id, wm_rect_t *r);
int  wm_visible(int id);

int  wm_focused(void);
void wm_set_focus(int id);
void wm_focus_next(void);
void wm_focus_dir(wm_dir_t d);

void wm_swap_dir(wm_dir_t d);
void wm_resize_dir(wm_dir_t d, int cells);
void wm_set_next_split(wm_split_t s);
int  wm_workspace(void);
int  wm_workspace_of(int id);
int  wm_ws_count(int ws);
void wm_switch_workspace(int ws);
void wm_move_to_workspace(int id, int ws);

int  wm_key(const key_event_t *k);

int  wm_mouse(const mouse_event_t *m, int col, int row);
int  wm_dragging(void);

void wm_draw(void);

typedef enum { WM_BAR_NONE = 0, WM_BAR_WS, WM_BAR_LAUNCH } wm_bar_kind_t;
wm_bar_kind_t wm_bar_hit(int col, int *index);

#endif
