// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/dither.h>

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

uint32_t o2n_dither_flatten(uint8_t *c, uint32_t n, uint32_t *first)
{
    const float threshold = O2N_DITHER_THRESHOLD;
    unsigned tables = 0, pos = 0;
    while (n-pos >= 64) {
        unsigned words = 0;
        if (n-pos >= 256 && tile(c+pos,64)) words = 64;
        else if (tile(c+pos,16)) words = 16;
        if (!words) {
            pos += 16;
            continue;
        }
        if (!tables && first) *first = pos;
        ++tables;
        for (unsigned i=0; i<words; ++i)
            __builtin_memcpy(c+pos+4*i,&threshold,4);
        pos += words*4;
    }
    return tables;
}
