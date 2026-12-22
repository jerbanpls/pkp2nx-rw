/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/diagfile.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "o2n/log.h"

#define DIAG_QUEUE_CAP 8u

static O2nDiagFile *g_queue[DIAG_QUEUE_CAP];
static atomic_uint g_head;
static atomic_uint g_tail;
static uint8_t g_buf[O2N_DIAGFILE_STEP];

static void finish_entry(O2nDiagFile *d, bool finished)
{
    bool close_ok = true;
    if (d->f) {
        close_ok = (fclose((FILE *)d->f) == 0);
        d->f     = NULL;
    }
    bool ok           = d->ok && finished && close_ok && (d->at == d->size);
    const char *slash = strrchr(d->path, '/');
    const char *base  = slash ? slash + 1 : d->path;
    const char *sfx   = ok ? "" : (finished ? " (failed)" : " (not finished at the stop)");
    uint64_t now      = armGetSystemTick();

    O2N_INFO("diagnostic file %s: %lu of %lu KiB written in %u writes, %lu ms writing, %lu ms "
             "after it was handed over%s",
             base, (unsigned long)(d->at >> 10), (unsigned long)(d->size >> 10), d->writes,
             (unsigned long)(armTicksToNs(d->t_write) / 1000000ULL),
             (unsigned long)(armTicksToNs(now - d->t_post) / 1000000ULL), sfx);

    if (d->done)
        d->done(d, ok);
    atomic_store_explicit(&d->state, 0u, memory_order_release);
    uint32_t h = atomic_load_explicit(&g_head, memory_order_relaxed);
    atomic_store_explicit(&g_head, h + 1u, memory_order_release);
}

static size_t copy_from_segs(O2nDiagFile *d, size_t max)
{
    size_t got = 0;
    while (got < max && d->seg < d->nsegs) {
        const O2nDiagSeg *s = &d->segs[d->seg];
        if (d->seg_at >= s->size) {
            ++d->seg;
            d->seg_at = 0;
            continue;
        }
        size_t take = (size_t)(s->size - d->seg_at);
        if (take > max - got)
            take = max - got;
        memcpy(g_buf + got, (const uint8_t *)s->p + d->seg_at, take);
        d->seg_at += take;
        got += take;
    }
    return got;
}

bool o2n_diagfile_busy(const O2nDiagFile *d)
{
    return atomic_load_explicit(&d->state, memory_order_acquire) != 0u;
}

bool o2n_diagfile_post(O2nDiagFile *d)
{
    if (o2n_diagfile_busy(d))
        return false;
    uint32_t tail = atomic_load_explicit(&g_tail, memory_order_relaxed);
    uint32_t head = atomic_load_explicit(&g_head, memory_order_acquire);
    if ((uint32_t)(tail - head) >= DIAG_QUEUE_CAP)
        return false;

    d->writes = 0;
    d->seg    = 0;
    d->at     = 0;
    d->seg_at = 0;
    d->t_post = armGetSystemTick();
    d->t_open = 0;
    d->t_write = 0;
    d->ok     = true;
    d->f      = NULL;
    atomic_store_explicit(&d->state, 1u, memory_order_relaxed);
    g_queue[tail & (DIAG_QUEUE_CAP - 1u)] = d;
    atomic_store_explicit(&g_tail, tail + 1u, memory_order_release);
    return true;
}

/* Opens d's file. It is written in steps, which need no buffer of newlib's. */
static bool open_file(O2nDiagFile *d)
{
    d->f = fopen(d->path, "wb");
    if (!d->f)
        return false;
    (void)setvbuf(d->f, NULL, _IONBF, 0);
    d->t_open = armGetSystemTick();
    return true;
}

void o2n_diagfile_tick(void)
{
    uint32_t head = atomic_load_explicit(&g_head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&g_tail, memory_order_acquire);
    if (head == tail)
        return;

    O2nDiagFile *d = g_queue[head & (DIAG_QUEUE_CAP - 1u)];
    if (!d->f && !open_file(d)) {
        O2N_ERR("diagnostic file: cannot open %s", d->path);
        d->ok = false;
        finish_entry(d, true);
        return;
    }

    if (d->at < d->size) {
        size_t max = O2N_DIAGFILE_STEP;
        if (d->size - d->at < max)
            max = (size_t)(d->size - d->at);

        size_t n = 0;
        if (d->fill) {
            n = d->fill(d, d->at, g_buf, max);
            if (n > max)
                n = 0;
        } else if (d->segs) {
            n = copy_from_segs(d, max);
        }

        if (n > 0) {
            uint64_t t0 = armGetSystemTick();
            size_t wr   = fwrite(g_buf, 1, n, (FILE *)d->f);
            d->t_write += armGetSystemTick() - t0;
            ++d->writes;
            d->at += wr;
            if (wr != n)
                d->ok = false;
        } else {
            d->ok = false;
        }
    }

    if (!d->ok || d->at >= d->size)
        finish_entry(d, true);
}

void o2n_diagfile_finish(uint64_t budget_ns)
{
    uint64_t t0 = armGetSystemTick();
    while (armTicksToNs(armGetSystemTick() - t0) < budget_ns) {
        uint32_t head = atomic_load_explicit(&g_head, memory_order_relaxed);
        uint32_t tail = atomic_load_explicit(&g_tail, memory_order_acquire);
        if (head == tail)
            return;
        o2n_diagfile_tick();
    }

    uint32_t head = atomic_load_explicit(&g_head, memory_order_relaxed);
    uint32_t tail = atomic_load_explicit(&g_tail, memory_order_acquire);
    if (head != tail)
        finish_entry(g_queue[head & (DIAG_QUEUE_CAP - 1u)], false);
}
