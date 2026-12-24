#include "clip.h"

static char     buf[CLIP_MAX];
static uint32_t len = 0;

uint32_t clip_set(const char *data, uint32_t n)
{
    if (n > CLIP_MAX) n = CLIP_MAX;
    for (uint32_t i = 0; i < n; i++) buf[i] = data[i];
    len = n;
    return n;
}

uint32_t clip_get(char *out, uint32_t max)
{
    if (max == 0) return 0;
    uint32_t n = len < max - 1 ? len : max - 1;
    for (uint32_t i = 0; i < n; i++) out[i] = buf[i];
    out[n] = 0;
    return n;
}

uint32_t clip_len(void) { return len; }
