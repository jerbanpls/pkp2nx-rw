// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/clearskip.h>
#include <string.h>

void o2n_cs_reset(O2nClearSkip *state)
{
    state->armed = false;
}

void o2n_cs_bind(O2nClearSkip *state, const void *targets, uint32_t size)
{
    if (state->armed && (size != state->targets_size ||
                         (size && memcmp(targets,state->targets,size))))
        o2n_cs_reset(state);
}

/* Sums in 64 bits: games ask for sizes up to 0xffffffff. */
static bool inside(const O2nClearArea *a, const O2nClearArea *b)
{
    return a->x >= b->x && a->y >= b->y && (uint64_t)a->x+a->w <= (uint64_t)b->x+b->w &&
           (uint64_t)a->y+a->h <= (uint64_t)b->y+b->h;
}

bool o2n_cs_clear(O2nClearSkip *state, const void *targets, uint32_t targets_size,
                  const void *values, uint32_t values_size, O2nClearArea area)
{
    if (targets_size > sizeof state->targets || values_size > sizeof state->values) {
        o2n_cs_reset(state); /* no room to remember it */
        return false;
    }
    o2n_cs_bind(state,targets,targets_size);
    if (state->armed && values_size == state->values_size && inside(&area,&state->area) &&
        (!values_size || !memcmp(values,state->values,values_size))) return true;

    if (targets_size) memcpy(state->targets,targets,targets_size);
    if (values_size) memcpy(state->values,values,values_size);
    state->targets_size = targets_size;
    state->values_size = values_size;
    state->area = area;
    state->armed = true;
    return false;
}
