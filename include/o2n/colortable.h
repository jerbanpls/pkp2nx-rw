/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* A color table of our own for the game's last scene pass: it changes the
   colors of the 3D picture, not of what is drawn over it (menus, text).
   For passes that can look the finished color up in a second 3D table, with a
   weight in a uniform buffer that is 0 while the game has no such table. A
   color goes in as linear light to the power of 1 / 2.2, red along x, and
   comes out as linear light. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define O2N_COLOR_TABLE_SIDE 32u
#define O2N_COLOR_TABLE_TEXELS (O2N_COLOR_TABLE_SIDE * O2N_COLOR_TABLE_SIDE * O2N_COLOR_TABLE_SIDE)

typedef struct {
    const uint64_t *shaders; /* the keys of the pass's pixel shaders; must stay */
    uint32_t shader_count;
    uint8_t texture;  /* the texture slot of the second table, */
    uint8_t uniform;  /* and the uniform buffer slot with its weight, */
    uint16_t weight;  /* a float at this byte */
    float matrix[9];  /* linear light in, linear light out, by rows */
} O2nColorTable;

/* The table of m, as sRGB bytes in RGBA order. */
void o2n_color_table_fill(uint32_t *texels, const float m[9]);

/* From the next picture on; NULL: the game's own colors. Any thread. */
void o2n_color_table_set(const O2nColorTable *table);

#ifdef __cplusplus
}
#endif
