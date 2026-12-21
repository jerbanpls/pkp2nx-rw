// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/passtime.h>
#include <stddef.h>
#include <string.h>

void o2n_pt_init(O2nPassTable *table)
{
    memset(table,0,sizeof *table);
    for (unsigned i=0; i<O2N_PT_FIRST; ++i) table->e[i].used = true;
}

static void range(uint32_t w, uint32_t h, uint32_t *lw, uint32_t *lh, uint32_t *hw, uint32_t *hh)
{
    uint64_t area = (uint64_t)w*h;
    if (!area) return;
    if (!*lw || area < (uint64_t)*lw * *lh) {
        *lw = w;
        *lh = h;
    }
    if (area > (uint64_t)*hw * *hh) {
        *hw = w;
        *hh = h;
    }
}

static void target(O2nPassEnt *e, uint32_t w, uint32_t h)
{
    range(w,h,&e->sz_min_w,&e->sz_min_h,&e->sz_max_w,&e->sz_max_h);
}

static void viewport(O2nPassEnt *e, uint32_t w, uint32_t h)
{
    range(w,h,&e->vp_min_w,&e->vp_min_h,&e->vp_max_w,&e->vp_max_h);
}

/* Weighted Misra-Gries update. Merges can cancel many votes at once. */
static void vote(uint64_t *keys, uint64_t *counts, uint8_t *hint, uint64_t key, uint64_t weight)
{
    if (!key || !weight) return;
    if (keys[*hint] == key) {
        counts[*hint] += weight;
        return;
    }
    unsigned least = 0;
    for (unsigned i=0; i<O2N_PT_PS; ++i) {
        if (keys[i] == key) {
            counts[i] += weight;
            *hint = i;
            return;
        }
        if (counts[i] < counts[least]) least = i;
    }
    uint64_t cancel = counts[least] < weight ? counts[least] : weight;
    if (cancel)
        for (unsigned i=0; i<O2N_PT_PS; ++i) counts[i] -= cancel;
    if (cancel < weight) {
        keys[least] = key;
        counts[least] = weight-cancel;
        *hint = least;
    }
}

void o2n_pt_draw(O2nPassTable *t, uint32_t i, uint64_t key)
{
    if (i >= O2N_PT_SHAPES) return;
    O2nPassEnt *pass = t->e+i;
    ++pass->draws;
    vote(pass->ps_key,pass->ps_n,&pass->ps_hint,key,1);
}

void o2n_pt_draw_vs(O2nPassTable *t, uint32_t i, uint64_t key)
{
    if (i >= O2N_PT_SHAPES) return;
    O2nPassEnt *pass = t->e+i;
    vote(pass->vs_key,pass->vs_n,&pass->vs_hint,key,1);
}

void o2n_pt_dispatch(O2nPassTable *t, uint32_t i, uint64_t groups)
{
    if (i >= O2N_PT_SHAPES) return;
    ++t->e[i].dispatches;
    t->e[i].groups += groups;
}

void o2n_pt_draw_vp(O2nPassTable *t, uint32_t i, uint32_t w, uint32_t h)
{
    if (i >= O2N_PT_SHAPES || !w || !h) return;
    O2nPassEnt *pass = t->e+i;
    viewport(pass,w,h);
    if (pass->shape.w) {
        unsigned bin = w >= pass->shape.w ? 10 : (uint64_t)w*10/pass->shape.w;
        ++pass->vp_hist[bin];
    }
}

static bool family(const O2nPassShape *a, const O2nPassShape *b)
{
    return a->cs == b->cs && a->ncolor == b->ncolor && a->nth == b->nth &&
           a->cfmt == b->cfmt && a->dfmt == b->dfmt;
}

static bool scalable(const O2nPassShape *a, const O2nPassShape *b)
{
    if (a->cs || !a->w || !a->h || !b->w || !b->h || !family(a,b)) return false;
    if (2ull*a->w > 3ull*b->w || 2ull*b->w > 3ull*a->w) return false;
    uint64_t x = (uint64_t)a->w*b->h, y = (uint64_t)b->w*a->h;
    return x > y ? x-y <= y/50 : y-x <= x/50;
}

