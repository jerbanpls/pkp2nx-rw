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

/* The smallest and largest size seen, by area. */
static void range(uint32_t w, uint32_t h, uint32_t *lw, uint32_t *lh, uint32_t *hw, uint32_t *hh)
{
    uint64_t area = (uint64_t)w*h;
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
    if (!e->sz_max_w) {
        e->sz_min_w = e->sz_max_w = w;
        e->sz_min_h = e->sz_max_h = h;
    } else {
        range(w,h,&e->sz_min_w,&e->sz_min_h,&e->sz_max_w,&e->sz_max_h);
    }
}

/* A compute pass has no target size. */
static void target_of(O2nPassEnt *e, const O2nPassShape *s)
{
    if (!s->cs) target(e,s->w,s->h);
}

static void viewport(O2nPassEnt *e, uint32_t w, uint32_t h)
{
    range(w,h,&e->vp_min_w,&e->vp_min_h,&e->vp_max_w,&e->vp_max_h);
}

/* Misra-Gries: one vote for a key. The hint is the slot of the last vote. A
 * slot without a count is free, whatever its key says. */
static void vote(uint64_t *keys, uint64_t *counts, uint8_t *hint, uint64_t key)
{
    if (!key) return;
    unsigned at = *hint;
    if (at < O2N_PT_PS && counts[at] && keys[at] == key) {
        ++counts[at];
        return;
    }
    unsigned hole = O2N_PT_PS;
    for (unsigned i=O2N_PT_PS; i--;) {
        if (!counts[i]) {
            hole = i;
        } else if (keys[i] == key) {
            ++counts[i];
            *hint = i;
            return;
        }
    }
    if (hole == O2N_PT_PS) {
        for (unsigned i=0; i<O2N_PT_PS; ++i) --counts[i];
        return;
    }
    keys[hole] = key;
    counts[hole] = 1;
    *hint = hole;
}

/* Joins two vote tables: add equal keys, sort, keep the largest O2N_PT_PS less
 * the first count that does not fit. This keeps the Misra-Gries bound. */
static void join_votes(uint64_t *keys, uint64_t *counts, const uint64_t *more, const uint64_t *weight)
{
    struct { uint64_t key, count; } all[2*O2N_PT_PS+1] = {{0,0}};
    unsigned n = 0;
    for (unsigned from=0; from<2*O2N_PT_PS; ++from) {
        bool second = from >= O2N_PT_PS;
        unsigned slot = from % O2N_PT_PS;
        uint64_t key = second ? more[slot] : keys[slot];
        uint64_t count = second ? weight[slot] : counts[slot];
        if (!count) continue;
        unsigned at = 0;
        while (second && at<n && all[at].key!=key) ++at;
        if (!second || at==n) {
            at = n++;
            all[at].key = key;
            all[at].count = 0;
        }
        all[at].count += count;
    }
    for (unsigned i=1; i<n; ++i)
        for (unsigned j=i; j && all[j].count>all[j-1].count; --j) {
            uint64_t key = all[j].key, count = all[j].count;
            all[j] = all[j-1];
            all[j-1].key = key;
            all[j-1].count = count;
        }
    uint64_t cut = all[O2N_PT_PS].count;
    if (n <= O2N_PT_PS) cut = 0;
    for (unsigned i=0; i<O2N_PT_PS; ++i) {
        bool keep = i<n && all[i].count>cut;
        keys[i] = keep ? all[i].key : 0;
        counts[i] = keep ? all[i].count-cut : 0;
    }
}

void o2n_pt_draw(O2nPassTable *t, uint32_t i, uint64_t key)
{
    if (i >= O2N_PT_SHAPES) return;
    O2nPassEnt *pass = t->e+i;
    ++pass->draws;
    vote(pass->ps_key,pass->ps_n,&pass->ps_hint,key);
}

void o2n_pt_draw_vs(O2nPassTable *t, uint32_t i, uint64_t key)
{
    if (i >= O2N_PT_SHAPES) return;
    O2nPassEnt *pass = t->e+i;
    vote(pass->vs_key,pass->vs_n,&pass->vs_hint,key);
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
        uint64_t bin = (uint64_t)w*10/pass->shape.w;
        ++pass->vp_hist[bin < O2N_PT_VP_BUCKETS ? bin : O2N_PT_VP_BUCKETS-1];
    }
}

