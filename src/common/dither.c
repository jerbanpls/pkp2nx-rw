// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/dither.h>

/* what every entry of a dither pattern is set to */
#define THRESHOLD 0.499f

/* A genuine table is a permutation of an equally spaced ramp. Recover
 * each rank and reject repeats as well as a plain ascending lookup. */
static int permutation(const uint8_t *bytes, unsigned count, float bias, unsigned divisor)
{
    uint64_t seen = 0;
    int scattered = 0;
    for (unsigned i=0; i<count; ++i) {
        float value;
        __builtin_memcpy(&value,bytes+4*i,4);
        if (!(value >= -0.00001f && value < 1.0f)) return 0;
        int rank = (int)(value*divisor - bias + 0.5f);
        if ((unsigned)rank >= count) return 0;
        float error = value - (rank+bias)/divisor;
        if (error < -0.00001f || error > 0.00001f) return 0;
        uint64_t bit = UINT64_C(1)<<rank;
        if (seen & bit) return 0;
        seen |= bit;
        if ((unsigned)rank != i) scattered = 1;
    }
    return scattered;
}

static int tile(const uint8_t *bytes, unsigned count)
{
    return permutation(bytes,count,0,count) || permutation(bytes,count,0.5f,count) ||
           permutation(bytes,count,1,count+1);
}

/* Floats in the table that starts here, 0 if none does. */
static unsigned table_at(const uint8_t *bytes, uint32_t left)
{
    static const uint8_t counts[] = {64, 16}; /* a small one may look like part of a large one */
    for (unsigned i=0; i<sizeof counts; ++i)
        if (left >= 4u*counts[i] && tile(bytes,counts[i])) return counts[i];
    return 0;
}

uint32_t o2n_dither_flatten(uint8_t *constants, uint32_t n, uint32_t *first)
{
    const float flat = THRESHOLD;
    uint32_t tables = 0;
    for (uint32_t at=0; n-at >= 64;) {
        const unsigned floats = table_at(constants+at,n-at);
        if (!floats) {
            at += 16;
            continue;
        }
        if (first && !tables) *first = at;
        ++tables;
        for (const uint32_t end=at+4*floats; at != end; at+=4)
            __builtin_memcpy(constants+at,&flat,sizeof flat);
    }
    return tables;
}
