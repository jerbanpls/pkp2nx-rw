/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdint.h>
#include <string.h>

static inline uint32_t o2n_bl_gob_offset(uint32_t x, uint32_t y)
{
    return ((x & 0x20u) << 3) | ((y & 6u) << 5) | ((x & 0x10u) << 1) | ((y & 1u) << 4) |
           (x & 0xFu);
}

static inline uint32_t o2n_bl_level_tile_h(uint32_t tile_h, uint32_t rows)
{
    while (tile_h != 0 && rows <= (8u << (tile_h - 1u)))
        --tile_h;
    return tile_h;
}

static inline uint64_t o2n_bl_offset(uint32_t x, uint32_t y, uint32_t width_bytes, uint32_t tile_h)
{
    uint32_t gobs_x     = (width_bytes + 63u) / 64u;
    uint32_t block_rows = 8u << tile_h;
    uint64_t block      = (uint64_t)(y / block_rows) * gobs_x + x / 64u;
    return (block << (9u + tile_h)) + (uint64_t)((y % block_rows) / 8u) * 512u +
           o2n_bl_gob_offset(x % 64u, y % 8u);
}

static inline uint64_t o2n_bl_size(uint32_t width_bytes, uint32_t rows, uint32_t tile_h)
{
    uint32_t block_rows = 8u << tile_h;
    uint64_t blocks = (uint64_t)((rows + block_rows - 1u) / block_rows) * ((width_bytes + 63u) / 64u);
    return blocks << (9u + tile_h);
}

static inline void o2n_bl_read(const uint8_t *base, uint32_t width_bytes, uint32_t tile_h,
                               uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t *out)
{
    for (uint32_t r = 0; r < h; ++r) {
        uint8_t *d = out + (uint64_t)r * w;
        for (uint32_t c = 0; c < w;) {
            uint32_t n = 16u - ((x + c) & 15u);
            if (n > w - c)
                n = w - c;
            memcpy(d + c, base + o2n_bl_offset(x + c, y + r, width_bytes, tile_h), n);
            c += n;
        }
    }
}
