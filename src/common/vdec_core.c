// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/vdec_core.h>
#include <string.h>

void o2n_vd_init(O2nVdCore *c)
{
    memset(c, 0, sizeof *c);
    for (unsigned i = 0; i < O2N_VD_BUFS; ++i)
        c->buf[i].pic = O2N_VD_NO_PIC;
}

int o2n_vd_pending(const O2nVdCore *c)
{
    return c->qcount + c->nheld + c->busy;
}

/* Both queues contain buffer indices. Compact in the existing circular
 * storage when a registration is superseded. Keep the other indices ordered. */
static void erase(uint32_t *queue, unsigned cap, unsigned head, uint32_t *count,
                  unsigned index)
{
    unsigned write = 0;
    for (unsigned read = 0; read < *count; ++read) {
        unsigned item = queue[(head + read) % cap];
        if (item != index)
            queue[(head + write++) % cap] = item;
    }
    *count = write;
}

static void detach(O2nVdCore *c, unsigned index)
{
    erase(c->fifo,O2N_VD_FIFO,c->fhead,&c->fcount,index);
    erase(c->pend,O2N_VD_BUFS,c->phead,&c->pcount,index);
}

static void discard(O2nVdDropped *d, unsigned pic)
{
    if (pic != O2N_VD_NO_PIC)
        d->pic[d->n++] = pic;
}

static void clear_picture(O2nVdBuf *b, O2nVdDropped *drop)
{
    discard(drop,b->pic);
    b->pic = O2N_VD_NO_PIC;
    b->filled = false;
    if (++b->gen == 0)
        b->gen = 1;
}

static bool enqueue(O2nVdCore *c, unsigned index)
{
    c->pend[(c->phead + c->pcount++) % O2N_VD_BUFS] = index;
    if (c->fcount == O2N_VD_FIFO)
        return false;
    c->fifo[(c->fhead + c->fcount++) % O2N_VD_FIFO] = index;
    return true;
}

static unsigned pop(uint32_t *queue, unsigned cap, uint32_t *head, uint32_t *count)
{
    unsigned result = queue[*head];
    *head = (*head + 1) % cap;
    --*count;
    return result;
}

static void fill(O2nVdCore *c, O2nVdHeld picture, O2nVdFilled *filled)
{
    unsigned index = pop(c->pend,O2N_VD_BUFS,&c->phead,&c->pcount);
    O2nVdBuf *b = &c->buf[index];
    b->pic = picture.pic;
    b->w = picture.w;
    b->h = picture.h;
    b->ts = picture.ts;
    b->eos = picture.eos;
    b->filled_gen = b->gen;
    b->filled = true;
    filled->idx[filled->n++] = index;
    c->pictures += picture.pic != O2N_VD_NO_PIC;
}

/* Hand waiting pictures to output buffers in order. EOS without a picture
 * is a separate marker and must follow the last waiting picture. */
static void transfer(O2nVdCore *c, O2nVdFilled *filled)
{
    while (c->pcount && c->nheld) {
        O2nVdHeld next = c->held[0];
        --c->nheld;
        for (unsigned j = 0; j < c->nheld; ++j)
            c->held[j] = c->held[j+1];
        fill(c,next,filled);
    }
    if (c->pcount && c->eos_pending) {
        fill(c,(O2nVdHeld){.pic=O2N_VD_NO_PIC,.eos=true},filled);
        c->eos_pending = false;
    }
}

static int event_after(const O2nVdCore *c, int before)
{
    if (o2n_vd_pending(c) >= O2N_VD_READY)
        return O2N_VD_EV_CLEAR;
    return before >= O2N_VD_READY ? O2N_VD_EV_SIGNAL : O2N_VD_EV_KEEP;
}

/* Takes a buffer out of both queues and empties it. NULL: there is no such one. */
static O2nVdBuf *renew(O2nVdCore *c, uint32_t index, O2nVdDropped *drop)
{
    if (index >= O2N_VD_BUFS)
        return NULL;
    detach(c, index);
    clear_picture(&c->buf[index], drop);
    return &c->buf[index];
}

/* An empty buffer waits for a picture, and may get one at once. */
static bool offer(O2nVdCore *c, uint32_t index, O2nVdFilled *filled, int *ev)
{
    const int before = o2n_vd_pending(c);
    const bool room = enqueue(c, index);
    transfer(c, filled);
    *ev = event_after(c, before);
    return room;
}

uint32_t o2n_vd_register(O2nVdCore *c, uint32_t i, uint32_t pool, uint32_t pidx, bool *fifo_full,
                         O2nVdFilled *filled, O2nVdDropped *drop, int *ev)
{
    O2nVdBuf *b = renew(c, i, drop);
    if (b == NULL)
        return O2N_VD_RC_BAD_ARG;
    *b = (O2nVdBuf){.reg = true, .gen = b->gen, .pic = O2N_VD_NO_PIC, .pool = pool, .pidx = pidx};
    *fifo_full = !offer(c, i, filled, ev);
    return 0;
}

