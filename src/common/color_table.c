/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/colortable.h"

#include <math.h>

/* The color a texel along one side stands for. The outer two stand for 0 and 1,
   not for their centers: a lookup clamps there, and black and white must stay. */
static float node(uint32_t i)
{
    const uint32_t last = O2N_COLOR_TABLE_SIDE - 1;
    const float at = i == 0 ? 0.0f : i == last ? 1.0f : ((float)i + 0.5f) / O2N_COLOR_TABLE_SIDE;
    return powf(at, 2.2f);
}

static uint32_t srgb_byte(float linear)
{
    if (!(linear > 0.0f)) {
        return 0;
    }
    if (linear >= 1.0f) {
        return 255;
    }
    const float s = linear <= 0.0031308f ? linear * 12.92f : 1.055f * powf(linear, 1.0f / 2.4f) - 0.055f;
    return (uint32_t)(s * 255.0f + 0.5f);
}

void o2n_color_table_fill(uint32_t *texels, const float m[9])
{
    float light[O2N_COLOR_TABLE_SIDE];
    for (uint32_t i = 0; i < O2N_COLOR_TABLE_SIDE; i++) {
        light[i] = node(i);
    }
    for (uint32_t i = 0; i < O2N_COLOR_TABLE_TEXELS; i++) {
        const float r = light[i % O2N_COLOR_TABLE_SIDE];
        const float g = light[i / O2N_COLOR_TABLE_SIDE % O2N_COLOR_TABLE_SIDE];
        const float b = light[i / (O2N_COLOR_TABLE_SIDE * O2N_COLOR_TABLE_SIDE)];
        texels[i] = srgb_byte(m[0] * r + m[1] * g + m[2] * b) |
                    srgb_byte(m[3] * r + m[4] * g + m[5] * b) << 8 |
                    srgb_byte(m[6] * r + m[7] * g + m[8] * b) << 16 | 0xFF000000u;
    }
}
