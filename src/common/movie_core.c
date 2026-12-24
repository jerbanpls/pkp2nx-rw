/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What a movie decoder of the game has where: its inputs, packets and pictures.

   Three lines, each first in, first out: inputs the client may have (infree),
   packets for the decoder (pend), pictures for the client (outq). An input or
   output stands in a line at most once, so none of them can run over. The
   caller holds the decoder's lock, and that of the events for O2nMvDefer. */

#include "o2n/movie_core.h"

#include <string.h>

/* Takes entry `at` out of a line of n; those behind it move up. The lines are
   short, and one macro does it for each type without a call. */
#define CUT(line, n, at)                                 \
    do {                                                 \
        (n)--;                                           \
        for (int32_t to_ = (at); to_ < (n); to_++) {     \
            (line)[to_] = (line)[to_ + 1];               \
        }                                                \
    } while (0)

/* --- inputs ------------------------------------------------------------------ */

static bool is_input(int32_t i)
{
    return i >= 0 && i < O2N_MV_NIN;
}

/* Where input i stands in the free line, or -1. */
static int32_t free_place(const O2nMvCore *c, int32_t i)
{
    for (int32_t k = 0; k < c->ninfree; k++) {
        if (c->infree[k] == i) {
            return k;
        }
    }
    return -1;
}

static bool has_packet(const O2nMvCore *c, int32_t i)
{
    for (int32_t k = 0; k < c->npend; k++) {
        if (c->pend[k].in == i) {
            return true;
        }
    }
    return false;
}

/* The client had it when a reset took it back, and may still write to it. */
static bool is_stale(const O2nMvCore *c, int32_t i, uint64_t now)
{
    return c->instale[i] != 0 && now - c->instale[i] < O2N_MV_STALE_NS;
}

static void all_inputs_free(O2nMvCore *c)
{
    for (int32_t i = 0; i < O2N_MV_NIN; i++) {
        c->infree[i] = i;
        c->inown[i] = false;
    }
    c->ninfree = O2N_MV_NIN;
}

void o2n_mv_init(O2nMvCore *c, uint32_t in_cap, int nout)
{
    memset(c, 0, sizeof(*c));
    c->in_cap = in_cap;
    c->nout = nout >= 1 && nout <= O2N_MV_NOUT ? nout : O2N_MV_NOUT;
    all_inputs_free(c);
}

void o2n_mv_start(O2nMvCore *c)
{
    c->started = true;
}

uint32_t o2n_mv_acquire_input(O2nMvCore *c, uint64_t now, int32_t *idx, int32_t *left,
                              uint64_t *wake)
{
    *idx = -1;
    *left = 0;
    *wake = 0;
    if (!c->started || c->in_eos) {
        return O2N_MV_NO_INPUT;
    }
    int32_t at = 0;
    while (at < c->ninfree && is_stale(c, c->infree[at], now)) {
        at++;
    }
    if (at == c->ninfree) {
        /* All stale ones are of the same reset, so any of them says when. */
        if (at > 0) {
            *wake = c->instale[c->infree[0]] + O2N_MV_STALE_NS;
        }
        return O2N_MV_NO_INPUT;
    }
    const int32_t i = c->infree[at];
    CUT(c->infree, c->ninfree, at);
    c->inown[i] = true;
    c->instale[i] = 0;
    *idx = i;
    *left = c->ninfree;
    return 0;
}

/* --- packets ------------------------------------------------------------------ */

uint32_t o2n_mv_send(O2nMvCore *c, int32_t i, int32_t off, int32_t size, int64_t pts,
                     uint32_t flags, uint32_t *what)
{
    *what = 0;
    if (!is_input(i) || off < 0 || size < 0 || (int64_t)off + size > (int64_t)c->in_cap ||
        has_packet(c, i)) {
        return O2N_MV_BAD_ARG;
    }
    /* Behind the end nothing is decoded: the client only gives the input back,
       which it can do once. No line needs it, for only a reset hands out again. */
    if (c->in_eos && !c->inown[i] && c->instale[i] == 0) {
        return O2N_MV_BAD_ARG;
    }
    c->inown[i] = false;
    c->instale[i] = 0;
    if (c->in_eos) {
        return 0;
    }
    /* An input from before a reset, or never acquired, is taken as well; it may
       still stand in the free line then. */
    const int32_t at = free_place(c, i);
    if (at >= 0) {
        CUT(c->infree, c->ninfree, at);
    }
    c->pend[c->npend++] =
        (O2nMvPacket){.in = i, .off = off, .size = size, .flags = flags, .pts = pts};
    c->in_eos = (flags & O2N_MV_FLAG_EOS) != 0;
    *what = O2N_MV_SENT_QUEUED;
    return 0;
}

bool o2n_mv_pending(const O2nMvCore *c)
{
    return c->npend > 0;
}

bool o2n_mv_take(O2nMvCore *c, O2nMvPacket *pk, int32_t *slot)
{
    int32_t o = 0;
    while (o < c->nout && c->out[o].used) {
        o++;
    }
    if (c->npend == 0 || o == c->nout) {
        return false;
    }
    c->out[o].used = 1;
    *slot = o;
    *pk = c->pend[0];
    CUT(c->pend, c->npend, 0);

    /* An end mark without data comes with no time, or with the whole buffer. */
    if ((pk->flags & O2N_MV_FLAG_EOS) && (pk->pts < 0 || (uint32_t)pk->size >= c->in_cap)) {
        pk->size = 0;
    }
    return true;
}

