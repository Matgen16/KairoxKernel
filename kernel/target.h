#ifndef TARGET_H
#define TARGET_H

#include <stdint.h>

#define TGT_NONE      0
#define TGT_PATH      1
#define TGT_DIR       2
#define TGT_URL       3
#define TGT_FILELINE  4
#define TGT_COMMAND   5
#define TGT_WORD      6
#define TGT_CUSTOM    7
#define TGT_IP        8
#define TGT_NUMBER    9
#define TGT_TYPE_COUNT 10

#define TGT_VALUE_MAX 96

typedef struct {
    int  type;
    int  col, len;
    char value[TGT_VALUE_MAX];
} target_t;

int  target_detect(const uint32_t *cps, int ncols, int col, target_t *out);

void target_set_exists(int (*fn)(const char *name));

#define ACT_CMD_MAX   64
#define ACT_MENU_MAX  8
#define ACT_LABEL_MAX 16

void        actions_init(void);
const char *actions_click(int type);
int         actions_set_click(int type, const char *tmpl);

int         actions_menu(int type, int i, const char **label, const char **cmd);

const char *actions_type_name(int type);
int         actions_type_from_name(const char *name);

int         actions_expand(const char *tmpl, const target_t *t, char *out, int max);

int         actions_serialize(char *out, int max);
int         actions_parse_line(const char *line);

#endif
