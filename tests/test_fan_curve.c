// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The fan's speeds (src/fan/curve.h): never slower when it is hotter, full speed in time, a safe answer to a broken file.
#include "fan/curve.h"

#include <assert.h>
#include <math.h>

int main(void)
{
    for (int c = 0; c < FAN_CHOICES; ++c) {
        float last = 0.0f;
        for (float t = -10.0f; t <= 110.0f; t += 0.25f) {
            const float level = fan_level(c, t);
            assert(level >= last && level <= 1.0f);
            if (c > 0) assert(level >= fan_level(c - 1, t));
            last = level;
        }
        assert(fan_level(c, 75.0f) == 1.0f);
        assert(fan_choice(fan_words[c]) == c);
    }
    assert(fan_level(1, NAN) == 0.0f);
    assert(fabsf(fan_level(1, 47.0f) - 0.35f) < 1e-5f);
    assert(fan_choice("fan = cool\n") == 2 && fan_choice("") == 1 && fan_choice("fan = loud\n") == 1);
    assert(fan_next(0.2f, 0.9f) == 0.9f);
    assert(fabsf(fan_next(0.9f, 0.2f) - 0.89f) < 1e-5f);
    assert(fan_next(0.205f, 0.2f) == 0.2f);
    return 0;
}
