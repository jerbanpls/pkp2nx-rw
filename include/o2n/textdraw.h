/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Rectangles and text in a 32-bit pixel buffer. */
#define O2N_GLYPH_W 16u
#define O2N_GLYPH_H 16u

typedef struct {
    const uint16_t *glyphs;          /* a row of bits per line */
    uint32_t first;                  /* first character */
    uint32_t count;                  /* how many */
} O2nFont;

/* What is drawn on. */
typedef struct {
    uint32_t *px;
    uint32_t stride;                 /* pixels from a line to the next */
    uint32_t width, height;          /* nothing is drawn beyond these */
} O2nCanvas;

/* both clip to the canvas; the text call returns how many cells it drew */
void o2n_fill_rect(const O2nCanvas *c, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t colour);
uint32_t o2n_draw_text(const O2nCanvas *c, uint32_t x, uint32_t y, const char *s,
                       const O2nFont *font, uint32_t fg, uint32_t bg);
