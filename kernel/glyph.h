#ifndef GLYPH_H
#define GLYPH_H

#include <stdint.h>

#define GLYPH_WIDTH 8
#define GLYPH_HEIGHT 16

const uint8_t *glyph_for(uint32_t cp);

int glyph_is_blank(const uint8_t *g);

uint32_t cp437_to_unicode(uint8_t b);

uint32_t utf8_next(const char **s);

void glyph_init(void);

#endif
