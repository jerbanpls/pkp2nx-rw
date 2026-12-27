// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The console's fan while Pokopia runs (setting "fan"; the app has it under Extras). The runtime sets it from inside the game's
// process (runtime/fan.c): when the game is closed or suspended nothing of ours runs, and the fan is the console's again.
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The values of the setting. The console: we read the temperature for the log and leave the fan alone. */
enum { O2N_FAN_CONSOLE, O2N_FAN_BALANCED, O2N_FAN_COOL, O2N_FAN_CHOICES };

#define O2N_FAN_TICK_MS 500u

typedef struct {
    float celsius, level; /* level: 0 to 1 */
} O2nFanPoint;
enum { O2N_FAN_POINTS = 5 };

/* The slowest the fan ever turns. It is also what the console gives it by itself in play (Switch V2, chip at 35 to 41 degrees);
   slower, it could stall. */
#define O2N_FAN_SLOWEST 0.20f

/* A straight line from point to point, never below what the console does by itself: tests/test_fan.c has that line. */
static const O2nFanPoint o2n_fan_points[O2N_FAN_CHOICES][O2N_FAN_POINTS] = {
    {{0, 0.00f}}, /* the console's own */
    {{30, O2N_FAN_SLOWEST}, {40, 0.30f}, {50, 0.52f}, {54, 0.70f}, {58, 1.00f}},
    {{30, O2N_FAN_SLOWEST}, {35, 0.35f}, {45, 0.55f}, {52, 0.75f}, {58, 1.00f}},
};

/* How fast the fan turns when the chip has this temperature. Without one: as fast as it can. */
static inline float o2n_fan_level(uint32_t choice, float celsius)
{
    const O2nFanPoint *const p = o2n_fan_points[choice];
    if (celsius <= p[0].celsius) return p[0].level;
    for (int i = 1; i < O2N_FAN_POINTS; ++i)
        if (celsius < p[i].celsius)
            return p[i - 1].level + (p[i].level - p[i - 1].level) * (celsius - p[i - 1].celsius) /
                                        (p[i].celsius - p[i - 1].celsius);
    return p[O2N_FAN_POINTS - 1].level;
}

/* It starts at one temperature and stops at a lower one, and keeps to either for a while: starting is what wears a fan. */
#define O2N_FAN_START 33.0f
#define O2N_FAN_STOP 28.0f
#define O2N_FAN_WARM 45.0f /* from here on it starts without waiting */
#define O2N_FAN_HOT 70.0f  /* from here on it goes up at once */
#define O2N_FAN_KEEP (30000u / O2N_FAN_TICK_MS)

typedef struct {
    float level;   /* 0, or O2N_FAN_SLOWEST to 1 */
    uint32_t kept; /* ticks since it started or stopped */
} O2nFan;

/* One tick. Up in small steps, down in smaller ones, so that it does not follow every short load. */
static inline void o2n_fan_step(O2nFan *f, uint32_t choice, float celsius)
{
    const float up = 0.05f, down = 0.01f;
    if (f->kept < O2N_FAN_KEEP) f->kept++;
    if (f->level < O2N_FAN_SLOWEST) {
        if (celsius < O2N_FAN_START || (f->kept < O2N_FAN_KEEP && celsius < O2N_FAN_WARM)) {
            f->level = 0.0f;
            return;
        }
        *f = (O2nFan){.level = O2N_FAN_SLOWEST};
        return;
    }
    if (celsius < O2N_FAN_STOP && f->level <= O2N_FAN_SLOWEST && f->kept >= O2N_FAN_KEEP) {
        *f = (O2nFan){0};
        return;
    }
    const float wanted = o2n_fan_level(choice, celsius);
    if (wanted > f->level)
        f->level = celsius >= O2N_FAN_HOT || wanted < f->level + up ? wanted : f->level + up;
    else
        f->level = wanted > f->level - down ? wanted : f->level - down;
}

/* runtime/fan.c. Opens the services, while sm still answers the launcher. */
void o2n_fan_open(uint32_t choice);
/* Every O2N_FAN_TICK_MS from one thread. */
void o2n_fan_tick(void);
/* One line about the time since the last call, for the frame pacing summary. */
void o2n_fan_log(void);
