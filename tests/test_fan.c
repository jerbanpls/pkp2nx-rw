// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The fan's speeds (o2n/fan.h): never slower when it is hotter, full speed in time, no step up that a warm-up would play as a jump.
#include "o2n/fan.h"

#include <assert.h>
#include <math.h>

int main(void)
{
    for (uint32_t c = O2N_FAN_QUIET; c < O2N_FAN_CHOICES; ++c) {
        float last = 0.0f;
        for (float t = -10.0f; t <= 110.0f; t += 0.25f) {
            const float level = o2n_fan_level(c, t);
            assert(level >= last && level <= 1.0f);
            if (c > O2N_FAN_QUIET) assert(level >= o2n_fan_level(c - 1, t));
            last = level;
        }
        assert(o2n_fan_level(c, 75.0f) == 1.0f);
        assert(o2n_fan_level(c, NAN) == 0.0f);
    }
    assert(o2n_fan_next(0.2f, 0.9f) == 0.9f);
    assert(fabsf(o2n_fan_next(0.9f, 0.2f) - 0.89f) < 1e-5f);
    assert(o2n_fan_next(0.205f, 0.2f) == 0.2f);
    return 0;
}
