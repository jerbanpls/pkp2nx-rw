// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/bisect.h>
#include <o2n/util.h>

/* The digits of an index, written in twos. */
enum { DIGITS = 32 };

/* One phase with everything, then two for each digit that the largest index has. */
uint32_t o2n_bisect_phases(uint32_t n)
{
    const uint32_t largest = n > 2 ? n - 1 : 1;
    return 1 + 2 * (DIGITS - (uint32_t)__builtin_clz(largest));
}

/* The odd phase of a pair leaves out the ones, the even phase the zeros. */
bool o2n_bisect_skips(uint32_t phase, uint32_t index)
{
    if (phase == 0 || phase > 2 * DIGITS) return false;
    const uint32_t digit = index >> (phase - 1) / 2 & 1;
    return digit == phase % 2;
}

static const char *next_key(const char *s)
{
    while (*s == ',') s = o2n_skip_blanks(s + 1);
    return s;
}

static bool ends_key(char c)
{
    return c == 0 || c == ',' || c == ' ' || c == '\t';
}

bool o2n_bisect_add_keys(const char *line, uint64_t *keys, uint32_t *n, uint32_t max)
{
    for (const char *s = next_key(o2n_skip_blanks(line)); *s; s = next_key(o2n_skip_blanks(s))) {
        uint64_t key = 0;
        for (const char *const end = s + 16; s != end; ++s) {
            const unsigned digit = o2n_hex_digit(*s); /* the end of the text is none */
            if (digit > 15) return false;
            key = key << 4 | digit;
        }
        if (!ends_key(*s) || *n >= max) return false;
        keys[(*n)++] = key;
    }
    return true;
}
