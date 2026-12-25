// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/vdec_core.h>
#include <string.h>

uint32_t o2n_vd_pending(const O2nVdCore *c)
{
    return c->packets.count + c->nheld + c->busy;
}

bool o2n_vd_wants_more(const O2nVdCore *c)
{
    return o2n_vd_pending(c) < O2N_VD_READY;
}

/* --- rings ---------------------------------------------------------------- */

/* The place behind the last one, and the first one, which leaves the ring. */
static uint32_t ring_add(O2nVdRing *r, uint32_t cap)
{
    return (r->head + r->count++) % cap;
}

static uint32_t ring_next(O2nVdRing *r, uint32_t cap)
{
    const uint32_t first = r->head;
    *r = (O2nVdRing){.head = (first + 1) % cap, .count = r->count - 1};
    return first;
}

/* Takes a buffer out of a ring; the others keep their order. */
static void ring_erase(O2nVdRing *r, uint8_t *at, uint32_t cap, uint32_t buffer)
{
    O2nVdRing kept = {.head = r->head};
    for (uint32_t k = 0; k < r->count; k++) {
        const uint8_t b = at[(r->head + k) % cap];
        if (b != buffer)
            at[ring_add(&kept, cap)] = b;
    }
    *r = kept;
}

/* --- outcomes -------------------------------------------------------------- */

/* The lists are large and only read as far as they are filled. */
static void begin(O2nVdOutcome *out)
{
    out->nfilled = out->ndropped = 0;
    out->not_offered = false;
    out->ev = O2N_VD_EV_KEEP;
}

/* The game waits for the event only when it was told to: it is signalled as
   the last thing too many is through, not each time there is room. */
static int event_after(const O2nVdCore *c, bool wanted)
{
    const bool wants = o2n_vd_wants_more(c);
    return !wants ? O2N_VD_EV_CLEAR : wanted ? O2N_VD_EV_KEEP : O2N_VD_EV_SIGNAL;
}

static void discard(O2nVdOutcome *out, uint16_t pic)
{
    if (pic != O2N_VD_NO_PIC)
        out->dropped[out->ndropped++] = pic;
}

/* --- pictures to buffers ------------------------------------------------------ */

static void fill(O2nVdCore *c, O2nVdPicture p, O2nVdOutcome *out)
{
    const uint8_t i = c->empty[ring_next(&c->empties, O2N_VD_BUFS)];
    c->buf[i].show = p;
    out->filled[out->nfilled++] = i;
    c->pictures += p.pic != O2N_VD_NO_PIC;
}

/* Hands waiting pictures to buffers in order. The end of the stream has no
   picture of its own then and comes behind the last one. */
static void transfer(O2nVdCore *c, O2nVdOutcome *out)
{
    uint32_t n = 0;
    while (n < c->nheld && c->empties.count)
        fill(c, c->held[n++], out);
    c->nheld -= n;
    for (uint32_t k = 0; n && k < c->nheld; k++)
        c->held[k] = c->held[k + n];
    if (c->end_waits && c->empties.count) {
        fill(c, (O2nVdPicture){.pic = O2N_VD_NO_PIC, .eos = true}, out);
        c->end_waits = false;
    }
}

/* --- output buffers -------------------------------------------------------------- */

static bool is_filled(const O2nVdBuf *b)
{
    return b->show.pic != O2N_VD_NO_PIC || b->show.eos;
}

/* Empties a buffer, wherever it is. */
static void renew(O2nVdCore *c, uint32_t i, O2nVdOutcome *out)
{
    ring_erase(&c->offers, c->offered, O2N_VD_FIFO, i);
    ring_erase(&c->empties, c->empty, O2N_VD_BUFS, i);
    discard(out, c->buf[i].show.pic);
    c->buf[i].show = (O2nVdPicture){.pic = O2N_VD_NO_PIC};
    c->buf[i].gen += c->buf[i].gen == UINT32_MAX ? 2 : 1;
}

/* It can be acquired and waits for a picture, which may be there already. */
static void offer(O2nVdCore *c, uint32_t i, O2nVdOutcome *out)
{
    const bool wanted = o2n_vd_wants_more(c);
    c->empty[ring_add(&c->empties, O2N_VD_BUFS)] = (uint8_t)i;
    out->not_offered = c->offers.count == O2N_VD_FIFO;
    if (!out->not_offered)
        c->offered[ring_add(&c->offers, O2N_VD_FIFO)] = (uint8_t)i;
    transfer(c, out);
    out->ev = event_after(c, wanted);
}

bool o2n_vd_register(O2nVdCore *c, uint32_t i, uint32_t pool, uint32_t pidx, O2nVdOutcome *out)
{
    begin(out);
    const bool known = i < O2N_VD_BUFS;
    if (known) {
        renew(c, i, out);
        c->buf[i].reg = true;
        c->buf[i].pool = pool;
        c->buf[i].pidx = pidx;
        offer(c, i, out);
    }
    return known;
}