static bool family(const O2nPassShape *a, const O2nPassShape *b)
{
    return a->cs == b->cs && a->ncolor == b->ncolor && a->nth == b->nth &&
           a->cfmt == b->cfmt && a->dfmt == b->dfmt;
}

/* The same pass drawn at another size: sides within a factor of 3/2 and the
 * same proportions within 2 percent. */
static bool scalable(const O2nPassShape *a, const O2nPassShape *b)
{
    if (a->cs || !a->w || !a->h || !b->w || !b->h || !family(a,b)) return false;
    if (a->w == b->w && a->h == b->h) return false;
    if (2ull*a->w > 3ull*b->w || 2ull*b->w > 3ull*a->w) return false;
    uint64_t x = (uint64_t)a->w*b->h, y = (uint64_t)b->w*a->h;
    return x > y ? (x-y)*50 <= y : (y-x)*50 <= x;
}

static unsigned apart(const O2nPassShape *a, const O2nPassShape *b)
{
    return a->w > b->w ? a->w-b->w : b->w-a->w;
}

static void add_work(O2nPassEnt *to, const O2nPassEnt *from)
{
    to->ticks += from->ticks;
    to->draws += from->draws;
    to->binds += from->binds;
    to->clears += from->clears;
    to->copies += from->copies;
    to->groups += from->groups;
    to->dispatches += from->dispatches;
    to->barriers += from->barriers;
    for (unsigned j=0; j<O2N_PT_CTRS; ++j) to->ctr[j] += from->ctr[j];
}

/* Work, sizes, viewports and shaders of a pass that is counted under another
 * size from now on. */
static void combine(O2nPassEnt *to, const O2nPassEnt *from)
{
    add_work(to,from);
    if (from->sz_max_w) {
        target(to,from->sz_min_w,from->sz_min_h);
        target(to,from->sz_max_w,from->sz_max_h);
    }
    if (from->vp_max_w) {
        viewport(to,from->vp_min_w,from->vp_min_h);
        viewport(to,from->vp_max_w,from->vp_max_h);
    }
    for (unsigned j=0; j<O2N_PT_VP_BUCKETS; ++j) to->vp_hist[j] += from->vp_hist[j];
    join_votes(to->ps_key,to->ps_n,from->ps_key,from->ps_n);
    join_votes(to->vs_key,to->vs_n,from->vs_key,from->vs_n);
}

/* The other size of a pass that was bound last, then the closest in width.
 * 0: none. */
static unsigned sibling(const O2nPassTable *t, unsigned index)
{
    const O2nPassShape *shape = &t->e[index].shape;
    unsigned best = 0;
    for (unsigned i=O2N_PT_FIRST; i<O2N_PT_SHAPES; ++i) {
        const O2nPassEnt *e = t->e+i;
        if (i == index || !e->used || (best && e->last < t->e[best].last)) continue;
        if (!scalable(shape,&e->shape)) continue;
        if (!best || e->last > t->e[best].last ||
            apart(&e->shape,shape) < apart(&t->e[best].shape,shape)) best = i;
    }
    return best;
}

uint32_t o2n_pt_merge_sizes(O2nPassTable *t, uint64_t keep_after)
{
    unsigned merged = 0;
    for (unsigned i=O2N_PT_FIRST; i<O2N_PT_SHAPES; ++i) {
        O2nPassEnt *e = t->e+i;
        if (!e->used || e->last >= keep_after) continue;
        unsigned to = sibling(t,i);
        if (!to || t->e[to].last <= e->last) continue;
        combine(t->e+to,e);
        *e = (O2nPassEnt){0};
        t->key[i] = 0;
        ++merged;
    }
    return merged;
}

/* Never 0, which marks a free entry. A find compares these words before it
 * reads an entry, so different shapes have to give different words. */
