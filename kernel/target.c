#include "target.h"

static int is_digit(int c)  { return c >= '0' && c <= '9'; }
static int is_alpha(int c)  { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int is_alnum(int c)  { return is_digit(c) || is_alpha(c); }
static int is_wordc(int c)  { return is_alnum(c) || c == '_'; }
static int is_hex(int c)    { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int is_pathc(int c)  { return is_alnum(c) || c == '_' || c == '.' || c == '/' || c == '-' || c == '~' || c == '+' || c == '@' || c == '%'; }
static int lower(int c)     { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int (*exists_fn)(const char *) = 0;
void target_set_exists(int (*fn)(const char *name)) { exists_fn = fn; }

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

static void copy_value(target_t *t, const char *s, int n)
{
    if (n > TGT_VALUE_MAX - 1) n = TGT_VALUE_MAX - 1;
    for (int i = 0; i < n; i++) t->value[i] = s[i];
    t->value[n] = 0;
}

static int starts_with_nocase(const char *s, int n, const char *prefix)
{
    int i = 0;
    for (; prefix[i]; i++) if (i >= n || lower(s[i]) != prefix[i]) return 0;
    return 1;
}

static int all_digits(const char *s, int n)
{
    if (n <= 0) return 0;
    for (int i = 0; i < n; i++) if (!is_digit(s[i])) return 0;
    return 1;
}

static int is_ipv4(const char *s, int n)
{
    int parts = 0, i = 0;
    while (i < n) {
        int start = i, v = 0;
        while (i < n && is_digit(s[i])) { v = v * 10 + (s[i] - '0'); if (v > 255) return 0; i++; }
        if (i == start || i - start > 3) return 0;
        parts++;
        if (i < n) { if (s[i] != '.') return 0; i++; if (i == n) return 0; }
    }
    return parts == 4;
}

static int is_number(const char *s, int n)
{
    if (n > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        for (int i = 2; i < n; i++) if (!is_hex(s[i])) return 0;
        return 1;
    }
    return all_digits(s, n);
}

static int has_extension(const char *s, int n)
{
    int dot = -1;
    for (int i = n - 1; i >= 0; i--) { if (s[i] == '/') break; if (s[i] == '.') { dot = i; break; } }
    if (dot <= 0 || s[dot - 1] == '/') return 0;
    int elen = n - dot - 1;
    if (elen < 1 || elen > 5) return 0;
    int letters = 0;
    for (int i = dot + 1; i < n; i++) { if (!is_alnum(s[i])) return 0; if (is_alpha(s[i])) letters++; }
    return letters > 0;
}

static int all_pathc(const char *s, int n)
{
    if (n <= 0) return 0;
    for (int i = 0; i < n; i++) if (!is_pathc(s[i])) return 0;
    return 1;
}

static int has_slash(const char *s, int n) { for (int i = 0; i < n; i++) if (s[i] == '/') return 1; return 0; }

static int split_fileline(const char *s, int n)
{
    int end = n;
    for (int pass = 0; pass < 2; pass++) {
        int c = end - 1;
        while (c >= 0 && is_digit(s[c])) c--;
        int digits = end - 1 - c;
        if (c < 0 || s[c] != ':' || digits < 1 || digits > 6) return 0;
        end = c;

        if (all_pathc(s, end) && (has_slash(s, end) || has_extension(s, end))) return end;
    }
    return 0;
}

static int classify(const char *s, int n)
{
    if (starts_with_nocase(s, n, "http://") && n > 7)   return TGT_URL;
    if (starts_with_nocase(s, n, "https://") && n > 8)  return TGT_URL;
    if (starts_with_nocase(s, n, "ftp://") && n > 6)    return TGT_URL;
    if (split_fileline(s, n))                           return TGT_FILELINE;
    if (is_ipv4(s, n))                                  return TGT_IP;
    if (is_number(s, n))                                return TGT_NUMBER;
    if (all_pathc(s, n)) {
        if (n > 1 && s[n - 1] == '/')                   return TGT_DIR;
        if (has_slash(s, n) && n > 1)                   return TGT_PATH;
        if (has_extension(s, n))                        return TGT_PATH;
        if (exists_fn && n <= 27) {
            char tmp[32];
            for (int i = 0; i < n; i++) tmp[i] = s[i];
            tmp[n] = 0;
            if (exists_fn(tmp)) return TGT_PATH;
        }
    }
    return TGT_WORD;
}

static int is_lead_trim(int c)  { return c == '(' || c == '[' || c == '{' || c == '<' || c == '"' || c == '\''; }
static int is_trail_trim(int c) { return c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?' ||
                                          c == ')' || c == ']' || c == '}' || c == '>' || c == '"' || c == '\''; }

int target_detect(const uint32_t *cps, int ncols, int col, target_t *out)
{
    out->type = TGT_NONE; out->col = out->len = 0; out->value[0] = 0;
    if (col < 0 || col >= ncols) return 0;

    #define TOKC(i) ((cps[i] > 32 && cps[i] < 127))
    if (!TOKC(col)) return 0;
    int a = col, b = col;
    while (a > 0 && TOKC(a - 1)) a--;
    while (b + 1 < ncols && TOKC(b + 1)) b++;

    char buf[TGT_VALUE_MAX + 8];
    int tl = b - a + 1;
    if (tl > (int)sizeof buf - 1) tl = (int)sizeof buf - 1;
    int ta = a, tb = a + tl - 1;

    while (ta <= tb && is_lead_trim((int)cps[ta])) ta++;
    while (tb >= ta && is_trail_trim((int)cps[tb])) tb--;

    if (col >= ta && col <= tb) {
        int n = tb - ta + 1;
        for (int i = 0; i < n; i++) buf[i] = (char)cps[ta + i];
        buf[n] = 0;
        int type = classify(buf, n);
        if (type != TGT_WORD) {
            out->type = type; out->col = ta; out->len = n;
            if (type == TGT_FILELINE) {
                int pl = split_fileline(buf, n);
                int le = pl + 1;
                while (le < n && is_digit(buf[le])) le++;
                copy_value(out, buf, le);
            } else {
                copy_value(out, buf, n);
            }
            return 1;
        }
    }

    if (!is_wordc((int)cps[col])) return 0;
    int wa = col, wb = col;
    while (wa > 0 && cps[wa - 1] < 127 && is_wordc((int)cps[wa - 1])) wa--;
    while (wb + 1 < ncols && cps[wb + 1] < 127 && is_wordc((int)cps[wb + 1])) wb++;
    int n = wb - wa + 1;
    for (int i = 0; i < n && i < (int)sizeof buf - 1; i++) buf[i] = (char)cps[wa + i];
    buf[n < (int)sizeof buf ? n : (int)sizeof buf - 1] = 0;
    out->type = TGT_WORD; out->col = wa; out->len = n;
    copy_value(out, buf, n);
    return 1;
    #undef TOKC
}

typedef struct { const char *label; const char *cmd; } menu_item_t;

typedef struct {
    const char *name;
    const char *default_click;
    menu_item_t menu[ACT_MENU_MAX];
} type_def_t;

static const type_def_t defs[TGT_TYPE_COUNT] = {

    [TGT_NONE]     = { "none",    "@none",  {
        {"Paste",        "@paste"},
        {"Clear screen", "clear"},
        {"List files",   "ls"},
        {"Shell help",   "help"},
        {0,0}
    } },
    [TGT_PATH]     = { "path",    "edit {}", {
        {"Open",             "edit {}"},
        {"Copy path",        "@copy"},
        {"Insert at prompt", "@type {}"},
        {"Show contents",    "cat {}"},
        {"Run",              "run {}"},
        {"Delete",           "rm {}"},
        {0,0}
    } },
    [TGT_DIR]      = { "dir",     "ls",     {
        {"List",             "ls"},
        {"Copy path",        "@copy"},
        {"Insert at prompt", "@type {}"},
        {0,0}
    } },
    [TGT_URL]      = { "url",     "@copy",  {
        {"Copy link",        "@copy"},
        {"Insert at prompt", "@type {}"},
        {0,0}
    } },
    [TGT_FILELINE] = { "fileline", "edit {file} +{line}", {
        {"Open at line",     "edit {file} +{line}"},
        {"Copy path:line",   "@copy"},
        {"Insert file",      "@type {file}"},
        {"Insert path:line", "@type {}"},
        {0,0}
    } },
    [TGT_COMMAND]  = { "command", "{}",     {
        {"Run",              "{}"},
        {"Copy",             "@copy"},
        {"Edit at prompt",   "@type {}"},
        {0,0}
    } },
    [TGT_WORD]     = { "word",    "@select", {
        {"Copy",             "@copy"},
        {"Insert at prompt", "@type {}"},
        {0,0}
    } },
    [TGT_CUSTOM]   = { "custom",  "@none",  {
        {"Copy",             "@copy"},
        {"Insert at prompt", "@type {}"},
        {0,0}
    } },
    [TGT_IP]       = { "ip",      "ping {}", {
        {"Ping",             "ping {}"},
        {"Copy",             "@copy"},
        {"Insert at prompt", "@type {}"},
        {0,0}
    } },
    [TGT_NUMBER]   = { "number",  "@select", {
        {"Copy",             "@copy"},
        {"Insert at prompt", "@type {}"},
        {0,0}
    } },
};

static char click_tbl[TGT_TYPE_COUNT][ACT_CMD_MAX];

void actions_init(void)
{
    for (int t = 0; t < TGT_TYPE_COUNT; t++) {
        const char *s = defs[t].default_click;
        int i = 0;
        for (; s[i] && i < ACT_CMD_MAX - 1; i++) click_tbl[t][i] = s[i];
        click_tbl[t][i] = 0;
    }
}

const char *actions_click(int type)
{
    if (type < 0 || type >= TGT_TYPE_COUNT) return 0;
    if (!click_tbl[type][0]) actions_init();
    return click_tbl[type];
}

int actions_set_click(int type, const char *tmpl)
{
    if (type <= 0 || type >= TGT_TYPE_COUNT || !tmpl) return -1;
    if (!click_tbl[1][0]) actions_init();
    int n = slen(tmpl);
    if (n == 0 || n >= ACT_CMD_MAX) return -1;
    for (int i = 0; i <= n; i++) click_tbl[type][i] = tmpl[i];
    return 0;
}

int actions_menu(int type, int i, const char **label, const char **cmd)
{
    if (type < 0 || type >= TGT_TYPE_COUNT || i < 0 || i >= ACT_MENU_MAX) return 0;
    const menu_item_t *m = &defs[type].menu[i];
    if (!m->label) return 0;
    *label = m->label; *cmd = m->cmd;
    return 1;
}

const char *actions_type_name(int type)
{
    if (type < 0 || type >= TGT_TYPE_COUNT) return "?";
    return defs[type].name;
}

int actions_type_from_name(const char *name)
{
    for (int t = 1; t < TGT_TYPE_COUNT; t++) if (seq(defs[t].name, name)) return t;
    return -1;
}

int actions_expand(const char *tmpl, const target_t *t, char *out, int max)
{
    int o = 0;

    char file[TGT_VALUE_MAX]; const char *line = "";
    int vl = slen(t->value), colon = -1;
    for (int i = vl - 1; i >= 0; i--) if (t->value[i] == ':') { colon = i; break; }
    if (t->type == TGT_FILELINE && colon > 0) {
        for (int i = 0; i < colon; i++) file[i] = t->value[i];
        file[colon] = 0;
        line = t->value + colon + 1;
    } else {
        for (int i = 0; i <= vl; i++) file[i] = t->value[i];
    }

    for (int i = 0; tmpl[i]; ) {
        const char *rep = 0;
        int skip = 0;
        if (tmpl[i] == '{') {
            if (tmpl[i + 1] == '}')                       { rep = t->value; skip = 2; }
            else if (tmpl[i+1]=='f' && tmpl[i+2]=='i' && tmpl[i+3]=='l' && tmpl[i+4]=='e' && tmpl[i+5]=='}') { rep = file; skip = 6; }
            else if (tmpl[i+1]=='l' && tmpl[i+2]=='i' && tmpl[i+3]=='n' && tmpl[i+4]=='e' && tmpl[i+5]=='}') { rep = line; skip = 6; }
        }
        if (rep) {
            for (int k = 0; rep[k]; k++) { if (o + 1 >= max) return -1; out[o++] = rep[k]; }
            i += skip;
        } else {
            if (o + 1 >= max) return -1;
            out[o++] = tmpl[i++];
        }
    }
    if (o >= max) return -1;
    out[o] = 0;
    return o;
}

int actions_serialize(char *out, int max)
{
    int o = 0;
    for (int t = 1; t < TGT_TYPE_COUNT; t++) {
        const char *name = defs[t].name, *c = actions_click(t);
        int need = slen(name) + 1 + slen(c) + 1;
        if (o + need + 1 > max) return -1;
        for (int i = 0; name[i]; i++) out[o++] = name[i];
        out[o++] = ' ';
        for (int i = 0; c[i]; i++) out[o++] = c[i];
        out[o++] = '\n';
    }
    out[o] = 0;
    return o;
}

int actions_parse_line(const char *line)
{
    while (*line == ' ') line++;
    if (*line == 0 || *line == '#') return 0;
    char name[16]; int n = 0;
    while (*line && *line != ' ' && n < 15) name[n++] = *line++;
    name[n] = 0;
    while (*line == ' ') line++;
    int type = actions_type_from_name(name);
    if (type < 0 || !*line) return -1;
    return actions_set_click(type, line);
}
