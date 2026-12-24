#include "edbuf.h"

void edbuf_init(edbuf_t *b)
{
    b->len = 0; b->cur = 0; b->want_col = 0; b->dirty = 0;
}

void edbuf_mark_clean(edbuf_t *b) { b->dirty = 0; }

int edbuf_load(edbuf_t *b, const char *data, int len)
{

    int need = 0, col = 0;
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)data[i];
        if (c == '\r') continue;
        if (c == '\t') { int n = EDBUF_TAB - (col % EDBUF_TAB); need += n; col += n; continue; }
        need++;
        col = (c == '\n') ? 0 : col + 1;
        if (need > EDBUF_MAX) return -1;
    }
    if (need > EDBUF_MAX) return -1;

    int o = 0; col = 0;
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)data[i];
        if (c == '\r') continue;
        if (c == '\t') { int n = EDBUF_TAB - (col % EDBUF_TAB); while (n--) { b->text[o++] = ' '; col++; } continue; }
        if (c == '\n') { b->text[o++] = '\n'; col = 0; continue; }
        b->text[o++] = (c >= 32 && c < 127) ? (char)c : '?';
        col++;
    }
    b->len = o; b->cur = 0; b->want_col = 0; b->dirty = 0;
    return 0;
}

static int line_begin(const edbuf_t *b, int pos)
{
    while (pos > 0 && b->text[pos - 1] != '\n') pos--;
    return pos;
}

static int line_finish(const edbuf_t *b, int pos)
{
    while (pos < b->len && b->text[pos] != '\n') pos++;
    return pos;
}

int edbuf_insert(edbuf_t *b, char c)
{
    if (c != '\n' && (c < 32 || c > 126)) return 0;
    if (b->len >= EDBUF_MAX) return 0;
    for (int i = b->len; i > b->cur; i--) b->text[i] = b->text[i - 1];
    b->text[b->cur++] = c;
    b->len++;
    b->dirty = 1;
    b->want_col = b->cur - line_begin(b, b->cur);
    return 1;
}

int edbuf_tab(edbuf_t *b)
{
    int col = b->cur - line_begin(b, b->cur);
    int n = EDBUF_TAB - (col % EDBUF_TAB);
    if (b->len + n > EDBUF_MAX) return 0;
    while (n--) edbuf_insert(b, ' ');
    return 1;
}

int edbuf_backspace(edbuf_t *b)
{
    if (b->cur == 0) return 0;
    for (int i = b->cur; i < b->len; i++) b->text[i - 1] = b->text[i];
    b->cur--; b->len--;
    b->dirty = 1;
    b->want_col = b->cur - line_begin(b, b->cur);
    return 1;
}

int edbuf_delete(edbuf_t *b)
{
    if (b->cur >= b->len) return 0;
    for (int i = b->cur + 1; i < b->len; i++) b->text[i - 1] = b->text[i];
    b->len--;
    b->dirty = 1;
    return 1;
}

void edbuf_left(edbuf_t *b)
{
    if (b->cur > 0) b->cur--;
    b->want_col = b->cur - line_begin(b, b->cur);
}

void edbuf_right(edbuf_t *b)
{
    if (b->cur < b->len) b->cur++;
    b->want_col = b->cur - line_begin(b, b->cur);
}

void edbuf_home(edbuf_t *b)
{
    b->cur = line_begin(b, b->cur);
    b->want_col = 0;
}

void edbuf_end(edbuf_t *b)
{
    b->cur = line_finish(b, b->cur);
    b->want_col = b->cur - line_begin(b, b->cur);
}

static void move_to_line(edbuf_t *b, int line)
{
    int start = edbuf_line_start(b, line);
    if (start < 0) return;
    int n = edbuf_line_len(b, line);
    b->cur = start + (b->want_col < n ? b->want_col : n);
}

void edbuf_up(edbuf_t *b)
{
    int line, col;
    edbuf_cursor_pos(b, &line, &col);
    if (line > 0) move_to_line(b, line - 1);
}

void edbuf_down(edbuf_t *b)
{
    int line, col;
    edbuf_cursor_pos(b, &line, &col);
    if (line + 1 < edbuf_line_count(b)) move_to_line(b, line + 1);
}

void edbuf_page(edbuf_t *b, int lines)
{
    int line, col;
    edbuf_cursor_pos(b, &line, &col);
    int target = line + lines;
    int last = edbuf_line_count(b) - 1;
    if (target < 0) target = 0;
    if (target > last) target = last;
    move_to_line(b, target);
}

int edbuf_line_count(const edbuf_t *b)
{
    int n = 1;
    for (int i = 0; i < b->len; i++) if (b->text[i] == '\n') n++;
    return n;
}

void edbuf_cursor_pos(const edbuf_t *b, int *line, int *col)
{
    int l = 0, start = 0;
    for (int i = 0; i < b->cur; i++) if (b->text[i] == '\n') { l++; start = i + 1; }
    if (line) *line = l;
    if (col) *col = b->cur - start;
}

int edbuf_line_start(const edbuf_t *b, int line)
{
    if (line < 0) return -1;
    int pos = 0;
    while (line > 0) {
        int e = line_finish(b, pos);
        if (e >= b->len) return -1;
        pos = e + 1;
        line--;
    }
    return pos;
}

int edbuf_line_len(const edbuf_t *b, int line)
{
    int s = edbuf_line_start(b, line);
    if (s < 0) return 0;
    return line_finish(b, s) - s;
}

void edbuf_goto(edbuf_t *b, int line, int col)
{
    int last = edbuf_line_count(b) - 1;
    if (line < 0) line = 0;
    if (line > last) line = last;
    if (col < 0) col = 0;
    int n = edbuf_line_len(b, line);
    if (col > n) col = n;
    b->cur = edbuf_line_start(b, line) + col;
    b->want_col = col;
}
