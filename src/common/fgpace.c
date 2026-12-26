/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/fgpace.h"

#include <string.h>

#define MS 1000000ull
#define PERIOD_MIN (6 * MS)
#define PERIOD_MAX (26 * MS)
#define PAUSE_REFRESHES 8u  /* a longer gap is a pause */
#define EARLY_NS (3 * MS)   /* a told time so much before we were woken is that refresh's */
#define MATCH_NS (4 * MS)   /* our time of a present and the queue's, at most apart */

static uint64_t apart(uint64_t a, uint64_t b)
{
    return a > b ? a - b : b - a;
}

static void tick_put(O2nFgpTicks *t, uint64_t at)
{
    const uint64_t n = t->n;
    __atomic_store_n(&t->at[n % O2N_FGP_TICKS], at, __ATOMIC_RELAXED);
    __atomic_store_n(&t->n, n + 1, __ATOMIC_RELEASE);
}

void o2n_fgp_tick(O2nFgpTicks *t, uint64_t now)
{
    if (!t->n) {
        tick_put(t, now);
        return;
    }
    const uint64_t last = t->at[(t->n - 1) % O2N_FGP_TICKS];
    const uint64_t gap = now > last ? now - last : 0;
    uint64_t period = t->period;
    if (!period) {
        if (gap >= PERIOD_MIN && gap <= PERIOD_MAX) {
            __atomic_store_n(&t->period, gap, __ATOMIC_RELEASE);
        }
        tick_put(t, now);
        return;
    }
    const uint64_t steps = (gap + period / 2) / period;
    if (!steps) {
        return; /* woken twice for one */
    }
    if (steps > PAUSE_REFRESHES) {
        /* The numbers jump far enough that nothing across the pause fits. */
        t->restarts++;
        for (uint32_t i = 0; i < O2N_FGP_TICKS; i++) {
            __atomic_store_n(&t->at[i], 0, __ATOMIC_RELAXED);
        }
        __atomic_store_n(&t->n, t->n + O2N_FGP_TICKS, __ATOMIC_RELEASE);
        tick_put(t, now);
        return;
    }
    for (uint64_t k = 1; k < steps; k++) {
        t->filled++;
        tick_put(t, last + gap * k / steps);
    }
    tick_put(t, now);
    const uint64_t one = gap / steps;
    period = one > period ? period + (one - period) / 32 : period - (period - one) / 32;
    __atomic_store_n(&t->period, period, __ATOMIC_RELEASE);
}

void o2n_fgp_break(O2nFgpace *p)
{
    if (p->made) {
        O2nFgpPic *last = o2n_fgp_pic(p, p->made - 1);
        if (last && last->queued) {
            /* A gap in the numbers: the picture after it is a first one. */
            memset(&p->pic[p->made % O2N_FGP_PICS], 0, sizeof(p->pic[0]));
            p->made++;
        }
    }
}

O2nFgpPic *o2n_fgp_pic(O2nFgpace *p, uint64_t number)
{
    return number < p->made && p->made - number <= O2N_FGP_PICS ? &p->pic[number % O2N_FGP_PICS]
                                                                : NULL;
}

O2nFgpPic *o2n_fgp_begin(O2nFgpace *p, bool generated, uint64_t asked)
{
    const O2nFgpPic *before = p->made ? o2n_fgp_pic(p, p->made - 1) : NULL;
    const bool first = !before || !before->queued;
    O2nFgpPic *x = &p->pic[p->made++ % O2N_FGP_PICS];
    *x = (O2nFgpPic){.generated = generated, .first = first, .asked = asked};
    return x;
}

/* The first refresh after `from` whose time is past `ready`; 0: not yet, or
   not remembered any more (*lost). */
static uint64_t refresh_after(const O2nFgpTicks *t, uint64_t from, uint64_t ready, bool *lost)
{
    const uint64_t n = __atomic_load_n(&t->n, __ATOMIC_ACQUIRE);
    const uint64_t oldest = n > O2N_FGP_TICKS - 8 ? n - (O2N_FGP_TICKS - 8) : 0;
    uint64_t i = from + 1 > oldest ? from + 1 : oldest;
    for (; i < n; i++) {
        const uint64_t at = __atomic_load_n(&t->at[i % O2N_FGP_TICKS], __ATOMIC_RELAXED);
        if (at > ready) {
            /* Remembered only from here on: it may have been an earlier one. */
            *lost = i == oldest && i > from + 1;
            return *lost ? 0 : i;
        }
    }
    return 0;
}

