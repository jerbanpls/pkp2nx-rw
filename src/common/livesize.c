// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/livesize.h>

void o2n_live_init(O2nLiveSize *s, uint32_t rw, uint32_t rh, uint32_t fw, uint32_t fh,
                   uint32_t sw, uint32_t sh)
{
    *s = (O2nLiveSize){.rw=rw,.rh=rh,.sw=sw,.sh=sh};
    if (!sw || !sh || rw<=fw || rh<=fh) return;
    unsigned horizontal = (rw-fw)/sw, vertical = (rh-fh)/sh;
    s->steps = horizontal < vertical ? horizontal : vertical;
}

uint64_t o2n_live_size(const O2nLiveSize *s)
{
    uint64_t height = s->rh - s->sh*s->at;
    return (height<<32) | (s->rw - s->sw*s->at);
}

static uint64_t pixels(const O2nLiveSize *s, uint32_t step)
{
    return (uint64_t)(s->rw-step*s->sw) * (s->rh-step*s->sh);
}

static uint64_t percent(uint64_t budget, unsigned share)
{
    return budget/100*share + budget%100*share/100;
}

bool o2n_live_note(O2nLiveSize *s, uint64_t ns, uint64_t budget, uint64_t of, uint64_t hold)
{
    if (!s->steps || !ns || !budget || of <= s->last_of || of < s->hold_to) return false;
    s->last_of = of;
    int up = o2n_sgt_step(&s->count,ns,percent(budget,O2N_LIVE_OVER),
                          percent(budget,O2N_LIVE_UNDER),O2N_LIVE_OVER_N,O2N_LIVE_UNDER_N);
    if (up<0 || (up ? !s->at : s->at==s->steps)) return false;

    /* Compare pixel costs without floating point or a square root. */
    uint32_t lo = up ? 0 : s->at+1, hi = up ? s->at-1 : s->steps;
    __uint128_t target = (__uint128_t)pixels(s,s->at)*percent(budget,O2N_LIVE_AIM);
    while (lo<hi) {
        unsigned mid = lo+(hi-lo)/2;
        if ((__uint128_t)pixels(s,mid)*ns > target) lo = mid+1;
        else hi = mid;
    }
    s->at = lo;
    s->hold_to = hold;
    if (up) ++s->ups;
    else ++s->downs;
    return true;
}
