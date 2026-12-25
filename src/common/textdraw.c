// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/textdraw.h>

static uint32_t visible(uint32_t start, uint32_t extent, uint32_t bound)
{
    if (start >= bound) return 0;
    return extent < bound-start ? extent : bound-start;
}

/* The rows of bits of a character; of ? for one that the font lacks. */
static const uint16_t *glyph(const O2nFont *font, unsigned char ch)
{
    static const uint16_t empty[O2N_GLYPH_H];
    uint32_t index = ch-font->first;
    if (ch<32 || ch==127 || index >= font->count) index = '?'-font->first;
    return index < font->count ? font->glyphs+index*O2N_GLYPH_H : empty;
}

void o2n_draw_text(const O2nCanvas *c, uint32_t x, uint32_t y, const char *s,
                   const O2nFont *font, uint32_t ink, uint32_t paper)
{
    const uint32_t rows = visible(y,O2N_GLYPH_H,c->height);
    for (uint32_t cols; rows && *s && x < c->width; ++s, x += cols) {
        const uint16_t *bits = glyph(font,(unsigned char)*s);
        cols = visible(x,O2N_GLYPH_W,c->width);
        for (uint32_t row=0; row<rows; ++row) {
            uint32_t *dst = c->px+(size_t)(y+row)*c->stride+x;
            for (uint32_t col=0; col<cols; ++col)
                dst[col] = bits[row]<<col & 0x8000 ? ink : paper;
        }
    }
}
