/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#ifndef O2N_ZHEAT_H
#define O2N_ZHEAT_H

#include <stdbool.h>
#include <stdint.h>

/* A chunk that was compressed and soon needed again is left alone for a while, longer each time. */
#define O2N_ZHEAT_MAX 5u

/* laps to stay away at a level */
static inline uint16_t o2n_zheat_laps(uint8_t level)
{
    return (uint16_t)(2u << level);
}

/* whether the wait is still on (lap numbers wrap) */
static inline bool o2n_zheat_out(uint16_t until, uint16_t now)
{
    return (int16_t)(uint16_t)(until - now) > 0;
}

/* the chunk came back: raise or lower its level */
static inline void o2n_zheat_back(uint8_t *level, uint16_t *until, uint16_t now)
{
    uint8_t l = *level;
    if (l != 0 && (int16_t)(uint16_t)(now - *until) >= (int16_t)o2n_zheat_laps(l))
        --l;
    else if (l < O2N_ZHEAT_MAX)
        ++l;
    if (l == 0)
        l = 1;
    *level = l;
    *until = (uint16_t)(now + o2n_zheat_laps(l));
}

#endif
