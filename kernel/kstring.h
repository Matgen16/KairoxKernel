#ifndef KSTRING_H
#define KSTRING_H

#include <stdint.h>

static inline int kstreq(const char *a, const char *b)
{

    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static inline uint32_t kstrlen(const char *s)
{
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

static inline void kstrcopy(char *dst, const char *src, uint32_t dst_size)
{

    uint32_t i = 0;
    for (; i + 1 < dst_size && src[i]; i++) {
        dst[i] = src[i];
    }
    dst[i] = '\0';
}

#endif
