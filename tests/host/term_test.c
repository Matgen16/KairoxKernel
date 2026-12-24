#include <stdio.h>
#include <string.h>
#include "term.h"

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static tscroll_t t;
static int is(int back, const char *s) { const char *l = ts_line(&t, back); return l && strcmp(l, s) == 0; }

int main(void)
{
    printf("lines\n");
    ts_init(&t);
    CHECK(t.count == 1 && is(0, "") && ts_line(&t, 1) == 0 && ts_line(&t, -1) == 0);
    ts_puts(&t, "hello\nworld");
    CHECK(t.count == 2 && is(0, "world") && is(1, "hello"));
    ts_puts(&t, "\n\n");
    CHECK(t.count == 4 && is(0, "") && is(1, "") && is(2, "world"));

    printf("backspace, return, tab, control bytes\n");
    ts_init(&t);
    ts_puts(&t, "abc\b\bX\r\n");
    CHECK(is(1, "aX"));
    ts_puts(&t, "\b\b\b");
    CHECK(is(0, ""));
    ts_puts(&t, "a\tb\x01");
    CHECK(is(0, "a   b?"));

    printf("ANSI sequences are dropped\n");
    ts_init(&t);
    ts_puts(&t, "\x1b[31mred\x1b[0m ok\x1b[2;3Hx");
    CHECK(is(0, "red okx"));
    ts_puts(&t, "\x1bQz");
    CHECK(is(0, "red okxz"));

    printf("wrapping\n");
    ts_init(&t);
    for (int i = 0; i < TS_COLS + 5; i++) ts_putc(&t, 'a' + i % 26);
    CHECK(t.count == 2 && strlen(ts_line(&t, 1)) == TS_COLS && strlen(ts_line(&t, 0)) == 5);

    printf("the ring forgets the oldest lines\n");
    ts_init(&t);
    for (int i = 0; i < TS_LINES + 50; i++) { char b[16]; snprintf(b, sizeof b, "line %d\n", i); ts_puts(&t, b); }
    CHECK(t.count == TS_LINES);
    CHECK(is(0, "") && is(1, "line 249") && is(TS_LINES - 1, "line 51"));
    CHECK(ts_line(&t, TS_LINES) == 0);

    printf("version changes with the text\n");
    ts_init(&t);
    uint32_t v = t.version;
    ts_putc(&t, 'x'); CHECK(t.version != v);
    v = t.version;
    ts_puts(&t, "\x1b[0m"); CHECK(t.version == v);

    printf("line numbers\n");
    ts_init(&t);
    ts_puts(&t, "a\nb\nc");
    CHECK(t.newlines == 2);
    for (int i = 0; i < TS_LINES + 5; i++) ts_putc(&t, '\n');
    CHECK(t.newlines == 2 + TS_LINES + 5);

    printf("\nterm_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