bool o2n_vd_release(O2nVdCore *c, uint32_t i, O2nVdOutcome *out)
{
    begin(out);
    const bool known = i < O2N_VD_BUFS && c->buf[i].reg;
    if (known) {
        renew(c, i, out);
        offer(c, i, out);
    }
    return known;
}

bool o2n_vd_unregister(O2nVdCore *c, uint32_t i, O2nVdOutcome *out)
{
    begin(out);
    const bool known = i < O2N_VD_BUFS;
    if (known) {
        renew(c, i, out);
        c->buf[i].reg = false;
    }
    return known;
}

bool o2n_vd_acquire(O2nVdCore *c, O2nVdTicket *t)
{
    const bool any = c->offers.count != 0;
    if (any) {
        const uint32_t i = c->offered[ring_next(&c->offers, O2N_VD_FIFO)];
        *t = (O2nVdTicket){.buf = i, .gen = c->buf[i].gen};
    }
    return any;
}

/* A filled buffer keeps its generation until it is emptied. */
bool o2n_vd_reached(const O2nVdCore *c, O2nVdTicket t)
{
    const O2nVdBuf *b = t.buf < O2N_VD_BUFS ? &c->buf[t.buf] : NULL;
    return !b || (is_filled(b) && b->gen >= t.gen);
}

uint32_t o2n_vd_awaited(const O2nVdCore *c)
{
    uint32_t empty = c->empties.count;
    for (uint32_t k = 0; k < c->offers.count; k++)
        empty -= !is_filled(&c->buf[c->offered[(c->offers.head + k) % O2N_VD_FIFO]]);
    return empty;
}

const O2nVdPicture *o2n_vd_picture(const O2nVdCore *c, uint32_t i)
{
    const bool there = i < O2N_VD_BUFS && c->buf[i].reg && is_filled(&c->buf[i]);
    return there ? &c->buf[i].show : NULL;
}

/* --- packets ----------------------------------------------------------------------- */

int32_t o2n_vd_next_place(const O2nVdCore *c)
{
    O2nVdRing after = c->packets;
    return o2n_vd_pending(c) < O2N_VD_HOLD ? (int32_t)ring_add(&after, O2N_VD_HOLD) : -1;
}

bool o2n_vd_submit(O2nVdCore *c, O2nVdPacket p)
{
    if (o2n_vd_next_place(c) < 0) {
        c->refused++;
        return false;
    }
    c->packet[ring_add(&c->packets, O2N_VD_HOLD)] = p;
    c->submits++;
    return true;
}

bool o2n_vd_take(O2nVdCore *c, O2nVdJob *job)
{
    /* One packet at a time, and only while a picture could still be kept. */
    if (c->busy || !c->packets.count || c->nheld == O2N_VD_PICS)
        return false;
    const uint32_t place = ring_next(&c->packets, O2N_VD_HOLD);
    *job = (O2nVdJob){.packet = c->packet[place], .place = place, .epoch = c->epoch,
                      .reopen = c->epoch != c->decoding};
    c->decoding = c->epoch;
    c->busy = true;
    return true;
}

void o2n_vd_done(O2nVdCore *c, const O2nVdJob *job, uint16_t pic, uint16_t w, uint16_t h,
                 O2nVdOutcome *out)
{
    const bool wanted = o2n_vd_wants_more(c);
    begin(out);
    c->busy = false;
    if (job->epoch != c->epoch) {
        discard(out, pic); /* a reset came since */
    } else {
        if (pic == O2N_VD_NO_PIC)
            c->end_waits |= job->packet.eos;
        else if (c->nheld == O2N_VD_PICS)
            discard(out, pic);
        else
            c->held[c->nheld++] = (O2nVdPicture){
                .pic = pic, .w = w, .h = h, .eos = job->packet.eos, .ts = job->packet.ts};
        transfer(c, out);
    }
    out->ev = event_after(c, wanted);
}

/* --- starting over ------------------------------------------------------------------- */

void o2n_vd_init(O2nVdCore *c)
{
    memset(c, 0, sizeof *c);
    for (O2nVdBuf *b = c->buf; b < c->buf + O2N_VD_BUFS; b++)
        b->show.pic = O2N_VD_NO_PIC;
}

void o2n_vd_reset(O2nVdCore *c, O2nVdOutcome *out)
{
    begin(out);
    for (uint32_t k = 0; k < c->nheld; k++)
        discard(out, c->held[k].pic);
    c->packets.count = c->nheld = 0;
    c->end_waits = false;
    c->epoch++; /* what the decoder has now is dropped when it comes back */
    out->ev = O2N_VD_EV_SIGNAL;
}

void o2n_vd_close(O2nVdCore *c, O2nVdOutcome *out)
{
    o2n_vd_reset(c, out);
    for (uint32_t i = 0; i < O2N_VD_BUFS; i++)
        discard(out, c->buf[i].show.pic);
    o2n_vd_init(c);
    out->ev = O2N_VD_EV_KEEP;
}