static void combine(O2nPassTable *t, unsigned src, unsigned dest)
{
    O2nPassEnt *a = t->e+src, *b = t->e+dest;
    b->ticks += a->ticks;
    b->draws += a->draws;
    b->binds += a->binds;
    b->clears += a->clears;
    b->copies += a->copies;
    b->groups += a->groups;
    b->dispatches += a->dispatches;
    b->barriers += a->barriers;
    target(b,a->sz_min_w,a->sz_min_h);
    target(b,a->sz_max_w,a->sz_max_h);
    viewport(b,a->vp_min_w,a->vp_min_h);
    viewport(b,a->vp_max_w,a->vp_max_h);
    for (unsigned j=0; j<O2N_PT_CTRS; ++j) b->ctr[j] += a->ctr[j];
    for (unsigned j=0; j<O2N_PT_VP_BUCKETS; ++j) b->vp_hist[j] += a->vp_hist[j];
    for (unsigned j=0; j<O2N_PT_PS; ++j) {
        vote(b->ps_key,b->ps_n,&b->ps_hint,a->ps_key[j],a->ps_n[j]);
        vote(b->vs_key,b->vs_n,&b->vs_hint,a->vs_key[j],a->vs_n[j]);
    }
    *a = (O2nPassEnt){0};
    t->key[src] = 0;
}

static unsigned newer(const O2nPassTable *t, unsigned index)
{
    unsigned best = index;
    for (unsigned i=O2N_PT_FIRST; i<O2N_PT_SHAPES; ++i)
        if (t->e[i].used && t->e[i].last > t->e[best].last &&
            scalable(&t->e[index].shape,&t->e[i].shape)) best = i;
    return best == index ? O2N_PT_OTHER : best;
}

uint32_t o2n_pt_merge_sizes(O2nPassTable *t, uint64_t keep_after)
{
    unsigned merged = 0;
    for (unsigned i=O2N_PT_FIRST; i<O2N_PT_SHAPES; ++i) {
        if (!t->e[i].used || t->e[i].last >= keep_after) continue;
        unsigned to = newer(t,i);
        if (to == O2N_PT_OTHER) continue;
        combine(t,i,to);
        ++merged;
    }
    return merged;
}

static uint64_t fingerprint(const O2nPassShape *s)
{
    uint64_t value = s->cs ^ ((uint64_t)s->w<<32) ^ s->h;
    value = value*65537 + s->cfmt;
    value = value*65537 + s->dfmt;
    return ((value*17 + s->ncolor)*257 + s->nth) | 1;
}

uint32_t o2n_pt_find(O2nPassTable *t, const O2nPassShape *s, uint64_t frame, uint64_t keep_after)
{
    uint64_t key = fingerprint(s);
    for (unsigned i=O2N_PT_FIRST; i<O2N_PT_SHAPES; ++i) {
        if (t->key[i] != key) continue;
        O2nPassEnt *e = t->e+i;
        if (e->shape.w == s->w && e->shape.h == s->h && family(&e->shape,s)) {
            e->last = frame;
            return i;
        }
    }
    unsigned empty = 0, oldest = O2N_PT_FIRST;
    unsigned best[2] = {0,0}, distance[2] = {UINT32_MAX,UINT32_MAX};
    for (unsigned i=O2N_PT_FIRST; i<O2N_PT_SHAPES; ++i) {
        O2nPassEnt *e = t->e+i;
        if (!e->used) {
            if (!empty) empty = i;
            continue;
        }
        if (e->last < t->e[oldest].last) oldest = i;
        if (!scalable(&e->shape,s)) continue;
        unsigned recent = e->last == frame;
        unsigned w = e->shape.w;
        unsigned diff = w>s->w ? w-s->w : s->w-w;
        if (diff < distance[recent]) {
            distance[recent] = diff;
            best[recent] = i;
        }
    }
    unsigned chosen = best[0] ? best[0] : empty;
    if (!chosen) {
        if (t->e[oldest].last < keep_after) {
            combine(t,oldest,newer(t,oldest));
            chosen = oldest;
        } else {
            if (!best[1]) return O2N_PT_OTHER;
            target(t->e+best[1],s->w,s->h);
            return best[1];
        }
    }
    O2nPassEnt *dest = t->e+chosen;
    dest->used = true;
    dest->last = frame;
    dest->shape = *s;
    t->key[chosen] = key;
    target(dest,s->w,s->h);
    return chosen;
}