static void quarter_note(uint32_t bins[4], const O2nFgpTicks *t, uint64_t land, uint64_t when)
{
    const uint64_t period = __atomic_load_n(&t->period, __ATOMIC_ACQUIRE);
    const uint64_t at = __atomic_load_n(&t->at[land % O2N_FGP_TICKS], __ATOMIC_RELAXED);
    if (period && at) {
        /* Counted back from the refresh that showed it, whole refreshes left out. */
        const uint64_t before = at > when ? (at - when) % period : 0;
        bins[3 - (before * 4 / period & 3)]++;
    }
}

static uint64_t tick_at(const O2nFgpTicks *t, uint64_t i)
{
    return __atomic_load_n(&t->at[i % O2N_FGP_TICKS], __ATOMIC_RELAXED);
}

/* The split of game's picture i, whose refresh is known. */
static void split_note(O2nFgpace *p, const O2nFgpTicks *t, uint64_t i)
{
    const O2nFgpPic *x = o2n_fgp_pic(p, i), *gen = x->first || !i ? NULL : o2n_fgp_pic(p, i - 1);
    if (!gen || !gen->generated) {
        gen = NULL;
    }
    if (!x->drawn || (gen && !gen->land)) {
        return;
    }
    const O2nFgpPic *first = gen ? gen : x;
    const uint64_t made = first->done > x->drawn ? first->done - x->drawn : 0;
    const uint64_t ready = x->done > x->queued ? x->done : x->queued;
    bool lost = false;
    const uint64_t due = refresh_after(t, 0, ready, &lost);
    /* What the first picture takes with nothing in its way: the least seen,
       which slowly follows when the work grows. */
    uint64_t *least = &p->least[gen != NULL];
    *least = !*least || made < *least ? made : *least + (made - *least) / 256;
    uint64_t able = x->drawn + *least;
    able = able > first->queued ? able : first->queued;
    const uint64_t able_due = refresh_after(t, 0, able, &lost);
    if (!due || !able_due || due > x->land || able_due > first->land) {
        return;
    }
    O2nFgpSplit *s = &p->w.split[gen != NULL];
    s->n++;
    s->frame += (int64_t)(x->drawn - x->asked);
    s->made += (int64_t)(first->done - x->drawn);
    s->second += (int64_t)(x->done - first->done);
    s->refresh += (int64_t)(tick_at(t, due) - x->done);
    s->order += (int64_t)(tick_at(t, x->land) - tick_at(t, due));
    const uint64_t spare = first->land - able_due;
    s->spare[spare < 3 ? spare : 3]++;
}

/* The refresh a told time belongs to; 0: not remembered. */
static uint64_t refresh_of(const O2nFgpTicks *t, uint64_t told)
{
    const uint64_t n = __atomic_load_n(&t->n, __ATOMIC_ACQUIRE);
    for (uint64_t i = n; i > 1 && n - i < O2N_FGP_TICKS - 8; i--) {
        const uint64_t at = tick_at(t, i - 1);
        if (at && at <= told + EARLY_NS) {
            return i - 1;
        }
    }
    return 0;
}

/* Picture i, whose told time is known, against what we know of it. */
static void told_note(O2nFgpace *p, const O2nFgpTicks *t, uint64_t i)
{
    O2nFgpWindow *w = &p->w;
    const O2nFgpPic *x = o2n_fgp_pic(p, i), *gen = x->first || !i ? NULL : o2n_fgp_pic(p, i - 1);
    const uint64_t shown = refresh_of(t, x->told);
    if (!shown || !x->done) {
        return;
    }
    const int64_t after = (int64_t)(x->told - x->done);
    const int64_t phase = (int64_t)(x->told - tick_at(t, shown));
    w->told_least = !w->told_n || after < w->told_least ? after : w->told_least;
    w->phase_least = !w->told_n || phase < w->phase_least ? phase : w->phase_least;
    w->phase_most = !w->told_n || phase > w->phase_most ? phase : w->phase_most;
    w->phase += phase;
    w->told_early += after < 0;
    w->told_n++;
    if (x->land) {
        w->against[shown + 1 < x->land ? 0 : shown < x->land ? 1 : shown == x->land ? 2 : 3]++;
    }
    if (x->generated || !x->drawn) {
        return;
    }
    if (!gen || !gen->generated) {
        gen = NULL;
    }
    const O2nFgpPic *first = gen ? gen : x;
    const uint64_t first_shown = first->told ? refresh_of(t, first->told) : 0;
    const uint64_t ready = x->drawn + p->least[gen != NULL];
    const uint64_t able = ready > first->queued ? ready : first->queued;
    bool lost = false;
    const uint64_t able_due = refresh_after(t, 0, able, &lost);
    if (!first_shown || !able_due) {
        return;
    }
    O2nFgpToldSplit *s = &w->told_split[gen != NULL];
    s->n++;
    s->delay += (int64_t)(x->told - x->asked);
    s->wait += (int64_t)(first->told - first->done);
    s->turn += (int64_t)(x->told - first->told);
    const uint64_t spare = first_shown > able_due ? first_shown - able_due : 0;
    s->spare[spare < 3 ? spare : 3]++;
}

