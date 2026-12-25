/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/diagfile.h"

#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "o2n/log.h"

#define QUEUE_FILES 8u

/* Files on their way to the card. The sender moves tail, the writer all else. */
static struct {
    O2nDiagFile *file[QUEUE_FILES];
    atomic_uint head, tail; /* counts; a file's place is its count mod QUEUE_FILES */
    uint8_t piece[O2N_DIAGFILE_STEP];
} g_out;

/* For the writer: the file whose turn it is. NULL: none is waiting. */
static O2nDiagFile *front(void)
{
    const uint32_t head = atomic_load_explicit(&g_out.head, memory_order_relaxed);
    const uint32_t tail = atomic_load_explicit(&g_out.tail, memory_order_acquire);
    return head != tail ? g_out.file[head % QUEUE_FILES] : NULL;
}

typedef enum { ENDED, STOPPED } Ending; /* by itself, or by the end of the run */

/* Closes the front file, which is the sender's again after that. */
static void close_front(O2nDiagFile *d, Ending why)
{
    bool ok = d->ok && d->at == d->size && why == ENDED;
    if (d->f) {
        ok &= fclose((FILE *)d->f) == 0;
        d->f = NULL;
    }
    const char *const slash = strrchr(d->path, '/');
    const uint64_t now = armGetSystemTick();
    O2N_INFO("diagnostic file: %s: %lu of %lu KiB in %u writes, which took the card %lu ms; "
             "closed %lu ms after it was queued%s",
             slash ? slash + 1 : d->path, (unsigned long)(d->at >> 10),
             (unsigned long)(d->size >> 10), d->writes,
             (unsigned long)(armTicksToNs(d->t_write) / 1000000ULL),
             (unsigned long)(armTicksToNs(now - d->t_post) / 1000000ULL),
             ok ? "" : why == ENDED ? " (failed)" : " (not finished at the stop)");
    if (d->done) {
        d->done(d, ok);
    }
    atomic_store_explicit(&d->state, 0u, memory_order_release);
    const uint32_t head = atomic_load_explicit(&g_out.head, memory_order_relaxed);
    atomic_store_explicit(&g_out.head, head + 1u, memory_order_release);
}

/* The next bytes of a file made of segments, up to max; it remembers the place. */
static size_t gather(O2nDiagFile *d, uint8_t *to, size_t max)
{
    size_t got = 0;
    for (; got < max && d->seg < d->nsegs; d->seg++, d->seg_at = 0) {
        const O2nDiagSeg from = d->segs[d->seg];
        const uint64_t left = from.size - d->seg_at;
        const size_t part = left < max - got ? (size_t)left : max - got;
        memcpy(to + got, (const uint8_t *)from.p + d->seg_at, part);
        got += part;
        if (part < left) { /* the piece is full first */
            d->seg_at += part;
            break;
        }
    }
    return got;
}

bool o2n_diagfile_busy(const O2nDiagFile *d)
{
    return atomic_load_explicit(&d->state, memory_order_acquire) != 0u;
}

bool o2n_diagfile_post(O2nDiagFile *d)
{
    if (o2n_diagfile_busy(d)) {
        return false;
    }
    const uint32_t tail = atomic_load_explicit(&g_out.tail, memory_order_relaxed);
    const uint32_t head = atomic_load_explicit(&g_out.head, memory_order_acquire);
    if (tail - head >= QUEUE_FILES) {
        return false;
    }
    d->writes = d->seg = 0;
    d->at = d->seg_at = 0;
    d->t_post = armGetSystemTick();
    d->t_write = 0;
    d->ok = true;
    d->f = NULL;
    atomic_store_explicit(&d->state, 1u, memory_order_relaxed);
    g_out.file[tail % QUEUE_FILES] = d;
    atomic_store_explicit(&g_out.tail, tail + 1u, memory_order_release);
    return true;
}

/* Opens d's file. It is written in steps, which need no buffer of newlib's. */
static bool open_file(O2nDiagFile *d)
{
    d->f = fopen(d->path, "wb");
    if (!d->f) {
        O2N_ERR("diagnostic file: %s cannot be created: %s", d->path, strerror(errno));
        return false;
    }
    (void)setvbuf(d->f, NULL, _IONBF, 0);
    return true;
}

/* The next piece, made by the sender's function or from its memory, to the
   card. False: there was none, or it did not get there whole. */
static bool write_piece(O2nDiagFile *d)
{
    uint8_t *const piece = g_out.piece;
    const uint64_t left = d->size - d->at;
    const size_t max = left < sizeof(g_out.piece) ? (size_t)left : sizeof(g_out.piece);
    size_t made = 0;
    if (d->fill) {
        made = d->fill(d, d->at, piece, max);
    } else if (d->segs) {
        made = gather(d, piece, max);
    }
    if (made == 0 || made > max) {
        return false;
    }
    const uint64_t from = armGetSystemTick();
    const size_t written = fwrite(piece, 1, made, d->f);
    d->t_write += armGetSystemTick() - from;
    d->writes++;
    d->at += written;
    return written == made;
}

void o2n_diagfile_tick(void)
{
    O2nDiagFile *const d = front();
    if (!d) {
        return;
    }
    d->ok = d->f || open_file(d);
    if (d->ok && d->at < d->size) {
        d->ok = write_piece(d);
    }
    if (!d->ok || d->at >= d->size) {
        close_front(d, ENDED);
    }
}

void o2n_diagfile_finish(uint64_t budget_ns)
{
    const uint64_t from = armGetSystemTick();
    O2nDiagFile *d;
    do {
        const bool late = armTicksToNs(armGetSystemTick() - from) >= budget_ns;
        d = front();
        if (d && late) {
            close_front(d, STOPPED);
            return;
        }
        if (d) {
            o2n_diagfile_tick();
        }
    } while (d);
}