/* The decoder is through with input i. A client may have sent it once more in
   the meantime, or got it back: then it is in use, or in the line already, and
   a second place would hand it out twice. */
static void input_done(O2nMvCore *c, int32_t i)
{
    if (is_input(i) && !c->inown[i] && !has_packet(c, i) && free_place(c, i) < 0) {
        c->infree[c->ninfree++] = i;
    }
}

uint32_t o2n_mv_done(O2nMvCore *c, const O2nMvPacket *pk, int32_t slot, bool got)
{
    input_done(c, pk->in);
    uint32_t events = c->in_eos ? 0 : 1u << O2N_MV_EV_INPUT;
    if (slot < 0 || slot >= c->nout) {
        return events;
    }
    /* The end is handed out also when no picture came with it. */
    if (!got && !(pk->flags & O2N_MV_FLAG_EOS)) {
        c->out[slot].used = 0; /* pic stays: what was there before a flush is still whole */
        return events;
    }
    c->out[slot] = (O2nMvOut){.used = 1, .pic = got, .flags = pk->flags, .pts = pk->pts};
    /* With more than one waiting the client is told as it fetches them. */
    if (c->noutq == 0) {
        events |= 1u << O2N_MV_EV_OUTPUT;
    }
    c->outq[c->noutq++] = slot;
    return events;
}

/* --- pictures ----------------------------------------------------------------- */

static bool is_held(const O2nMvCore *c, int32_t i)
{
    return i >= 0 && i < c->nout && c->out[i].cli;
}

static void output_back(O2nMvCore *c, int32_t i)
{
    c->out[i] = (O2nMvOut){0};
    c->held--;
}

uint32_t o2n_mv_acquire_output(O2nMvCore *c, int32_t *idx, int64_t *pts, uint32_t *flags,
                               int32_t *left, bool *next)
{
    if (!c->started || c->noutq == 0) {
        *idx = -1;
        *left = 0;
        *next = false;
        return O2N_MV_NO_OUTPUT;
    }
    const int32_t i = c->outq[0];
    CUT(c->outq, c->noutq, 0);
    c->out[i].cli = 1;
    c->held++;
    if (c->held > c->held_max) {
        c->held_max = c->held;
    }
    *idx = i;
    *pts = c->out[i].pts;
    *flags = c->out[i].flags;
    *left = c->noutq;
    *next = c->noutq > 0;
    return 0;
}

bool o2n_mv_release(O2nMvCore *c, int32_t i)
{
    if (!is_held(c, i)) {
        return false;
    }
    /* tex_rel: this client gives back what it has shown, see o2n_mv_rendered. */
    c->tex_rel |= c->out[i].rnd;
    output_back(c, i);
    return true;
}

/* Some clients never release. For them a picture is done with when the next one
   is in the texture; for one that does release, that would be too early. */
int o2n_mv_rendered(O2nMvCore *c, int32_t i)
{
    if (i < 0 || i >= c->nout) {
        return 0;
    }
    int freed = 0;
    for (int32_t k = 0; k < c->nout && !c->tex_rel; k++) {
        if (k != i && c->out[k].cli && c->out[k].rnd) {
            output_back(c, k);
            freed++;
        }
    }
    c->out[i].rnd = c->out[i].cli;
    return freed;
}

/* --- reset --------------------------------------------------------------------- */

void o2n_mv_reset(O2nMvCore *c, uint64_t now, bool close)
{
    for (int32_t i = 0; i < O2N_MV_NIN; i++) {
        c->instale[i] = !c->inown[i] ? 0 : now ? now : 1; /* 0 is "not stale" */
    }
    all_inputs_free(c);
    c->npend = 0;
    c->in_eos = false;

    /* After a flush the client may still read a picture it had. */
    for (int32_t i = 0; i < c->nout; i++) {
        c->out[i] = (O2nMvOut){.pic = close ? 0 : c->out[i].pic};
    }
    c->noutq = 0;
    c->held = 0;
}

/* --- events for later ------------------------------------------------------------ */

bool o2n_mv_defer_add(O2nMvDefer *d, uint32_t dec, int32_t ev, uint64_t due)
{
    /* Each OUTPUT stands for a picture; of the others the earliest is enough. */
    for (int32_t k = 0; k < d->n && ev != O2N_MV_EV_OUTPUT; k++) {
        if (d->q[k].dec == dec && d->q[k].ev == ev && d->q[k].due <= due) {
            return true;
        }
    }
    if (d->n >= O2N_MV_DEFER_MAX) {
        return false;
    }
    d->q[d->n].dec = dec;
    d->q[d->n].ev = ev;
    d->q[d->n].due = due;
    d->n++;
    return true;
}

void o2n_mv_defer_drop(O2nMvDefer *d, uint32_t dec)
{
    int32_t kept = 0;
    for (int32_t k = 0; k < d->n; k++) {
        if (d->q[k].dec != dec) {
            d->q[kept++] = d->q[k];
        }
    }
    d->n = kept;
}

bool o2n_mv_defer_next(O2nMvDefer *d, uint64_t now, uint32_t *dec, int32_t *ev, uint64_t *next)
{
    uint64_t earliest = 0;
    for (int32_t k = 0; k < d->n; k++) {
        const uint64_t due = d->q[k].due;
        if (due <= now) {
            *dec = d->q[k].dec;
            *ev = d->q[k].ev;
            CUT(d->q, d->n, k);
            return true;
        }
        if (k == 0 || due < earliest) {
            earliest = due;
        }
    }
    *next = earliest;
    return false;
}
