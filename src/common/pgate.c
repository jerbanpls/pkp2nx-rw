// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/pgate.h>
#include <o2n/util.h>

#define REFRESH O2N_PGATE_FRAME_US

/* The controller's tuning. */
enum {
    LAG_US = 2 * REFRESH,   /* that far behind, k goes up */
    HITCH_US = 3 * REFRESH, /* a group that much over is a hitch, not load */
    SPARE_N = 60,           /* groups with time to spare before k goes down */
    SPARE_MAX = 32 * SPARE_N,
    SETTLE_N = 3,           /* groups not judged after a drop */
};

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
                         .spare_need = SPARE_N};
}

uint32_t o2n_pgate_ctl_note_fewer(O2nPgateCtl *ctl, uint32_t group, uint64_t elapsed,
                                  uint64_t work, uint64_t smaller)
{
    if (!group) return ctl->k;
    ++ctl->groups;
    if (ctl->since_down && ++ctl->since_down > SPARE_N) {
        /* The last drop held: the next one needs the usual proof only. */
        ctl->since_down = 0;
        ctl->spare_need = SPARE_N;
    }
    uint64_t cost = work > elapsed ? work : elapsed;
    uint64_t budget = (uint64_t)group * REFRESH;
    if (cost > budget + HITCH_US) {
        ++ctl->hitches;
        ctl->spare = 0;
        return ctl->k;
    }
    if (group == ctl->k && ctl->settle) {
        --ctl->settle;
    } else if (group >= ctl->k) {
        /* Groups shorter than k say nothing about whether k is enough. */
        int64_t debt = ctl->lag_us - ctl->lag_us/8 + (int64_t)cost - (int64_t)budget;
        ctl->lag_us = debt > 0 ? debt : 0;
        if (debt > (int64_t)LAG_US && ctl->k < ctl->k_max) {
            if (ctl->since_down) {
                /* Dropped too early: ask for twice the proof next time. */
                uint32_t twice = 2*ctl->spare_need;
                ctl->spare_need = twice < SPARE_MAX ? twice : SPARE_MAX;
                ctl->since_down = 0;
            }
            ++ctl->ups;
            ++ctl->k;
            ctl->lag_us = 0;
            ctl->spare = ctl->settle = 0;
            return ctl->k;
        }
    }
    bool fits = work && smaller && group <= ctl->k && ctl->k > ctl->k_min &&
                ctl->lag_us < (int64_t)(REFRESH/2) &&
                smaller*4 < (uint64_t)(ctl->k-1)*REFRESH*3;
    ctl->spare = fits ? ctl->spare+1 : 0;
    if (ctl->spare >= ctl->spare_need) {
        --ctl->k;
        ++ctl->downs;
        ctl->lag_us = 0;
        ctl->spare = 0;
        ctl->settle = SETTLE_N;
        ctl->since_down = 1;
    }
    if (ctl->k < ctl->k_min) ctl->k = ctl->k_min;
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
    /* Below zero: frames too slow in a row. A fast frame takes one of them
       away; a slow one ends a run of fast ones. */
    if (ns > high) {
        state->count = (state->count < 0 ? state->count : 0) - 1;
        if (-(int64_t)state->count < (int64_t)down) return -1;
        state->count = 0;
        state->shrunk = true;
        return 0;
    }
    if (ns >= low) {
        state->count = 0;
        return -1;
    }
    ++state->count;
    if ((int64_t)state->count < (int64_t)up) return -1;
    state->count = 0;
    return state->shrunk ? 1 : -1;
}

uint64_t o2n_repeat_hash(const void *p, uint32_t n, uint64_t seed)
{
    const uint64_t hash = o2n_fnv64(O2N_FNV64_INIT ^ seed, p, n);
    return hash ? hash : 1; /* 0 marks an empty slot */
}

/* Preserve an existing match, otherwise select an unused or oldest slot. */
static unsigned position(const O2nRepeat *table, uint64_t key)
{
    /* The callers turn key 0, which marks an empty slot, into 1. */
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
    if (!key) key = 1;
    O2nRepeatEntry *slot = table->e + position(table,key);
    bool changed = slot->key != key;
    bool recent = changed && slot->key && gen-slot->last <= 1;
    if (changed || slot->last != gen) {
        unsigned run = !changed && slot->last+1 == gen ? slot->streak+1 : 1;
        *slot = (O2nRepeatEntry){key, gen, run};
    }
    return recent;
}

O2nRepeatLook o2n_repeat_look(const O2nRepeat *table, uint64_t key, uint32_t gen)
{
    if (!key) key = 1;
    const O2nRepeatEntry *slot = table->e + position(table,key);
    O2nRepeatLook look = {0, UINT32_MAX};
    if (slot->key == key) {
        if (slot->last == gen) look.streak = slot->streak;
        if (slot->last <= gen) look.age = gen-slot->last;
    }
    return look;
}
