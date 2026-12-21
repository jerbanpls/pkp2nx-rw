// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/bisect.h>

uint32_t o2n_bisect_phases(uint32_t n)
{
    uint32_t highest = n>1 ? n-1 : 1;
    unsigned phases = 1;
    do {
        phases += 2;
        highest >>= 1;
    } while (highest);
    return phases;
}

bool o2n_bisect_skips(uint32_t phase, uint32_t index)
{
    if (!phase || phase>64) return false;
    unsigned bit = (phase-1)/2;
    return ((index>>bit)&1) == (phase&1);
}

static bool separator(char c)
{
    return c==',' || c==' ' || c=='\t';
}

bool o2n_bisect_add_keys(const char *s, uint64_t *keys, uint32_t *n, uint32_t max)
{
    while (*s) {
        if (separator(*s)) {
            ++s;
            continue;
        }
        if (*n >= max) return false;
        uint64_t key = 0;
        for (unsigned j=0; j<16; ++j) {
            unsigned c = (unsigned char)*s++;
            unsigned value = c-'0';
            if (value>9) {
                unsigned letter = (c|32)-'a';
                if (letter>5) return false;
                value = letter+10;
            }
            key = (key<<4) | value;
        }
        if (*s && !separator(*s)) return false;
        keys[(*n)++] = key;
    }
    return true;
}
