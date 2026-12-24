#include <stdio.h>
#include <string.h>
#include "target.h"

static int checks = 0, failures = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static uint32_t row[200]; static int ncols;
static void set_row(const char *s) { ncols = 0; for (; s[ncols]; ncols++) row[ncols] = (unsigned char)s[ncols]; }

static int at(const char *line, const char *needle, int off, target_t *t)
{
    set_row(line);
    const char *p = strstr(line, needle);
    if (!p) return -1;
    return target_detect(row, ncols, (int)(p - line) + off, t);
}

static int exists_cb(const char *n) { return strcmp(n, "hello") == 0 || strcmp(n, "README") == 0; }

int main(void)
{
    target_t t;

    CHECK(at("  notes.txt (120 bytes)", "notes", 2, &t) == 1);
    CHECK(t.type == TGT_PATH && strcmp(t.value, "notes.txt") == 0 && t.col == 2 && t.len == 9);
    CHECK(at("  notes.txt (120 bytes)", "notes.txt", 8, &t) == 1 && t.type == TGT_PATH);
    CHECK(at("  notes.txt (120 bytes)", "120", 1, &t) == 1 && t.type == TGT_NUMBER && strcmp(t.value, "120") == 0);
    CHECK(at("  notes.txt (120 bytes)", "bytes", 0, &t) == 1 && t.type == TGT_WORD && strcmp(t.value, "bytes") == 0);
    CHECK(at("  notes.txt (120 bytes)", "  ", 0, &t) == 0 && t.type == TGT_NONE);

    CHECK(at("see http://10.0.2.2/index.html, ok", "http", 3, &t) == 1);
    CHECK(t.type == TGT_URL && strcmp(t.value, "http://10.0.2.2/index.html") == 0);
    CHECK(at("go https://example.org/a?b=1.", "https", 0, &t) == 1 && t.type == TGT_URL && strcmp(t.value, "https://example.org/a?b=1") == 0);
    CHECK(at("just http:// alone", "http", 0, &t) == 1 && t.type != TGT_URL);

    CHECK(at("kernel/win.c:210: error: oops", "kernel", 3, &t) == 1);
    CHECK(t.type == TGT_FILELINE && strcmp(t.value, "kernel/win.c:210") == 0);
    CHECK(at("src/a.c:12:34: warning", "src", 0, &t) == 1 && t.type == TGT_FILELINE && strcmp(t.value, "src/a.c:12") == 0);
    CHECK(at("main.c:7", "main", 0, &t) == 1 && t.type == TGT_FILELINE && strcmp(t.value, "main.c:7") == 0);
    CHECK(at("localhost:8080", "local", 0, &t) == 1 && t.type == TGT_WORD);

    CHECK(at("open /docs/notes.txt now", "/docs", 0, &t) == 1 && t.type == TGT_PATH && strcmp(t.value, "/docs/notes.txt") == 0);
    CHECK(at("cd /docs/", "/docs", 1, &t) == 1 && t.type == TGT_DIR);
    CHECK(at("see ./run.sh please", "./run", 0, &t) == 1 && t.type == TGT_PATH);
    CHECK(at("it is (kernel.c)", "kernel", 0, &t) == 1 && t.type == TGT_PATH && strcmp(t.value, "kernel.c") == 0);
    CHECK(at("the end.", "end", 0, &t) == 1 && t.type == TGT_WORD && strcmp(t.value, "end") == 0);
    CHECK(at("v1.2.3", "v1", 0, &t) == 1 && t.type == TGT_WORD);
    CHECK(at("a .hidden file", ".hidden", 2, &t) == 1 && t.type == TGT_WORD);

    CHECK(at("net 10.0.2.15 up", "10.0", 0, &t) == 1 && t.type == TGT_IP && strcmp(t.value, "10.0.2.15") == 0);
    CHECK(at("net 300.0.2.15 up", "300", 0, &t) == 1 && t.type != TGT_IP);
    CHECK(at("addr 0x1F40", "0x1F", 0, &t) == 1 && t.type == TGT_NUMBER);
    CHECK(at("count 42", "42", 1, &t) == 1 && t.type == TGT_NUMBER);

    CHECK(at("  hello (5 bytes)", "hello", 2, &t) == 1 && t.type == TGT_WORD);
    target_set_exists(exists_cb);
    CHECK(at("  hello (5 bytes)", "hello", 2, &t) == 1 && t.type == TGT_PATH && strcmp(t.value, "hello") == 0);
    CHECK(at("say goodbye", "goodbye", 0, &t) == 1 && t.type == TGT_WORD);
    CHECK(at("README", "README", 0, &t) == 1 && t.type == TGT_PATH);
    target_set_exists(0);

    set_row("ab"); row[1] = 0x2502;
    CHECK(target_detect(row, ncols, 0, &t) == 1 && t.type == TGT_WORD && t.len == 1);
    CHECK(target_detect(row, ncols, 1, &t) == 0);
    CHECK(target_detect(row, ncols, -1, &t) == 0 && target_detect(row, ncols, 5, &t) == 0);
    set_row("");
    CHECK(target_detect(row, 0, 0, &t) == 0);

    { char big[200]; memset(big, 'a', 150); strcpy(big + 150, ".txt"); set_row(big);
      CHECK(target_detect(row, ncols, 3, &t) == 1 && strlen(t.value) < TGT_VALUE_MAX); }

    actions_init();
    CHECK(strcmp(actions_click(TGT_PATH), "edit {}") == 0);
    CHECK(strcmp(actions_click(TGT_URL), "@copy") == 0);
    CHECK(actions_click(99) == 0 && actions_click(-1) == 0);
    const char *label, *cmd;
    CHECK(actions_menu(TGT_PATH, 0, &label, &cmd) == 1 && strcmp(label, "Open") == 0 && strcmp(cmd, "edit {}") == 0);
    int n = 0, has_delete = 0, has_run = 0;
    while (actions_menu(TGT_PATH, n, &label, &cmd)) {
        if (strcmp(label, "Delete") == 0 && strcmp(cmd, "rm {}") == 0) has_delete = 1;
        if (strcmp(label, "Run") == 0 && strcmp(cmd, "run {}") == 0) has_run = 1;
        n++;
    }
    CHECK(n >= 3 && n <= ACT_MENU_MAX && has_delete && has_run);
    CHECK(actions_menu(TGT_PATH, n, &label, &cmd) == 0 && actions_menu(TGT_PATH, -1, &label, &cmd) == 0);
    CHECK(strcmp(actions_click(TGT_FILELINE), "edit {file} +{line}") == 0);

    char out[100];
    target_t p = { TGT_PATH, 0, 9, "notes.txt" };
    CHECK(actions_expand("cat {}", &p, out, sizeof out) == 13 && strcmp(out, "cat notes.txt") == 0);
    target_t fl = { TGT_FILELINE, 0, 10, "kernel/win.c:210" };
    CHECK(actions_expand("edit {file} +{line}", &fl, out, sizeof out) > 0 && strcmp(out, "edit kernel/win.c +210") == 0);
    CHECK(actions_expand("cat {}", &p, out, 5) == -1);
    CHECK(actions_expand("echo {{}}", &p, out, sizeof out) > 0 && strcmp(out, "echo {notes.txt}") == 0);

    CHECK(actions_set_click(TGT_PATH, "edit {}") == 0 && strcmp(actions_click(TGT_PATH), "edit {}") == 0);
    CHECK(actions_set_click(TGT_PATH, "") == -1 && actions_set_click(TGT_NONE, "x") == -1);
    char too_long[100]; memset(too_long, 'x', 99); too_long[99] = 0;
    CHECK(actions_set_click(TGT_PATH, too_long) == -1 && strcmp(actions_click(TGT_PATH), "edit {}") == 0);

    CHECK(actions_type_from_name("url") == TGT_URL && actions_type_from_name("nope") == -1);
    CHECK(strcmp(actions_type_name(TGT_IP), "ip") == 0);

    char text[1024];
    CHECK(actions_serialize(text, sizeof text) > 0);
    CHECK(strstr(text, "path edit {}\n") != 0);
    actions_init();
    CHECK(strcmp(actions_click(TGT_PATH), "edit {}") == 0);

    int bad = 0;
    for (char *s = text; *s; ) {
        char line[ACT_CMD_MAX + 32]; int n = 0;
        while (*s && *s != '\n' && n < (int)sizeof line - 1) line[n++] = *s++;
        line[n] = 0; if (*s == '\n') s++;
        if (actions_parse_line(line) != 0) bad++;
    }
    CHECK(bad == 0 && strcmp(actions_click(TGT_PATH), "edit {}") == 0);
    CHECK(actions_parse_line("") == 0 && actions_parse_line("# note") == 0);
    CHECK(actions_parse_line("bogus x") == -1 && actions_parse_line("path") == -1);
    CHECK(actions_serialize(text, 10) == -1);

    printf("target_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
