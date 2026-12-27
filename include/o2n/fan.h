// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The console's fan while Pokopia runs (setting "fan"; the app has it under Extras). The runtime sets it from inside the game's
// process (runtime/fan.c): when the game is closed or suspended nothing of ours runs, and the fan is the console's again.
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The values of the setting. The console: we read the temperature for the log and leave the fan alone. */
enum { O2N_FAN_CONSOLE, O2N_FAN_QUIET, O2N_FAN_BALANCED, O2N_FAN_COOL, O2N_FAN_CHOICES };

typedef struct {
    float celsius, level; /* level: 0 to 1 */
} O2nFanPoint;
enum { O2N_FAN_POINTS = 5 };

/* A straight line from point to point. Every choice is at full speed from 75 degrees on. */
static const O2nFanPoint o2n_fan_points[O2N_FAN_CHOICES][O2N_FAN_POINTS] = {
    {{0, 0.00f}}, /* the console's own */
    {{44, 0.00f}, {48, 0.20f}, {58, 0.40f}, {66, 0.65f}, {75, 1.00f}},
    {{38, 0.00f}, {42, 0.25f}, {52, 0.45f}, {60, 0.70f}, {70, 1.00f}},
    {{32, 0.00f}, {36, 0.35f}, {46, 0.60f}, {54, 0.80f}, {62, 1.00f}},
};

/* How fast the fan turns when the chip has this temperature. */
static inline float o2n_fan_level(uint32_t choice, float celsius)
{
    const O2nFanPoint *const p = o2n_fan_points[choice];
    if (!(celsius > p[0].celsius)) return p[0].level;
    for (int i = 1; i < O2N_FAN_POINTS; ++i)
        if (celsius < p[i].celsius)
            return p[i - 1].level + (p[i].level - p[i - 1].level) * (celsius - p[i - 1].celsius) /
                                        (p[i].celsius - p[i - 1].celsius);
    return p[O2N_FAN_POINTS - 1].level;
}

/* From what the fan does now to what it should do: faster at once, slower a little at a time, so
   that it does not go up and down with every short load. */
static inline float o2n_fan_next(float now, float wanted)
{
    const float step = 0.01f;
    return wanted >= now - step ? wanted : now - step;
}

/* runtime/fan.c. Opens the services, while sm still answers the launcher. */
void o2n_fan_open(uint32_t choice);
/* Every O2N_FAN_TICK_MS from one thread. */
#define O2N_FAN_TICK_MS 500u
void o2n_fan_tick(void);
/* One line about the time since the last call, for the frame pacing summary. */
void o2n_fan_log(void);
