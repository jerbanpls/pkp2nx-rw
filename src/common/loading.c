// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/loading.h>

#include <o2n/codec.h>
#include <string.h>

/* A picture stays for two looks before the screen goes; black again for this
   long brings it back (a logo came first), until a picture stood this long. */
#define BLACK_AGAIN_MS 400u
#define SETTLED_MS 5000u
#define LONGEST_MS 180000u
/* Without a last start to go by, the bar slows down on its way: half after this long. */
#define HALF_MS 35000u

/* 4 bytes "PKL1", a palette of 256 RGBA8 colours, then LZ4: one index a pixel. */
#define PALETTE_AT 4u
#define DATA_AT (PALETTE_AT + 256u * 4u)

bool o2n_loading_unpack(const uint8_t *packed, size_t size, uint32_t *px)
{
    if (size <= DATA_AT || memcmp(packed, "PKL1", 4))
        return false;
    uint32_t palette[256];
    memcpy(palette, packed + PALETTE_AT, sizeof palette);
    /* The indexes go to the end of px: pixel i never overwrites one after i. */
    const uint8_t *index = (const uint8_t *)px + O2N_LOADING_PIXELS * 3u;
    if (o2n_lz4_decompress(packed + DATA_AT, size - DATA_AT, (uint8_t *)px + O2N_LOADING_PIXELS * 3u,
                           O2N_LOADING_PIXELS) != (long)O2N_LOADING_PIXELS)
        return false;
    for (uint32_t i = 0; i < O2N_LOADING_PIXELS; i++)
        px[i] = palette[index[i]];
    return true;
}

/* Colours are 0xAABBGGRR; share of 256 of c over what is there. */
static void mix(uint32_t *at, uint32_t c, uint32_t share)
{
    uint32_t v = *at, out = 0xff000000u;
    for (uint32_t s = 0; s < 24; s += 8)
        out |= (((v >> s & 255u) * (256u - share) + (c >> s & 255u) * share) >> 8) << s;
    *at = out;
}

/* A round spot, or with half > 0 a lying pill; its edge is one pixel soft. */
static void pill(uint32_t *px, float x, float y, float half, float r, uint32_t c)
{
    int x0 = (int)(x - half - r) - 1, x1 = (int)(x + half + r) + 2;
    int y0 = (int)(y - r) - 1, y1 = (int)(y + r) + 2;
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > (int)O2N_LOADING_BAR_W ? (int)O2N_LOADING_BAR_W : x1;
    y1 = y1 > (int)O2N_LOADING_BAR_H ? (int)O2N_LOADING_BAR_H : y1;
    for (int v = y0; v < y1; v++) {
        for (int u = x0; u < x1; u++) {
            float dx = (float)u - x, dy = (float)v - y;
            dx = dx > half ? dx - half : dx < -half ? dx + half : 0.0f;
            float in = (r * r - dx * dx - dy * dy) / (2.0f * r) + 0.5f;
            if (in > 0.0f)
                mix(&px[(size_t)v * O2N_LOADING_BAR_W + (size_t)u], c,
                    in >= 1.0f ? 256u : (uint32_t)(in * 256.0f));
        }
    }
}

void o2n_loading_bar(uint32_t *px, const uint32_t *rows, bool dark, uint32_t done, uint64_t ms)
{
    /* The flower's turns: 9 degrees apart, eight of them are one petal. */
    static const float turn[8][2] = {{1.0f, 0.0f},      {0.9877f, 0.1564f}, {0.9511f, 0.3090f},
                                     {0.8910f, 0.4540f}, {0.8090f, 0.5878f}, {0.7071f, 0.7071f},
                                     {0.5878f, 0.8090f}, {0.4540f, 0.8910f}};
    static const float petal[5][2] = {{0.0f, -1.0f}, {0.9511f, -0.3090f}, {0.5878f, 0.8090f},
                                      {-0.5878f, 0.8090f}, {-0.9511f, -0.3090f}};
    const uint32_t edge = dark ? 0xff5c2e2au : 0xffffffffu, track = dark ? 0xff3a2017u : 0xffc9e6d8u;
    const uint32_t fill = dark ? 0xffb88bf2u : 0xff6bc57cu, shine = dark ? 0xffd6b8ffu : 0xffa0dfaau;
    const uint32_t leaf = dark ? 0xffcfe6ffu : 0xffc49effu, heart = dark ? 0xff8ae0ffu : 0xff3dc8ffu;
    for (uint32_t y = 0; y < O2N_LOADING_BAR_H; y++)
        memcpy(px + (size_t)y * O2N_LOADING_BAR_W,
               rows + (size_t)y * O2N_LOADING_W + O2N_LOADING_BAR_X,
               O2N_LOADING_BAR_W * 4u);
    const float mid = O2N_LOADING_BAR_W / 2.0f, y = O2N_LOADING_BAR_H / 2.0f;
    const float left = 32.0f, half = mid - left;
    done = done > 1000u ? 1000u : done;
    const float at = 2.0f * half * (float)done / 1000.0f;
    pill(px, mid, y, half, 15.0f, edge);
    pill(px, mid, y, half, 11.0f, track);
    pill(px, left + at / 2.0f, y, at / 2.0f, 11.0f, fill);
    pill(px, left + at / 2.0f, y - 4.0f, at / 2.0f, 2.5f, shine);
    const float *t = turn[ms / 90u % 8u];
    for (int pass = 0; pass < 2; pass++) {
        for (int k = 0; k < 5; k++) {
            const float dx = petal[k][0] * t[0] - petal[k][1] * t[1];
            const float dy = petal[k][0] * t[1] + petal[k][1] * t[0];
            pill(px, left + at + dx * 13.0f, y + dy * 13.0f, 0.0f, pass ? 9.5f : 12.0f,
                 pass ? leaf : edge);
        }
    }
    pill(px, left + at, y, 0.0f, 7.5f, heart);
}

bool o2n_loading_counts(uint32_t i)
{
    return i % O2N_LOADING_GRID_W < O2N_LOADING_GRID_W * 3u / 4u ||
           i / O2N_LOADING_GRID_W < O2N_LOADING_GRID_H / 2u;
}

void o2n_loading_start(O2nLoading *l, uint64_t last_total)
{
    memset(l, 0, sizeof *l);
    l->up = true;
    l->total = last_total;
}

void o2n_loading_look(O2nLoading *l, bool lit, uint64_t ms)
{
    if (l->over)
        return;
    if (lit != l->lit) {
        l->lit = lit;
        l->changed = ms;
        l->looks = 0;
    }
    l->looks++;
    const uint64_t since = ms - l->changed;
    if (lit && l->looks >= 2)
        l->up = false;
    else if (!lit && since >= BLACK_AGAIN_MS)
        l->up = true;
    if (lit && since >= SETTLED_MS)
        l->over = true;
}

uint32_t o2n_loading_progress(O2nLoading *l, uint64_t bytes, uint64_t ms)
{
    if (ms >= LONGEST_MS) {
        l->over = true;
        l->up = false;
    }
    const uint64_t part = l->total ? bytes * 1000u / l->total : ms * 1000u / (ms + HALF_MS);
    const uint32_t now = part > 970u ? 970u : (uint32_t)part;
    if (now > l->done)
        l->done = now;
    return l->done;
}