uint32_t o2n_vd_unregister(O2nVdCore *c, uint32_t i, O2nVdDropped *drop)
{
    O2nVdBuf *b = renew(c, i, drop);
    if (b != NULL)
        b->reg = false;
    return b != NULL ? 0 : O2N_VD_RC_BAD_ARG;
}

int o2n_vd_reset(O2nVdCore *c, O2nVdDropped *drop)
{
    /* What the decoder is working on is of the old epoch and dropped when it comes back. */
    c->epoch++;
    c->reopen = true;

    /* Waiting packets and pictures are forgotten; the buffers stay registered. */
    for (unsigned i = 0; i != c->nheld; i++)
        discard(drop, c->held[i].pic);
    c->qcount = c->nheld = 0;
    c->eos_pending = false;
    return O2N_VD_EV_SIGNAL;
}

/* Whether the game should be told to send more. */
static bool wants_more(const O2nVdCore *c)
{
    return o2n_vd_pending(c) < O2N_VD_READY;
}

int o2n_vd_start(const O2nVdCore *c)
{
    if (wants_more(c))
        return O2N_VD_EV_SIGNAL;
    return O2N_VD_EV_KEEP;
}

uint32_t o2n_vd_submit(O2nVdCore *c, uint64_t size, int64_t ts, bool eos, uint32_t *slot,
                       int *ev)
{
    const bool taken = o2n_vd_pending(c) < O2N_VD_HOLD;
    if (taken) {
        *slot = (c->qhead + c->qcount++) % O2N_VD_HOLD;
        c->q[*slot] = (O2nVdPacket){.size = size, .ts = ts, .eos = eos};
    }
    c->submits += taken;
    c->refused += !taken;
    *ev = wants_more(c) ? O2N_VD_EV_SIGNAL : O2N_VD_EV_CLEAR;
    return taken ? 0 : O2N_VD_RC_BUSY;
}

uint32_t o2n_vd_acquire(O2nVdCore *c, uint32_t *idx, uint32_t *gen)
{
    if (!c->fcount)
        return O2N_VD_RC_NONE;
    *idx = pop(c->fifo,O2N_VD_FIFO,&c->fhead,&c->fcount);
    *gen = c->buf[*idx].gen;
    return 0;
}

uint32_t o2n_vd_release(O2nVdCore *c, uint32_t i, O2nVdFilled *filled, O2nVdDropped *drop,
                        int *ev)
{
    const bool known = i < O2N_VD_BUFS && c->buf[i].reg;
    if (known) {
        renew(c, i, drop);
        offer(c, i, filled, ev);
    }
    return known ? 0 : O2N_VD_RC_BAD_ARG;
}

uint32_t o2n_vd_props(const O2nVdCore *c, uint32_t i, uint16_t *w, uint16_t *h, int64_t *ts,
                      bool *eos)
{
    const O2nVdBuf *b = i < O2N_VD_BUFS ? &c->buf[i] : NULL;
    if (b != NULL && b->reg && b->filled) {
        *eos = b->eos;
        *ts = b->ts;
        *w = b->w;
        *h = b->h;
        return 0;
    }
    return b != NULL ? O2N_VD_RC_NONE : O2N_VD_RC_BAD_ARG;
}

bool o2n_vd_sync_reached(const O2nVdCore *c, uint32_t i, uint32_t gen)
{
    return i >= O2N_VD_BUFS || (c->buf[i].filled && c->buf[i].filled_gen >= gen);
}

bool o2n_vd_take(O2nVdCore *c, uint32_t *slot, O2nVdPacket *p, uint32_t *epoch, bool *reopen)
{
    /* One packet at a time, and only while a picture could still be kept. */
    if (c->busy || !c->qcount || c->nheld >= O2N_VD_PICS)
        return false;
    *slot = c->qhead;
    *p = c->q[c->qhead];
    c->qhead = (c->qhead + 1) % O2N_VD_HOLD;
    c->qcount--;

    /* The first packet after a reset asks for a new start of the decoder, once. */
    *reopen = c->reopen;
    *epoch = c->epoch;
    c->reopen = false;
    c->busy = true;
    return true;
}

int o2n_vd_done(O2nVdCore *c, uint32_t epoch, uint32_t pic, uint16_t w, uint16_t h, int64_t ts,
                bool eos, O2nVdFilled *filled, O2nVdDropped *drop)
{
    const int before = o2n_vd_pending(c);
    const bool stale = epoch != c->epoch; /* decoded before a reset */
    const bool shows = pic != O2N_VD_NO_PIC;
    c->busy = false;

    /* A picture nobody will see goes back to the decoder. */
    if (stale || (shows && c->nheld == O2N_VD_PICS))
        discard(drop, pic);
    else if (shows)
        c->held[c->nheld++] = (O2nVdHeld){.pic = pic, .w = w, .h = h, .ts = ts, .eos = eos};
    else if (eos)
        c->eos_pending = true;

    if (!stale)
        transfer(c, filled);
    return event_after(c, before);
}
