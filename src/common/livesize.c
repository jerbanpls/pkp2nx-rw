// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/livesize.h>

/* The controller: in percent of a frame's time, it goes down above OVER and up
   below UNDER, after that many frames, to a size that would take AIM. */
enum { OVER = 95, UNDER = 80, AIM = 85, OVER_N = 3, UNDER_N = 15 };

/* Whole steps from one side's largest length down to its floor. */
static uint32_t steps_down(uint32_t largest, uint32_t floor, uint32_t step)
{
    return step && largest > floor ? (largest-floor)/step : 0;
}

void o2n_live_init(O2nLiveSize *l, O2nLiveDim largest, O2nLiveDim floor, O2nLiveDim step)
{
    /* Both sides go down together, so the shorter way counts. */
    const uint32_t across = steps_down(largest.w,floor.w,step.w);
    const uint32_t down = steps_down(largest.h,floor.h,step.h);
    *l = (O2nLiveSize){.rw=largest.w,.rh=largest.h,.sw=step.w,.sh=step.h,
                       .steps=across < down ? across : down};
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
    int up = o2n_sgt_step(&s->count,ns,percent(budget,OVER),
                          percent(budget,UNDER),OVER_N,UNDER_N);
    if (up<0 || (up ? !s->at : s->at==s->steps)) return false;

    /* Compare pixel costs without floating point or a square root. */
    uint32_t lo = up ? 0 : s->at+1, hi = up ? s->at-1 : s->steps;
    __uint128_t target = (__uint128_t)pixels(s,s->at)*percent(budget,AIM);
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
