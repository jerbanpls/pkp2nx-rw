/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdint.h>
#include <string.h>

/* Block-linear memory: 64 x 8 byte GOBs, stacked 2^tile_h high into a block,
   blocks side by side in rows. A GOB is 32 sectors of 16 bytes in a row. */

/* where byte x, y of a GOB is; the sector number's bits are y0 x4 y1 y2 x5 */
static inline uint32_t o2n_bl_gob_offset(uint32_t x, uint32_t y)
{
    uint32_t sector = (y & 1u) | (x >> 4 & 1u) << 1 | (y >> 1 & 3u) << 2 | (x >> 5 & 1u) << 4;
    return sector * 16u + x % 16u;
}

/* GOBs that a row of pixels touches */
static inline uint32_t o2n_bl_row_gobs(uint32_t width_bytes)
{
    return (width_bytes >> 6) + (width_bytes % 64u != 0u);
}

/* the lowest block a level of so many rows fits in, at most the texture's */
static inline uint32_t o2n_bl_level_tile_h(uint32_t tile_h, uint32_t rows)
{
    uint32_t low = 0;
    while (low < tile_h && 8u << low < rows)
        low++;
    return low;
}

/* where the GOB row of line y starts */
static inline uint64_t o2n_bl_line(uint32_t y, uint32_t width_bytes, uint32_t tile_h)
{
    uint32_t gob_row = y >> 3;
    uint64_t above   = (uint64_t)(gob_row >> tile_h) * o2n_bl_row_gobs(width_bytes);
    return ((above << tile_h) + (gob_row & ((1u << tile_h) - 1u))) << 9;
}

static inline uint64_t o2n_bl_offset(uint32_t x, uint32_t y, uint32_t width_bytes, uint32_t tile_h)
{
    return o2n_bl_line(y, width_bytes, tile_h) + ((uint64_t)(x >> 6) << (9u + tile_h)) +
           o2n_bl_gob_offset(x % 64u, y % 8u);
}

/* bytes of a level: whole blocks */
static inline uint64_t o2n_bl_size(uint32_t width_bytes, uint32_t rows, uint32_t tile_h)
{
    uint32_t shift = 3u + tile_h;
    uint64_t high  = (rows >> shift) + ((rows & ((1u << shift) - 1u)) != 0u);
    return (high * o2n_bl_row_gobs(width_bytes)) << (9u + tile_h);
}

/* copies the rectangle x, y, w x h (bytes) out, line after line */
static inline void o2n_bl_read(const uint8_t *base, uint32_t width_bytes, uint32_t tile_h,
                               uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t *out)
{
    const uint32_t end = x + w;
    for (uint32_t line = y; line - y < h; line++) {
        const uint8_t *gobs = base + o2n_bl_line(line, width_bytes, tile_h);
        for (uint32_t at = x, next; at < end; at = next) {
            next = (at | 15u) + 1u; /* the rest of this sector */
            if (next > end)
                next = end;
            memcpy(out, gobs + ((uint64_t)(at >> 6) << (9u + tile_h)) +
                            o2n_bl_gob_offset(at % 64u, line % 8u), next - at);
            out += next - at;
        }
    }
}
