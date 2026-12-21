// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/textdraw.h>

static uint32_t visible(uint32_t start, uint32_t extent, uint32_t bound)
{
    if (start >= bound) return 0;
    return extent < bound-start ? extent : bound-start;
}

void o2n_fill_rect(uint32_t *px, uint32_t stride, uint32_t width, uint32_t height, uint32_t x,
                   uint32_t y, uint32_t w, uint32_t h, uint32_t colour)
{
    unsigned rows = visible(y,h,height), cols = visible(x,w,width);
    if (!cols) return;
    for (unsigned row=0; row<rows; ++row) {
        uint32_t *dst = px+(size_t)(y+row)*stride+x;
        for (unsigned col=0; col<cols; ++col) dst[col] = colour;
    }
}

uint32_t o2n_draw_text(uint32_t *px, uint32_t stride, uint32_t width, uint32_t height,
                       uint32_t x, uint32_t y, const char *s, const O2nFont *font, uint32_t fg,
                       uint32_t bg)
{
    unsigned rows = visible(y,O2N_GLYPH_H,height);
    unsigned cells = 0;
    while (rows && x<width && *s) {
        unsigned ch = (unsigned char)*s++;
        if (ch<32 || ch==127 || ch-font->first >= font->count) ch = '?';
        unsigned index = ch-font->first;
        unsigned cols = visible(x,O2N_GLYPH_W,width);
        for (unsigned row=0; row<rows; ++row) {
            uint16_t bits = index<font->count ? font->glyphs[index*O2N_GLYPH_H+row] : 0;
            uint32_t *dst = px+(size_t)(y+row)*stride+x;
            for (unsigned col=0; col<cols; ++col)
                dst[col] = bits & (0x8000u>>col) ? fg : bg;
        }
        x += cols;
        ++cells;
    }
    return cells;
}