static uint64_t fingerprint(const O2nPassShape *s)
{
    uint64_t value = s->cs ^ ((uint64_t)s->w<<32) ^ s->h;
    value = (value ^ value>>32)*0xff51afd7ed558ccdull;
    value ^= (uint64_t)s->cfmt<<32 ^ s->dfmt;
    value = (value ^ value>>32)*0xc4ceb9fe1a85ec53ull;
    value ^= (uint64_t)s->ncolor<<8 ^ s->nth;
    value *= 0xff51afd7ed558ccdull;
    return (value ^ value>>32) | 1;
}

uint32_t o2n_pt_find(O2nPassTable *t, const O2nPassShape *s, uint64_t frame, uint64_t keep_after)
{
    uint64_t key = fingerprint(s);
    for (unsigned i=O2N_PT_FIRST; i<O2N_PT_SHAPES; ++i) {
        if (t->key[i] != key) continue;
        O2nPassEnt *e = t->e+i;
        if (e->shape.w == s->w && e->shape.h == s->h && family(&e->shape,s)) {
            e->last = frame;
            target_of(e,s);
            return i;
        }
    }
    /* Not listed: take over another size of the pass that this frame does not
     * use, else a free entry, else the oldest. */
    unsigned empty = 0, oldest = 0;
    unsigned best[2] = {0,0}, distance[2] = {0,0};
    for (unsigned i=O2N_PT_FIRST; i<O2N_PT_SHAPES; ++i) {
        O2nPassEnt *e = t->e+i;
        if (!e->used) {
            if (!empty) empty = i;
            continue;
        }
        if (!oldest || e->last < t->e[oldest].last) oldest = i;
        if (!scalable(&e->shape,s)) continue;
        unsigned recent = e->last >= frame, diff = apart(&e->shape,s);
        if (!best[recent] || diff < distance[recent]) {
            distance[recent] = diff;
            best[recent] = i;
        }
    }
    unsigned chosen = best[0];
    if (!chosen) {
        chosen = empty;
        if (!chosen && t->e[oldest].last < keep_after) {
            unsigned to = sibling(t,oldest);
            if (to) combine(t->e+to,t->e+oldest);
            else add_work(t->e+O2N_PT_OTHER,t->e+oldest);
            chosen = oldest;
        }
        if (!chosen) {
            /* No room. Another size of the pass has this one's work too. */
            if (best[1]) {
                target_of(t->e+best[1],s);
                return best[1];
            }
            t->e[O2N_PT_OTHER].last = frame;
            return O2N_PT_OTHER;
        }
        t->e[chosen] = (O2nPassEnt){.used=true};
    }
    O2nPassEnt *dest = t->e+chosen;
    dest->last = frame;
    dest->shape = *s;
    t->key[chosen] = key;
    target_of(dest,s);
    return chosen;
}

/* Clears what was measured. Shape, last frame and the vote hints stay. */
void o2n_pt_reset(O2nPassTable *t)
{
    for (unsigned i=0; i<O2N_PT_SHAPES; ++i) {
        O2nPassEnt *e = t->e+i;
        O2nPassEnt clean = {.shape=e->shape,.used=e->used,.last=e->last,
                            .ps_hint=e->ps_hint,.vs_hint=e->vs_hint};
        target_of(&clean,&e->shape);
        *e = clean;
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
        /* Every time of this submit is written and in order. */
        for (unsigned j=begin+1; j<=i; ++j) {
            if (shape[j] >= O2N_PT_SHAPES) continue;
            O2nPassEnt *e = t->e+shape[j];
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
        if (!t->e[i].used || !ticks) continue;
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
    if (!n || !ts[n-1]) return false;
    unsigned begin = 0;
    for (unsigned i=0; i<n; ++i) {
        if (start[i]) begin = i;
        if ((i+1==n || start[i+1]) && ts[begin] && ts[i] >= ts[begin])
            *busy += ts[i]-ts[begin];
        if (i==begin || ent[i-1]>=O2N_DT_ENTRIES || !t->e[ent[i-1]].used) continue;
        if (!ts[i-1] || !ts[i] || ts[i]<ts[i-1]) {
            ++t->lost;
            continue;
        }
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
        if (!t->e[i].used || !ticks) continue;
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
        if (!e->used || !e->ticks) continue;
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
