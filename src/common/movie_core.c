/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What a movie decoder of the game has where: see o2n/movie_core.h.

   A buffer is in exactly one place, which it says itself; there are no lists
   that could disagree with it. The caller holds the decoder's lock, and that of
   the events for O2nMvLaters. */

#include "o2n/movie_core.h"

#include <stddef.h>

/* So long an input rests that a reset took from the client (ns). */
#define STALE_NS 250000000ull

static void move(O2nMvCore *c, O2nMvBuffer *b, O2nMvWhere to)
{
    b->where = to;
    b->turn = c->turns++;
}

/* Of the n buffers, how many are there, and which came first (-1: none). */
typedef struct {
    int32_t count, first;
} Found;

static Found find(const O2nMvBuffer *b, int32_t n, O2nMvWhere where)
{
    Found f = {.first = -1};
    for (int32_t i = 0; i < n; i++) {
        if (b[i].where == where) {
            f.count++;
            f.first = f.first < 0 || b[i].turn < b[f.first].turn ? i : f.first;
        }
    }
    return f;
}

static Found packets(const O2nMvCore *c)
{
    return find(c->in, O2N_MV_NIN, O2N_MV_QUEUED);
}

/* --- the whole decoder ------------------------------------------------------- */

void o2n_mv_init(O2nMvCore *c, uint32_t in_cap, int32_t nout)
{
    const bool sound = nout >= 1 && nout <= O2N_MV_NOUT;
    *c = (O2nMvCore){.in_cap = in_cap, .nout = sound ? nout : O2N_MV_NOUT};
    o2n_mv_flush(c, 0);
}

void o2n_mv_run(O2nMvCore *c, bool on)
{
    c->started = on;
}

void o2n_mv_flush(O2nMvCore *c, uint64_t now)
{
    for (O2nMvBuffer *b = c->in; b < c->in + O2N_MV_NIN; b++) {
        const uint64_t since = now ? now : 1; /* 0 is "none did" */
        b->taken_at = b->where == O2N_MV_CLIENT ? since : 0;
        move(c, b, O2N_MV_FREE);
    }
    for (O2nMvBuffer *b = c->out; b < c->out + c->nout; b++) {
        b->where = O2N_MV_FREE;
    }
    c->ended = false;
}

void o2n_mv_close(O2nMvCore *c, uint64_t now)
{
    o2n_mv_flush(c, now);
    for (int32_t i = 0; i < c->nout; i++) {
        c->out[i].pic = false;
    }
}

/* --- packets ------------------------------------------------------------------ */

O2nMvInput o2n_mv_get_input(O2nMvCore *c, uint64_t now)
{
    O2nMvInput got = {.idx = -1};
    uint64_t rested = 0; /* the same for all that rest: one reset took them */
    const bool open = c->started && !c->ended;
    for (int32_t i = 0; open && i < O2N_MV_NIN; i++) {
        const O2nMvBuffer *b = &c->in[i];
        if (b->where != O2N_MV_FREE) {
            continue;
        }
        got.left++;
        if (b->taken_at && now - b->taken_at < STALE_NS) {
            rested = b->taken_at + STALE_NS;
        } else if (got.idx < 0 || b->turn < c->in[got.idx].turn) {
            got.idx = i;
        }
    }
    if (got.idx < 0) {
        return (O2nMvInput){.idx = -1, .again = rested};
    }
    c->in[got.idx].where = O2N_MV_CLIENT;
    c->in[got.idx].taken_at = 0;
    got.left--;
    return got;
}

/* An end mark without data comes with no time, or with the whole buffer. */
static bool is_bare_end(const O2nMvCore *c, const O2nMvPacket *p)
{
    return (p->flags & O2N_MV_FLAG_EOS) && (p->pts < 0 || p->size >= (int64_t)c->in_cap);
}

/* The client may also send an input it never got, or had before a reset. */
O2nMvSent o2n_mv_send(O2nMvCore *c, const O2nMvPacket *p)
{
    O2nMvBuffer *const b = p->in >= 0 && p->in < O2N_MV_NIN ? &c->in[p->in] : NULL;
    if (!b || b->where == O2N_MV_QUEUED || p->off < 0 || p->size < 0 ||
        (int64_t)p->off + p->size > c->in_cap) {
        return O2N_MV_REFUSED;
    }
    if (!c->ended) {
        b->packet = *p;
        b->packet.size = is_bare_end(c, p) ? 0 : p->size;
        b->taken_at = 0;
        move(c, b, O2N_MV_QUEUED);
        c->ended = p->flags & O2N_MV_FLAG_EOS;
        c->kick = true;
        return O2N_MV_ACCEPTED;
    }
    /* Behind the end nothing is decoded: the client only gives back what it has,
       or had when a reset came, and that once. */
    if (b->where == O2N_MV_CLIENT || b->taken_at) {
        b->where = O2N_MV_SPENT;
        b->taken_at = 0;
        return O2N_MV_TAKEN_BACK;
    }
    return O2N_MV_REFUSED;
}

int32_t o2n_mv_waiting(const O2nMvCore *c)
{
    return packets(c).count;
}

/* --- the worker's side ---------------------------------------------------------- */

bool o2n_mv_take(O2nMvCore *c, O2nMvJob *job)
{
    const int32_t in = packets(c).first;
    int32_t out = 0;
    while (out < c->nout && c->out[out].where != O2N_MV_FREE) {
        out++;
    }
    if (in < 0 || out == c->nout) {
        return false;
    }
    c->in[in].where = c->out[out].where = O2N_MV_WORKER;
    *job = (O2nMvJob){.packet = c->in[in].packet, .out = out};
    return true;
}

