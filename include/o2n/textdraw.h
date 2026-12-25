/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Text in a 32-bit pixel buffer. */
#define O2N_GLYPH_W 16u /* pixels of a letter, all of one size */
#define O2N_GLYPH_H 16u

/* A font: O2N_GLYPH_H rows for each letter, the highest bit of a row is its left pixel. */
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

/* A line of text from x, y on, ink on paper; what does not fit the canvas is cut off. */
void o2n_draw_text(const O2nCanvas *c, uint32_t x, uint32_t y, const char *s,
                   const O2nFont *font, uint32_t ink, uint32_t paper);