void o2n_pt_reset(O2nPassTable *t)
{
    for (unsigned i=0; i<O2N_PT_SHAPES; ++i) {
        O2nPassEnt *e = t->e+i;
        if (!e->used) continue;
        memset(&e->ticks,0,sizeof *e - offsetof(O2nPassEnt,ticks));
        target(e,e->shape.w,e->shape.h);
    }
}

static void growth(uint64_t *sum, const uint64_t *const *ctr, unsigned n, unsigned at)
{
    if (!ctr) return;
    for (unsigned c=0; c<n; ++c) {
        const uint64_t *samples = ctr[c];
        if (samples && samples[at] > samples[at-1]) sum[c] += samples[at]-samples[at-1];
    }
}

bool o2n_pt_charge(O2nPassTable *t, const uint64_t *ts, const uint8_t *kind,
                   const uint8_t *shape, uint32_t n, const uint64_t *const *ctr,
                   uint64_t *busy, uint64_t *end, uint32_t *timed)
{
    *busy = *end = 0;
    *timed = 0;
    if (n && !ts[n-1]) return false;
    unsigned begin = n;
    for (unsigned i=0; i<n; ++i) {
        if (kind[i] == O2N_PT_SUBMIT_START) {
            begin = ts[i] ? i : n;
            continue;
        }
        if (begin == n) continue;
        if (!ts[i] || ts[i]<ts[i-1]) {
            begin = n;
            continue;
        }
        if (kind[i] != O2N_PT_SUBMIT_END) continue;
        /* Validate the whole submit before changing any pass. */
        for (unsigned j=begin+1; j<=i; ++j) {
            unsigned index = shape[j] < O2N_PT_SHAPES ? shape[j] : O2N_PT_OTHER;
            O2nPassEnt *e = t->e+index;
            e->ticks += ts[j]-ts[j-1];
            growth(e->ctr,ctr,O2N_PT_CTRS,j);
        }
        *busy += ts[i]-ts[begin];
        *end = ts[i];
        ++*timed;
        begin = n;
    }
    return true;
}

void o2n_pt_gaps(const uint64_t *ts, const uint8_t *kind, const uint8_t *from, uint32_t n,
                 uint64_t *split, uint64_t *split_unshown, uint64_t *submit, uint64_t *first)
{
    *split = *split_unshown = *submit = *first = 0;
    for (unsigned i=0; i<n; ++i) {
        if (kind[i] != O2N_PT_SUBMIT_START || !ts[i]) continue;
        if (!*first) *first = ts[i];
        if (!i || kind[i-1]!=O2N_PT_SUBMIT_END || !ts[i-1] || ts[i]<=ts[i-1]) continue;
        uint64_t gap = ts[i]-ts[i-1];
        unsigned origin = from[i] & ~O2N_PT_FROM_UNSHOWN;
        if (origin == O2N_PT_FROM_SUBMIT) *submit += gap;
        if (origin == O2N_PT_FROM_SPLIT) {
            *split += gap;
            if (from[i]&O2N_PT_FROM_UNSHOWN) *split_unshown += gap;
        }
    }
}

uint32_t o2n_pt_order(const O2nPassTable *t, uint8_t *order, uint32_t max)
{
    unsigned used = 0;
    for (unsigned i=0; i<O2N_PT_SHAPES; ++i) {
        uint64_t ticks = t->e[i].ticks;
        if (!ticks) continue;
        unsigned at = used;
        while (at && t->e[order[at-1]].ticks < ticks) {
            if (at < max) order[at] = order[at-1];
            --at;
        }
        if (at < max) order[at] = i;
        if (used < max) ++used;
    }
    return used;
}

