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

static unsigned listed(const O2nPassTable *t, const O2nPassShape *s, uint64_t key)
{
    for (unsigned i=O2N_PT_FIRST; i<O2N_PT_SHAPES; ++i) {
        const O2nPassShape *have = &t->e[i].shape;
        if (t->key[i] == key && have->w == s->w && have->h == s->h && family(have,s)) return i;
    }
    return 0;
}

/* Where a pass that is not listed could go; 0: there is none such. */
typedef struct {
    unsigned empty, oldest;
    unsigned resting, busy; /* another size of the pass, not used or used in this frame */
} Openings;

static void keep_nearest(const O2nPassTable *t, const O2nPassShape *s, unsigned *best, unsigned i)
{
    if (!*best || apart(&t->e[i].shape,s) < apart(&t->e[*best].shape,s)) *best = i;
}

static Openings openings(const O2nPassTable *t, const O2nPassShape *s, uint64_t frame)
{
    Openings o = {0};
    for (unsigned i=O2N_PT_FIRST; i<O2N_PT_SHAPES; ++i) {
        const O2nPassEnt *e = t->e+i;
        if (!e->used && !o.empty) o.empty = i;
        if (e->used && (!o.oldest || e->last < t->e[o.oldest].last)) o.oldest = i;
        if (e->used && scalable(&e->shape,s))
            keep_nearest(t,s,e->last < frame ? &o.resting : &o.busy,i);
    }
    return o;
}

/* The work of an entry that is about to be used for another pass. */
static void hand_over(O2nPassTable *t, unsigned index)
{
    const unsigned to = sibling(t,index);
    if (to) combine(t->e+to,t->e+index);
    else add_work(t->e+O2N_PT_OTHER,t->e+index);
}