/* The image of picture i was the one of picture i - images before, on the
   screen until the one after that: the GPU cannot have filled it earlier. */
static void image_check(O2nFgpace *p, const O2nFgpTicks *t, uint64_t i)
{
    if (p->images < 2 || i < p->images) {
        return;
    }
    for (uint64_t k = i - p->images + 1; k <= i; k++) {
        const O2nFgpPic *x = o2n_fgp_pic(p, k);
        if (!x || !x->asked || x->first || !x->land) {
            return;
        }
    }
    const uint64_t freed = tick_at(t, o2n_fgp_pic(p, i - p->images + 1)->land);
    p->w.image_n++;
    p->w.image_early += o2n_fgp_pic(p, i)->done + MS < freed;
}

static void land_work(O2nFgpace *p, const O2nFgpTicks *t)
{
    for (; p->landed < p->made; p->landed++) {
        O2nFgpPic *x = o2n_fgp_pic(p, p->landed);
        if (!x || !x->asked) {
            continue; /* forgotten, or a break */
        }
        if (!x->queued || !x->done) {
            if (p->made - p->landed > O2N_FGP_PICS / 2) {
                p->w.lost++;
                x->first = true;
                continue;
            }
            return;
        }
        if (!p->w.gpu_n++ || (int64_t)(x->done - x->asked) < p->w.gpu_least) {
            p->w.gpu_least = (int64_t)(x->done - x->asked);
        }
        const O2nFgpPic *before = p->landed ? o2n_fgp_pic(p, p->landed - 1) : NULL;
        const uint64_t ready = x->done > x->queued ? x->done : x->queued;
        const uint64_t from = !x->first && before && before->land ? before->land : 0;
        bool lost = false;
        const uint64_t land = refresh_after(t, from, ready, &lost);
        if (!land) {
            if (!lost && p->made - p->landed <= O2N_FGP_PICS / 2) {
                return;
            }
            p->w.lost++;
            continue;
        }
        x->land = land;
        quarter_note(p->w.queue_at[x->generated], t, land, x->queued);
        quarter_note(p->w.ready_at[x->generated], t, land, x->done);
        const uint64_t at = __atomic_load_n(&t->at[land % O2N_FGP_TICKS], __ATOMIC_RELAXED);
        if (!x->generated) {
            if (at > x->asked) {
                p->w.delay_ns += at - x->asked;
                p->w.delay_n++;
            }
            split_note(p, t, p->landed);
        }
        image_check(p, t, p->landed);
    }
}

#define NOT_KNOWN UINT64_MAX

/* Refreshes from picture a to b in one way. */
static uint64_t between(const O2nFgpPic *a, const O2nFgpPic *b, uint32_t way, uint64_t period)
{
    if (!way) {
        return a->land && b->land > a->land ? b->land - a->land : NOT_KNOWN;
    }
    return period && a->told && b->told >= a->told ? (b->told - a->told + period / 2) / period
                                                              : NOT_KNOWN;
}

static void count_real(O2nFgpace *p, O2nFgpCounts *c, uint64_t i, uint32_t way, uint64_t period)
{
    const O2nFgpPic *x = o2n_fgp_pic(p, i), *next = o2n_fgp_pic(p, i + 1);
    const O2nFgpPic *before = i ? o2n_fgp_pic(p, i - 1) : NULL;
    if (!before || x->first) {
        return;
    }
    if (!before->generated) {
        const uint64_t since = between(before, x, way, period);
        c->alone += since != NOT_KNOWN;
        c->alone_two += since == 2;
        c->alone_late += since > 2 && since != NOT_KNOWN;
        return;
    }
    const uint64_t gen = between(before, x, way, period);
    const uint64_t real = next->first ? NOT_KNOWN : between(x, next, way, period);
    if (gen == NOT_KNOWN || real == NOT_KNOWN) {
        return;
    }
    c->pairs++;
    c->even += gen == 1 && real == 1;
    c->gen_unseen += !gen;
    c->real_unseen += !real;
    c->gen_long += gen > 1;
    c->real_two += real == 2;
    c->real_more += real > 2;
}

