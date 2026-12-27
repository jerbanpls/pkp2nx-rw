// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The fan's speeds (o2n/fan.h): never slower than the console's own, never between off and the slowest speed, no jumps, no
// switching on and off.
#include "o2n/fan.h"

#include <assert.h>
#include <math.h>

/* The console's own fan by the temperature: 20 % up to 41 degrees was read on a Switch V2; the rest is the table that people
   have published for it. */
static float console_level(float t)
{
    if (t < 43.0f) return 0.20f;
    if (t < 53.0f) return 0.20f + 0.40f * (t - 43.0f) / 10.0f;
    return t < 58.0f ? 0.60f + 0.40f * (t - 53.0f) / 5.0f : 1.0f;
}

static void curves(void)
{
    for (uint32_t c = O2N_FAN_BALANCED; c < O2N_FAN_CHOICES; ++c) {
        float last = 0.0f;
        for (float t = -10.0f; t <= 110.0f; t += 0.25f) {
            const float level = o2n_fan_level(c, t);
            assert(level >= last && level >= O2N_FAN_SLOWEST && level <= 1.0f);
            assert(level + 1e-4f >= console_level(t));
            if (c > O2N_FAN_BALANCED) assert(level >= o2n_fan_level(c - 1, t));
            last = level;
        }
        assert(o2n_fan_level(c, NAN) == 1.0f);
    }
    assert(o2n_fan_level(O2N_FAN_COOL, 46.0f) < 0.60f); /* warm play, not loud */
}

/* Any weather: temperatures that swing by the second. */
static void swings(void)
{
    for (uint32_t c = O2N_FAN_BALANCED; c < O2N_FAN_CHOICES; ++c) {
        for (float middle = 20.0f; middle < 90.0f; middle += 1.0f) {
            O2nFan f = {0};
            uint32_t turned = 0, since = O2N_FAN_KEEP;
            for (uint32_t i = 0; i < 4000; ++i) {
                const float t = middle + 8.0f * sinf((float)i / 7.0f), before = f.level;
                o2n_fan_step(&f, c, t);
                assert(f.level == 0.0f || (f.level >= O2N_FAN_SLOWEST && f.level <= 1.0f));
                since++;
                if ((before == 0.0f) != (f.level == 0.0f)) {
                    assert(since >= O2N_FAN_KEEP || t >= O2N_FAN_WARM);
                    since = 0;
                    turned++;
                } else if (t < O2N_FAN_HOT) {
                    assert(f.level - before <= 0.0501f);
                }
                assert(before - f.level <= 0.0101f || f.level == 0.0f);
            }
            if (middle >= 41.0f) assert(turned == 1); /* in play it starts once */
        }
    }
}

int main(void)
{
    curves();
    swings();
    O2nFan f = {0};
    for (int i = 0; i < 1000; ++i) o2n_fan_step(&f, O2N_FAN_BALANCED, 31.0f);
    assert(f.level == 0.0f); /* cold: off */
    o2n_fan_step(&f, O2N_FAN_BALANCED, 90.0f);
    o2n_fan_step(&f, O2N_FAN_BALANCED, 90.0f);
    assert(f.level == 1.0f); /* very hot: at once */
    for (int i = 0; i < 1000; ++i) o2n_fan_step(&f, O2N_FAN_BALANCED, 29.0f);
    assert(f.level == O2N_FAN_SLOWEST); /* started: it keeps turning */
    o2n_fan_step(&f, O2N_FAN_BALANCED, 27.0f);
    assert(f.level == 0.0f);
    f = (O2nFan){.level = 0.1f}; /* what the console may have left */
    o2n_fan_step(&f, O2N_FAN_BALANCED, 50.0f);
    assert(f.level == O2N_FAN_SLOWEST);
    return 0;
}