O2nMvNews o2n_mv_done(O2nMvCore *c, const O2nMvJob *job, bool got)
{
    /* Sent once more in the meantime it waits again, and is not free. */
    O2nMvBuffer *const in = &c->in[job->packet.in];
    if (in->where == O2N_MV_WORKER) {
        move(c, in, O2N_MV_FREE);
    }
    O2nMvNews news = {.input = !c->ended};
    if (job->out < 0 || job->out >= c->nout) {
        return news;
    }
    O2nMvBuffer *const out = &c->out[job->out];
    if (got || (job->packet.flags & O2N_MV_FLAG_EOS)) { /* the end is handed out in any case */
        /* With one waiting already the client is told as it fetches that. */
        news.output = find(c->out, c->nout, O2N_MV_QUEUED).count == 0;
        out->packet = job->packet;
        out->pic = got;
        move(c, out, O2N_MV_QUEUED);
    } else {
        out->where = O2N_MV_FREE; /* a picture from before a flush is still whole */
    }
    return news;
}

/* --- pictures ----------------------------------------------------------------- */

O2nMvPicture o2n_mv_get_output(O2nMvCore *c)
{
    const Found ready = find(c->out, c->nout, O2N_MV_QUEUED);
    if (!c->started || !ready.count) {
        return (O2nMvPicture){.idx = -1};
    }
    O2nMvBuffer *const b = &c->out[ready.first];
    b->where = O2N_MV_CLIENT;
    const int32_t held = find(c->out, c->nout, O2N_MV_CLIENT).count +
                         find(c->out, c->nout, O2N_MV_SHOWN).count;
    c->held_max = c->held_max < held ? held : c->held_max;
    return (O2nMvPicture){.idx = ready.first,
                          .left = ready.count - 1,
                          .flags = b->packet.flags,
                          .pts = b->packet.pts};
}

/* The worker may have waited for an output. */
static void output_back(O2nMvCore *c, O2nMvBuffer *b)
{
    b->where = O2N_MV_FREE;
    b->pic = false;
    c->kick |= packets(c).count > 0;
}

bool o2n_mv_release(O2nMvCore *c, int32_t i)
{
    O2nMvBuffer *const b = i >= 0 && i < c->nout ? &c->out[i] : NULL;
    const bool held = b && (b->where == O2N_MV_CLIENT || b->where == O2N_MV_SHOWN);
    if (held) {
        c->releases |= b->where == O2N_MV_SHOWN;
        output_back(c, b);
    }
    return held;
}

/* Some clients never release. For them a picture is done with when the next one
   is in the texture; for one that does release, that would be too early. */
void o2n_mv_shown(O2nMvCore *c, int32_t i)
{
    const bool known = i >= 0 && i < c->nout;
    for (int32_t k = 0; known && k < c->nout; k++) {
        O2nMvBuffer *const b = &c->out[k];
        if (k == i) {
            b->where = b->where == O2N_MV_CLIENT ? O2N_MV_SHOWN : b->where;
        } else if (b->where == O2N_MV_SHOWN && !c->releases) {
            output_back(c, b);
        }
    }
}

/* --- the pictures' size ------------------------------------------------------ */

O2nMvSize o2n_mv_size(const O2nMvFormat *f)
{
    return f->size.w > 0 && f->size.h > 0 ? f->size : (O2nMvSize){1920, 1080};
}

bool o2n_mv_size_open(const O2nMvFormat *f)
{
    return !f->settled && (f->old || !f->size.w);
}

bool o2n_mv_size_offer(O2nMvFormat *f, O2nMvSize s)
{
    const bool taken = !f->settled && s.w > 0 && s.h > 0;
    if (taken) {
        f->size = s;
        f->old = false;
    }
    return taken;
}

void o2n_mv_size_configure(O2nMvFormat *f, O2nMvSize s)
{
    if (f->stopped) {
        o2n_mv_size_anew(f);
    }
    o2n_mv_size_offer(f, s);
}

void o2n_mv_size_anew(O2nMvFormat *f)
{
    f->settled = false;
    f->old = true;
}

bool o2n_mv_size_settle(O2nMvFormat *f)
{
    const bool open = !f->settled;
    f->size = o2n_mv_size(f);
    f->settled = true;
    f->old = false;
    return open;
}

/* --- events for later ------------------------------------------------------------ */

static void later_cut(O2nMvLaters *l, int32_t at)
{
    for (l->n--; at < l->n; at++) {
        l->list[at] = l->list[at + 1];
    }
}

bool o2n_mv_later_add(O2nMvLaters *l, O2nMvLater e)
{
    /* Each OUTPUT stands for a picture; of the others the earliest is enough. */
    for (int32_t k = 0; k < l->n && e.ev != O2N_MV_EV_OUTPUT; k++) {
        const O2nMvLater *there = &l->list[k];
        if (there->dec == e.dec && there->ev == e.ev && there->due <= e.due) {
            return true;
        }
    }
    const bool room = l->n < O2N_MV_LATER_MAX;
    if (room) {
        l->list[l->n++] = e;
    }
    return room;
}

void o2n_mv_later_drop(O2nMvLaters *l, uint32_t dec)
{
    for (int32_t k = l->n - 1; k >= 0; k--) {
        if (l->list[k].dec == dec) {
            later_cut(l, k);
        }
    }
}

bool o2n_mv_later_next(O2nMvLaters *l, uint64_t now, O2nMvLater *next)
{
    uint64_t earliest = 0;
    for (int32_t k = 0; k < l->n; k++) {
        const O2nMvLater e = l->list[k];
        if (e.due <= now) {
            *next = e;
            later_cut(l, k);
            return true;
        }
        earliest = k && earliest < e.due ? earliest : e.due;
    }
    next->due = earliest;
    return false;
}