/* A picture is counted once the one after it is known, or cannot be. */
static void count_work(O2nFgpace *p, const O2nFgpTicks *t, uint32_t way, uint64_t period)
{
    O2nFgpCounts *c = way ? &p->w.told : &p->w.worked;
    for (; p->counted[way] + 1 < p->made; p->counted[way]++) {
        const uint64_t i = p->counted[way];
        const O2nFgpPic *x = o2n_fgp_pic(p, i), *next = o2n_fgp_pic(p, i + 1);
        if (!x || !next || !x->asked) {
            continue;
        }
        if (next->asked) {
            const bool known = i + 1 < p->landed && (!way || (x->told && next->told));
            if (!known && p->made - i <= O2N_FGP_PICS / 2) {
                return;
            }
        }
        if (way) {
            p->w.untold += !x->told;
            if (x->told) {
                told_note(p, t, i);
            }
            const uint64_t mine = between(x, next, 0, period), theirs = between(x, next, 1, period);
            if (theirs != NOT_KNOWN && !next->first) {
                p->w.off_grid += apart(next->told - x->told, theirs * period) >= 2 * MS;
                p->w.agree += mine == theirs;
                p->w.differ += mine != NOT_KNOWN && mine != theirs;
            }
        }
        if (!x->generated) {
            count_real(p, c, i, way, period);
        }
    }
}

void o2n_fgp_settle(O2nFgpace *p, const O2nFgpTicks *t)
{
    const uint64_t period = __atomic_load_n(&t->period, __ATOMIC_ACQUIRE);
    land_work(p, t);
    count_work(p, t, 0, period);
    count_work(p, t, 1, period);
}

/* A reply: a status, the number of places, then for each picture, newest first,
   its number, the time it was queued, the time it was shown (0: not yet) and its
   state (2 queued, 3 shown), in 28 bytes. Places not used yet are 0 and come
   last. Seen on a Switch 1, 2026-12. */
#define HISTORY_ENTRY 28u
bool o2n_fgp_history_read(const void *reply, size_t bytes, O2nFgpHistory out[O2N_FGP_HISTORY],
                          uint32_t *count)
{
    int32_t head[2];
    *count = 0;
    if (bytes < sizeof(head)) {
        return false;
    }
    memcpy(head, reply, sizeof(head));
    if (head[0] || head[1] <= 0 || head[1] > (int32_t)O2N_FGP_HISTORY ||
        bytes < sizeof(head) + (size_t)head[1] * HISTORY_ENTRY) {
        return false;
    }
    const uint8_t *at = (const uint8_t *)reply + sizeof(head);
    uint32_t n = 0;
    for (int32_t i = 0; i < head[1]; i++, at += HISTORY_ENTRY) {
        memcpy(&out[i].frame, at, 8);
        memcpy(&out[i].queued, at + 8, 8);
        memcpy(&out[i].shown, at + 16, 8);
        memcpy(&out[i].state, at + 24, 4);
        if (!out[i].queued) {
            break;
        }
        if (i && out[i].frame + 1 != out[i - 1].frame) {
            return false;
        }
        n++;
    }
    *count = n;
    return n != 0;
}

bool o2n_fgp_history_take(O2nFgpace *p, const O2nFgpHistory *h, uint32_t count)
{
    /* Which of our pictures the newest entry is: the one with which the times
       of the presents agree best. */
    uint64_t best = 0, best_sum = UINT64_MAX;
    for (uint64_t back = 1; back <= 6 && back <= p->made; back++) {
        const uint64_t top = p->made - back;
        uint64_t sum = 0;
        uint32_t n = 0;
        for (uint32_t i = 0; i < count && i <= top; i++) {
            const O2nFgpPic *x = o2n_fgp_pic(p, top - i);
            if (!x || !x->queued) {
                break;
            }
            sum += apart(x->queued, (uint64_t)h[i].queued);
            n++;
        }
        if (n >= 2 && sum / n < best_sum) {
            best_sum = sum / n;
            best = top;
        }
    }
    if (best_sum > MATCH_NS) {
        return false;
    }
    for (uint32_t i = 0; i < count && i <= best; i++) {
        O2nFgpPic *x = o2n_fgp_pic(p, best - i);
        if (!x || !x->queued) {
            break;
        }
        if (!x->told && h[i].shown > 0 && (uint64_t)h[i].shown + MATCH_NS > x->queued) {
            x->told = (uint64_t)h[i].shown;
        }
    }
    return true;
}
