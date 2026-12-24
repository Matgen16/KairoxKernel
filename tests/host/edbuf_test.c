#include <stdio.h>
#include <string.h>
#include "edbuf.h"

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static edbuf_t b;

static void type(const char *s) { for (; *s; s++) edbuf_insert(&b, *s); }
static int is(const char *s) { return b.len == (int)strlen(s) && memcmp(b.text, s, (size_t)b.len) == 0; }

int main(void)
{
    printf("typing and deleting\n");
    edbuf_init(&b);
    type("hello");
    CHECK(is("hello") && b.cur == 5 && b.dirty);
    CHECK(edbuf_backspace(&b) && is("hell"));
    edbuf_home(&b);
    CHECK(!edbuf_backspace(&b));
    CHECK(edbuf_delete(&b) && is("ell") && b.cur == 0);
    edbuf_end(&b);
    CHECK(!edbuf_delete(&b));
    CHECK(!edbuf_insert(&b, 1) && !edbuf_insert(&b, '\t') && !edbuf_insert(&b, 127));

    printf("lines, cursor position, sticky column\n");
    edbuf_init(&b);
    type("abcdef\nxy\n\nlonger line");
    CHECK(edbuf_line_count(&b) == 4);
    CHECK(edbuf_line_len(&b, 0) == 6 && edbuf_line_len(&b, 1) == 2 && edbuf_line_len(&b, 2) == 0 && edbuf_line_len(&b, 3) == 11);
    CHECK(edbuf_line_len(&b, 4) == 0 && edbuf_line_start(&b, 4) == -1 && edbuf_line_start(&b, -1) == -1);
    int l, c;
    edbuf_cursor_pos(&b, &l, &c);
    CHECK(l == 3 && c == 11);
    edbuf_up(&b); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 2 && c == 0);
    edbuf_up(&b); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 1 && c == 2);
    edbuf_up(&b); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 0 && c == 6);
    edbuf_up(&b); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 0 && c == 6);
    edbuf_down(&b); edbuf_down(&b); edbuf_down(&b);
    edbuf_cursor_pos(&b, &l, &c); CHECK(l == 3 && c == 11);
    edbuf_down(&b); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 3 && c == 11);
    edbuf_left(&b); edbuf_up(&b); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 2 && c == 0);
    edbuf_home(&b); edbuf_end(&b); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 2 && c == 0);

    printf("goto and paging\n");
    edbuf_goto(&b, 0, 3); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 0 && c == 3);
    edbuf_goto(&b, 1, 99); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 1 && c == 2);
    edbuf_goto(&b, 99, 0); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 3 && c == 0);
    edbuf_goto(&b, -5, -5); CHECK(b.cur == 0);
    edbuf_page(&b, 10); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 3);
    edbuf_page(&b, -10); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 0);
    edbuf_page(&b, 2); edbuf_cursor_pos(&b, &l, &c); CHECK(l == 2);

    printf("enter splits a line, backspace joins it\n");
    edbuf_init(&b);
    type("abcd");
    edbuf_left(&b); edbuf_left(&b);
    edbuf_insert(&b, '\n');
    CHECK(is("ab\ncd") && edbuf_line_count(&b) == 2);
    edbuf_cursor_pos(&b, &l, &c); CHECK(l == 1 && c == 0);
    CHECK(edbuf_backspace(&b) && is("abcd") && b.cur == 2);

    printf("tab\n");
    edbuf_init(&b);
    type("ab"); edbuf_tab(&b);
    CHECK(is("ab  "));
    edbuf_tab(&b);
    CHECK(is("ab      "));

    printf("load\n");
    edbuf_init(&b);
    CHECK(edbuf_load(&b, "a\tb\r\nc\x01\xC3\xA9", 9) == 0);
    CHECK(is("a   b\nc???") && b.cur == 0 && !b.dirty);
    CHECK(edbuf_load(&b, "", 0) == 0 && b.len == 0 && edbuf_line_count(&b) == 1);
    static char big[EDBUF_MAX + 1];
    memset(big, 'x', sizeof big);
    CHECK(edbuf_load(&b, big, EDBUF_MAX) == 0 && b.len == EDBUF_MAX);
    CHECK(edbuf_load(&b, big, EDBUF_MAX + 1) == -1 && b.len == EDBUF_MAX);
    edbuf_end(&b);
    CHECK(!edbuf_insert(&b, 'y') && !edbuf_tab(&b));
    CHECK(edbuf_backspace(&b) && edbuf_insert(&b, 'y'));

    printf("dirty flag\n");
    edbuf_init(&b); type("x"); CHECK(b.dirty);
    edbuf_mark_clean(&b); CHECK(!b.dirty);
    edbuf_left(&b); edbuf_home(&b); edbuf_end(&b); CHECK(!b.dirty);
    edbuf_delete(&b); CHECK(!b.dirty);
    edbuf_backspace(&b); CHECK(b.dirty);

    printf("\nedbuf_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