void o2n_dt_init(O2nDrawTable *table)
{
    memset(table,0,sizeof *table);
}

uint16_t o2n_dt_find(O2nDrawTable *t, uint8_t pass, uint64_t vs, uint64_t ps, uint64_t frame)
{
    unsigned hole = O2N_DT_NONE;
    for (unsigned i=0; i<O2N_DT_ENTRIES; ++i) {
        O2nDrawEnt *e = t->e+i;
        if (!e->used) {
            if (hole == O2N_DT_NONE) hole = i;
        } else if (e->pass==pass && e->vs==vs && e->ps==ps) {
            e->last = frame;
            return i;
        }
    }
    if (hole != O2N_DT_NONE)
        t->e[hole] = (O2nDrawEnt){.used=true,.pass=pass,.vs=vs,.ps=ps,.last=frame};
    return hole;
}

bool o2n_dt_charge(O2nDrawTable *t, const uint64_t *ts, const uint16_t *ent, const bool *start,
                   uint32_t n, const uint64_t *const *ctr, uint64_t *busy)
{
    *busy = 0;
    if (n && !ts[n-1]) return false;
    unsigned begin = n;
    for (unsigned i=0; i<n; ++i) {
        if (start[i]) begin = i;
        if (begin == n) continue;
        if ((i+1==n || start[i+1]) && ts[begin] && ts[i] >= ts[begin])
            *busy += ts[i]-ts[begin];
        if (i==begin || !ts[i-1] || ts[i]<ts[i-1] || ent[i-1]>=O2N_DT_ENTRIES) continue;
        O2nDrawEnt *e = t->e+ent[i-1];
        e->ticks += ts[i]-ts[i-1];
        ++e->draws;
        growth(e->ctr,ctr,O2N_DT_CTRS,i);
    }
    t->busy += *busy;
    ++t->frames;
    return true;
}

uint32_t o2n_dt_order(const O2nDrawTable *t, uint16_t *order, uint32_t max)
{
    unsigned used = 0;
    for (unsigned i=0; i<O2N_DT_ENTRIES; ++i) {
        uint64_t ticks = t->e[i].ticks;
        if (!ticks) continue;
        unsigned at = used;
        while (at && t->e[order[at-1]].ticks < ticks) {
            if (at < max) order[at] = order[at-1];
            --at;
        }
        if (at < max) order[at] = i;
        if (used < max) ++used;
    }
    return used;
}

void o2n_dt_reset(O2nDrawTable *t, uint64_t keep_after)
{
    t->lost = t->frames = t->busy = 0;
    for (unsigned i=0; i<O2N_DT_ENTRIES; ++i) {
        O2nDrawEnt *e = t->e+i;
        if (e->last < keep_after) e->used = false;
        e->draws = e->ticks = 0;
        for (unsigned c=0; c<O2N_DT_CTRS; ++c) e->ctr[c] = 0;
    }
}

uint32_t o2n_dt_by_pass(const O2nDrawTable *t, O2nDrawPassSum out[256], uint64_t *all)
{
    uint16_t slot[256] = {0};
    unsigned count = 0;
    *all = 0;
    for (unsigned i=0; i<O2N_DT_ENTRIES; ++i) {
        const O2nDrawEnt *e = t->e+i;
        if (!e->ticks) continue;
        if (!slot[e->pass]) {
            out[count] = (O2nDrawPassSum){.pass=e->pass};
            slot[e->pass] = ++count;
        }
        O2nDrawPassSum *row = out+slot[e->pass]-1;
        ++row->entries;
        row->ticks += e->ticks;
        row->draws += e->draws;
        *all += e->ticks;
        for (unsigned c=0; c<O2N_DT_CTRS; ++c) row->ctr[c] += e->ctr[c];
    }
    for (unsigned i=1; i<count; ++i) {
        O2nDrawPassSum item = out[i];
        unsigned j = i;
        while (j && out[j-1].ticks < item.ticks) {
            out[j] = out[j-1];
            --j;
        }
        out[j] = item;
    }
    return count;
}