uint32_t o2n_pt_find(O2nPassTable *t, const O2nPassShape *s, uint64_t frame, uint64_t keep_after)
{
    const uint64_t key = fingerprint(s);
    unsigned at = listed(t,s,key);
    if (!at) {
        const Openings o = openings(t,s,frame);
        /* Another size that this frame does not use goes on as this one, with its work. */
        at = o.resting ? o.resting : o.empty;
        if (!at && t->e[o.oldest].last < keep_after) {
            hand_over(t,o.oldest);
            at = o.oldest;
        }
        if (!at) {
            /* No room: counted with another size of the pass, or with all the others. */
            if (o.busy) target_of(t->e+o.busy,s);
            else t->e[O2N_PT_OTHER].last = frame;
            return o.busy ? o.busy : O2N_PT_OTHER;
        }
        if (at != o.resting) t->e[at] = (O2nPassEnt){.used=true};
        t->e[at].shape = *s;
        t->key[at] = key;
    }
    t->e[at].last = frame;
    target_of(t->e+at,s);
    return at;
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

/* Gives a submit's stretches to the passes, also to one that was merged away since the
 * marks were set: the log's sum over all entries has it. */
static void charge_submit(O2nPassTable *t, const O2nPassStamps *s, unsigned first, unsigned last)
{
    for (unsigned i=first+1; i<=last; ++i) {
        if (s->pass[i] >= O2N_PT_SHAPES) continue;
        O2nPassEnt *e = t->e+s->pass[i];
        e->ticks += s->ts[i]-s->ts[i-1];
        growth(e->ctr,s->ctr,O2N_PT_CTRS,i);
    }
}

/* The start of the submit that ends at a stamp, if all its stamps are written and in
 * order; else the end itself. */
static unsigned whole_submit(const O2nPassStamps *s, unsigned end)
{
    unsigned at = end;
    while (at && s->ts[at-1] && s->ts[at-1] <= s->ts[at] && s->kind[at-1] == O2N_PT_BIND) --at;
    const bool begun = at && s->kind[at-1] == O2N_PT_SUBMIT_START && s->ts[at-1] &&
                       s->ts[at-1] <= s->ts[at];
    return begun ? at-1 : end;
}

bool o2n_pt_charge(O2nPassTable *t, const O2nPassStamps *s, O2nPassTime *out)
{
    *out = (O2nPassTime){0};
    if (s->n && !s->ts[s->n-1]) return false;
    for (unsigned end=0; end<s->n; ++end) {
        if (s->kind[end] != O2N_PT_SUBMIT_END || !s->ts[end]) continue;
        const unsigned first = whole_submit(s,end);
        if (first == end) continue;
        charge_submit(t,s,first,end);
        out->busy += s->ts[end]-s->ts[first];
        out->end = s->ts[end];
        ++out->submits;
    }
    return true;
}

/* The time between the submit that ends just before a stamp and the one that it starts. */
static uint64_t gap_before(const O2nPassStamps *s, unsigned start)
{
    if (!start || s->kind[start-1] != O2N_PT_SUBMIT_END) return 0;
    const uint64_t ended = s->ts[start-1], began = s->ts[start];
    return ended && began > ended ? began-ended : 0;
}

O2nPassGaps o2n_pt_gaps(const O2nPassStamps *s)
{
    O2nPassGaps gaps = {0};
    for (unsigned i=0; i<s->n; ++i) {
        if (s->kind[i] != O2N_PT_SUBMIT_START || !s->ts[i]) continue;
        if (!gaps.first) gaps.first = s->ts[i];
        const uint64_t gap = gap_before(s,i);
        const bool unshown = s->from[i] & O2N_PT_FROM_UNSHOWN;
        switch (s->from[i] & ~O2N_PT_FROM_UNSHOWN) {
        case O2N_PT_FROM_SUBMIT: gaps.late += gap; break;
        case O2N_PT_FROM_SPLIT:
            gaps.split += gap;
            gaps.split_unshown += unshown ? gap : 0;
            break;
        }
    }
    return gaps;
}

/* The time of an entry of a table; 0 for one not in use. */
typedef uint64_t (*TimeOf)(const void *table, unsigned entry);

static uint64_t pass_time(const void *table, unsigned entry)
{
    const O2nPassEnt *e = ((const O2nPassTable *)table)->e+entry;
    return e->used ? e->ticks : 0;
}

static uint64_t draw_time(const void *table, unsigned entry)
{
    const O2nDrawEnt *e = ((const O2nDrawTable *)table)->e+entry;
    return e->used ? e->ticks : 0;
}

/* Numbers of the entries that have time, the most first and equal ones by number. */
static uint32_t most_time_first(const void *table, TimeOf time_of, unsigned entries,
                                uint16_t *order, uint32_t max)
{
    uint32_t n = 0;
    for (unsigned i=0; i<entries; ++i) {
        const uint64_t mine = time_of(table,i);
        if (!mine) continue;
        uint32_t at = n;
        for (; at && time_of(table,order[at-1]) < mine; --at)
            if (at < max) order[at] = order[at-1];
        if (at >= max) continue;
        order[at] = (uint16_t)i;
        if (n < max) ++n;
    }
    return n;
}

uint32_t o2n_pt_order(const O2nPassTable *t, uint16_t *order, uint32_t max)
{
    return most_time_first(t,pass_time,O2N_PT_SHAPES,order,max);
}

uint32_t o2n_dt_order(const O2nDrawTable *t, uint16_t *order, uint32_t max)
{
    return most_time_first(t,draw_time,O2N_DT_ENTRIES,order,max);
}

void o2n_dt_init(O2nDrawTable *table)
{
    memset(table,0,sizeof *table);
}

uint16_t o2n_dt_find(O2nDrawTable *t, uint8_t pass, uint64_t vs, uint64_t ps, uint64_t frame)
{
    O2nDrawEnt *spare = NULL;
    for (O2nDrawEnt *e=t->e; e!=t->e+O2N_DT_ENTRIES; ++e) {
        const bool same = e->used && e->pass==pass && e->vs==vs && e->ps==ps;
        if (same || (!spare && !e->used)) spare = e;
        if (same) break;
    }
    if (!spare) return O2N_DT_NONE;
    if (!spare->used) *spare = (O2nDrawEnt){.used=true,.pass=pass,.vs=vs,.ps=ps};
    spare->last = frame;
    return (uint16_t)(spare-t->e);
}

/* The draw's entry for the stretch from one stamp to the next, or NULL. */
static O2nDrawEnt *timed_draw(O2nDrawTable *t, const O2nDrawStamps *s, unsigned from)
{
    const uint16_t i = s->draw[from];
    return i < O2N_DT_ENTRIES && t->e[i].used ? t->e+i : NULL;
}

bool o2n_dt_charge(O2nDrawTable *t, const O2nDrawStamps *s)
{
    const uint64_t *const ts = s->ts;
    if (!s->n || !ts[s->n-1]) return false;
    ++t->frames;
    unsigned first = 0; /* stamp of the submit */
    for (unsigned i=1; i<=s->n; ++i) {
        if (i == s->n || s->start[i]) {
            if (ts[first] && ts[i-1] >= ts[first]) t->busy += ts[i-1]-ts[first];
            first = i;
            continue;
        }
        O2nDrawEnt *e = timed_draw(t,s,i-1);
        if (!e) continue;
        if (!ts[i-1] || ts[i] < ts[i-1]) {
            ++t->lost;
            continue;
        }
        e->ticks += ts[i]-ts[i-1];
        ++e->draws;
        growth(e->ctr,s->ctr,O2N_DT_CTRS,i);
    }
    return true;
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

static void add_draws(O2nDrawPassSum *row, const O2nDrawEnt *e)
{
    ++row->entries;
    row->ticks += e->ticks;
    row->draws += e->draws;
    for (unsigned c=0; c<O2N_DT_CTRS; ++c) row->ctr[c] += e->ctr[c];
}

/* Moves the last row up to its place; those before it are sorted, equal ones stay in front. */
static void sort_in(O2nDrawPassSum *rows, unsigned last)
{
    const O2nDrawPassSum moving = rows[last];
    unsigned at = last;
    while (at && rows[at-1].ticks < moving.ticks) --at;
    memmove(rows+at+1,rows+at,(last-at)*sizeof *rows);
    rows[at] = moving;
}

uint32_t o2n_dt_by_pass(const O2nDrawTable *t, O2nDrawPassSum out[256], uint64_t *all)
{
    uint16_t row_of[256] = {0}; /* plus one */
    uint32_t rows = 0;
    for (const O2nDrawEnt *e=t->e; e!=t->e+O2N_DT_ENTRIES; ++e) {
        if (!e->used || !e->ticks) continue;
        if (!row_of[e->pass]) {
            out[rows] = (O2nDrawPassSum){.pass=e->pass};
            row_of[e->pass] = (uint16_t)++rows;
        }
        add_draws(out+row_of[e->pass]-1,e);
    }
    uint64_t sum = 0;
    for (unsigned i=0; i<rows; ++i) {
        sum += out[i].ticks;
        sort_in(out,i);
    }
    *all = sum;
    return rows;
}
