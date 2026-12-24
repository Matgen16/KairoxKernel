#ifndef CLIP_H
#define CLIP_H

#include <stdint.h>

#define CLIP_MAX 1024

uint32_t clip_set(const char *data, uint32_t len);

uint32_t clip_get(char *buf, uint32_t max);

uint32_t clip_len(void);

#endif
