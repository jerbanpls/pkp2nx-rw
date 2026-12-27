// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// How fast the fan turns at which temperature of the chip, for each choice in the app (Extras, Fan).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

typedef struct {
    float celsius, level; /* level: 0 to 1 */
} FanPoint;

enum { FAN_CHOICES = 3, FAN_POINTS = 5 };

/* The words in fan.ini, in the order of the app's list. */
static const char *const fan_words[FAN_CHOICES] = {"quiet", "balanced", "cool"};

/* A straight line from point to point. Every choice is at full speed from 75 degrees on. */
static const FanPoint fan_points[FAN_CHOICES][FAN_POINTS] = {
    {{44, 0.00f}, {48, 0.20f}, {58, 0.40f}, {66, 0.65f}, {75, 1.00f}},
    {{38, 0.00f}, {42, 0.25f}, {52, 0.45f}, {60, 0.70f}, {70, 1.00f}},
    {{32, 0.00f}, {36, 0.35f}, {46, 0.60f}, {54, 0.80f}, {62, 1.00f}},
};

/* The choice that a file names ("fan = quiet"); Balanced when it names none. */
static inline int fan_choice(const char *text)
{
    for (int i = 0; i < FAN_CHOICES; ++i)
        if (strstr(text, fan_words[i])) return i;
    return 1;
}

static inline float fan_level(int choice, float celsius)
{
    const FanPoint *const p = fan_points[choice];
    if (!(celsius > p[0].celsius)) return p[0].level;
    for (int i = 1; i < FAN_POINTS; ++i)
        if (celsius < p[i].celsius)
            return p[i - 1].level + (p[i].level - p[i - 1].level) * (celsius - p[i - 1].celsius) /
                                        (p[i].celsius - p[i - 1].celsius);
    return p[FAN_POINTS - 1].level;
}

/* From what the fan does now to what it should do: faster at once, slower a little at a time, so
   that it does not go up and down with every short load. */
static inline float fan_next(float now, float wanted)
{
    const float step = 0.01f;
    return wanted >= now - step ? wanted : now - step;
}
