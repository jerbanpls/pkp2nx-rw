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

bool o2n_cs_clear(O2nClearSkip *state, const void *targets, uint32_t nt,
                  const void *values, uint32_t nv, bool known, uint32_t x,
                  uint32_t y, uint32_t w, uint32_t h)
{
    if (!known || nt > sizeof state->targets || nv > sizeof state->values) {
        o2n_cs_reset(state);
        return false;
    }
    uint64_t right = (uint64_t)x+w, bottom = (uint64_t)y+h;
    o2n_cs_bind(state,targets,nt);
    if (state->armed && nv == state->values_size && x >= state->x0 && y >= state->y0 &&
        right <= state->x1 && bottom <= state->y1 && (!nv || !memcmp(values,state->values,nv)))
        return true;

    if (nt) memcpy(state->targets,targets,nt);
    if (nv) memcpy(state->values,values,nv);
    state->targets_size = nt;
    state->values_size = nv;
    state->x0 = x;
    state->y0 = y;
    state->x1 = right;
    state->y1 = bottom;
    state->armed = true;
    return false;
}
