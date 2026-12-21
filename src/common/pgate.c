// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/pgate.h>

#define REFRESH O2N_PGATE_FRAME_US

uint32_t o2n_pgate_k_max(uint32_t limit)
{
    return limit && limit < O2N_PGATE_KMAX ? limit : O2N_PGATE_KMAX;
}

uint32_t o2n_pgate_k_min(uint32_t fps, uint32_t limit)
{
    uint32_t ceiling = o2n_pgate_k_max(limit);
    uint32_t interval = fps ? 1 + 59/fps : 1;
    return interval < ceiling ? interval : ceiling;
}

bool o2n_pgate_frame(O2nPgateFrames *state, uint32_t k, bool own)
{
    ++state->frames;
    unsigned span = ++state->since;
    if (span < k) return false;
    if (!own && k > 1) {
        if (span < 2*k-1) {
            ++state->waited;
            return false;
        }
        ++state->forced;
    }
    state->last_group = span;
    state->since = 0;
    ++state->shown;
    return true;
}

void o2n_pgate_restart(O2nPgateFrames *state)
{
    state->since = 0;
}

void o2n_pgate_ctl_init(O2nPgateCtl *ctl, uint32_t fps, uint32_t limit)
{
    uint32_t start = o2n_pgate_k_min(fps, limit);
    *ctl = (O2nPgateCtl){.k = start, .k_min = start, .k_max = o2n_pgate_k_max(limit),
                         .spare_need = O2N_PGATE_SPARE_N};
}

uint32_t o2n_pgate_ctl_note_fewer(O2nPgateCtl *ctl, uint32_t group, uint64_t elapsed,
                                  uint64_t work, uint64_t smaller)
{
    ++ctl->groups;
    uint64_t cost = work > elapsed ? work : elapsed;
    uint64_t budget = (uint64_t)group * REFRESH;
    if (ctl->since_down && ++ctl->since_down > O2N_PGATE_SPARE_N) {
        ctl->since_down = 0;
        ctl->spare_need = O2N_PGATE_SPARE_N;
    }
    if (cost > budget + O2N_PGATE_HITCH_US) {
        ++ctl->hitches;
        ctl->spare = 0;
        return ctl->k;
    }
    if (ctl->settle) {
        --ctl->settle;
        return ctl->k;
    }
    int64_t debt = ctl->lag_us - (ctl->lag_us >> 3) + (int64_t)cost - (int64_t)budget;
    ctl->lag_us = debt > 0 ? debt : 0;
    if (debt > O2N_PGATE_LAG_US && ctl->k < ctl->k_max) {
        if (ctl->since_down && ctl->spare_need < O2N_PGATE_SPARE_MAX)
            ctl->spare_need *= 2;
        ctl->since_down = 0;
        ++ctl->ups;
        ++ctl->k;
    } else if (ctl->k > ctl->k_min && smaller && smaller <= (ctl->k-1)*REFRESH*3/4 &&
               debt < REFRESH/2) {
        if (++ctl->spare < ctl->spare_need) return ctl->k;
        ctl->settle = O2N_PGATE_SETTLE_N;
        ctl->since_down = 1;
        ++ctl->downs;
        --ctl->k;
    } else {
        ctl->spare = 0;
        return ctl->k;
    }
    ctl->lag_us = 0;
    ctl->spare = 0;
    return ctl->k;
}

uint32_t o2n_pgate_ctl_note(O2nPgateCtl *ctl, uint32_t group, uint64_t elapsed, uint64_t work)
{
    return o2n_pgate_ctl_note_fewer(ctl, group, elapsed, work, work);
}

void o2n_steps_init(O2nSteps *steps, uint32_t fps, uint32_t limit)
{
    *steps = (O2nSteps){.k_min=o2n_pgate_k_min(fps,limit), .k_max=o2n_pgate_k_max(limit)};
}

uint32_t o2n_steps_next(O2nSteps *steps, uint64_t duration)
{
    unsigned count = steps->k_min;
    const int half = REFRESH/2;
    if (duration && duration <= O2N_STEPS_GAP_US) {
        int time = (int)duration + steps->carry_us;
        unsigned rounded = (time + half) / REFRESH;
        if (rounded > count) count = rounded > steps->k_max ? steps->k_max : rounded;
        int residual = time - (int)(count*REFRESH);
        steps->carry_us = residual > half ? half : residual < -half ? -half : residual;
    } else {
        steps->carry_us = 0;
        if (duration) ++steps->gaps;
    }
    ++steps->frames;
    steps->steps += count;
    ++steps->by_k[count];
    return count;
}

int o2n_sgt_step(O2nSgtCount *state, uint64_t ns, uint64_t high, uint64_t low,
                 uint32_t down, uint32_t up)
{
    if (ns > high) {
        state->count = state->count < 0 ? state->count-1 : -1;
        if ((uint32_t)-state->count >= down) {
            state->count = 0;
            state->shrunk = true;
            return 0;
        }
    } else if (ns < low) {
        state->count = state->count > 0 ? state->count+1 : 1;
        if ((uint32_t)state->count >= up) {
            state->count = 0;
            if (state->shrunk) return 1;
        }
    } else state->count = 0;
    return -1;
}

uint64_t o2n_repeat_hash(const void *p, uint32_t n, uint64_t seed)
{
    const uint8_t *bytes = p;
    uint64_t result = UINT64_C(14695981039346656037) ^ seed;
    for (uint32_t i = 0; i < n; ++i)
        result = (result ^ bytes[i]) * UINT64_C(1099511628211);
    return result ? result : 1;
}

/* Preserve an existing match, otherwise select an unused or oldest slot. */
static unsigned position(const O2nRepeat *table, uint64_t key)
{
    unsigned start = (key * UINT64_C(11400714819323198485)) >> 54;
    unsigned oldest = start;
    for (unsigned step = 0; step < O2N_REPEAT_PROBE; ++step) {
        unsigned index = (start + step) % O2N_REPEAT_SLOTS;
        const O2nRepeatEntry *slot = table->e + index;
        if (!slot->key || slot->key == key) return index;
        if (slot->last < table->e[oldest].last) oldest = index;
    }
    return oldest;
}

bool o2n_repeat_seen(O2nRepeat *table, uint64_t key, uint32_t gen)
{
    O2nRepeatEntry *slot = table->e + position(table,key);
    bool changed = slot->key != key;
    bool recent = changed && slot->key && gen-slot->last <= 1;
    if (changed || slot->last != gen) {
        unsigned run = !changed && slot->last+1 == gen ? slot->streak+1 : 1;
        *slot = (O2nRepeatEntry){key, gen, run};
    }
    return recent;
}

uint32_t o2n_repeat_streak(const O2nRepeat *table, uint64_t key, uint32_t gen)
{
    const O2nRepeatEntry *slot = table->e + position(table,key);
    return slot->key == key && slot->last == gen ? slot->streak : 0;
}

uint32_t o2n_repeat_age(const O2nRepeat *table, uint64_t key, uint32_t gen)
{
    const O2nRepeatEntry *slot = table->e + position(table,key);
    return slot->key == key && slot->last <= gen ? gen-slot->last : UINT32_MAX;
}
