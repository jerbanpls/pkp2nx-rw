/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "romfs_ring.h"

#include <switch.h>

#include "o2n/gate.h"
#include "o2n/romfs_io.h"
#include "o2n/romfs_start.h"
#include "o2n/spin.h"
#include "o2n/util.h"

/* What is read ahead waits in the ring, oldest first. When the ring is full, a
   piece goes if the game has read all it reads of it, or is BEHIND further
   on. Distances are bytes of the list: its pieces are of 1 KiB as well as
   1 MiB, and thousands of the small ones pass in a second. */
#define BEHIND (10u << 20)
/* The game reads in nearly the same order each time, but not quite: once it is
   past the piece to read next, reading goes on LEAD ahead of it. */
#define LEAD (1u << 20)
/* Some data is read again much later. A piece this far past the reader is not
   where the game is now, and says nothing of how far it got. */
#define WINDOW (6u << 20)
#define NAP_NS 200000
#define WAIT_NAPS 100u /* a read waits this long for its piece at most: 20 ms */

enum { P_TODO, P_READING, P_READY, P_GONE };

static struct {
    bool on;     /* reads are served */
    bool noting; /* reads are noted */
    bool stop;   /* for the reader */
    O2nReadPlan notes;
    /* romfs_start.c's memory */
    O2nReadPiece *piece;
    uint32_t count;
    uint16_t *order;
    O2nRomfsRingLive *live;
    uint8_t *ring;
    uint32_t next, oldest, furthest; /* the piece to read; the oldest kept; the game's latest */
    uint32_t write;                  /* the ring's place for the next piece */
    O2nRomfsRingCounts counts;
} g;

static O2nSpin g_lock = O2N_SPIN_INIT; /* the notes, live, next, oldest, furthest */

static void nap(void)
{
    svcSleepThread(NAP_NS);
}

/* Under the lock: whether piece i's bytes can go. */
static bool spent(uint32_t i)
{
    const O2nRomfsRingLive *l = &g.live[i];
    if (l->state == P_READING || l->refs) {
        return false;
    }
    return l->state != P_READY || l->served >= g.piece[i].used || g.live[g.furthest].from > l->from + BEHIND;
}

/* Under the lock: whether len bytes fit behind the last piece, or at the
   ring's start, without touching the pieces kept. */
static bool fits(uint32_t len, uint32_t *at)
{
    while (g.oldest < g.next && g.live[g.oldest].state == P_GONE) {
        g.oldest++;
    }
    if (g.oldest == g.next) {
        *at = 0;
        return true;
    }
    const uint32_t tail = g.live[g.oldest].at;
    if (g.write > tail) {
        *at = len <= ROMFS_RING_BYTES - g.write ? g.write : 0;
        return *at || len < tail;
    }
    *at = g.write;
    return len < tail - g.write;
}

/* Under the lock: a place for len bytes; false while the ring is full. */
static bool place(uint32_t len, uint32_t *at)
{
    while (!fits(len, at)) {
        if (!spent(g.oldest)) {
            return false;
        }
        g.counts.wasted += g.live[g.oldest].served ? 0 : g.piece[g.oldest].len;
        g.live[g.oldest].state = P_GONE;
    }
    return true;
}

void romfs_ring_reader(void *arg)
{
    (void)arg;
    while (!__atomic_load_n(&g.stop, __ATOMIC_ACQUIRE)) {
        uint32_t i = 0, at = 0;
        bool got = false;
        /* Not o2n_spin_lock: this thread runs above the game's, and one of
           those that holds the lock would never get the core back. */
        if (!o2n_spin_trylock(&g_lock)) {
            nap();
            continue;
        }
        if (g.furthest > g.next) {
            /* The game overtook the reader: what lies behind it is not needed. */
            const uint64_t goal = g.live[g.furthest].from + LEAD;
            for (; g.next < g.count && g.live[g.next].from < goal; g.next++) {
                g.live[g.next].state = P_GONE;
                g.counts.skipped++;
            }
        }
        while (g.next < g.count && g.live[g.next].state != P_TODO) {
            g.next++;
        }
        if (g.next == g.count) {
            o2n_spin_unlock(&g_lock);
            break;
        }
        i = g.next;
        if (place(g.piece[i].len, &at)) {
            g.live[i].at = at;
            g.live[i].state = P_READING;
            g.write = at + g.piece[i].len;
            g.next++;
            got = true;
        }
        o2n_spin_unlock(&g_lock);
        if (!got) {
            nap();
            continue;
        }
        const bool ok =
            o2n_romfs_io_read_ahead(g.piece[i].off, (uintptr_t)g.ring + at, g.piece[i].len) == 0;
        g.counts.read_bytes += g.piece[i].len;
        __atomic_store_n(&g.live[i].state, ok ? P_READY : P_GONE, __ATOMIC_RELEASE);
    }
}

bool o2n_start_reads_serve(uint64_t off, uint64_t addr, uint64_t size)
{
    if (__atomic_load_n(&g.noting, __ATOMIC_ACQUIRE)) {
        o2n_spin_lock(&g_lock);
        if (g.noting) {
            o2n_readplan_add(&g.notes, off, size);
        }
        o2n_spin_unlock(&g_lock);
    }
    if (!__atomic_load_n(&g.on, __ATOMIC_ACQUIRE) || !size || size > O2N_READPLAN_PIECE) {
        return false;
    }
    bool waited = false;
    for (uint32_t naps = 0;; naps++) {
        o2n_spin_lock(&g_lock);
        if (!g.on) {
            o2n_spin_unlock(&g_lock);
            return false;
        }
        int i = o2n_readplan_find(g.piece, g.count, g.order, g.oldest, off, size);
        const uint32_t now = g.next > g.furthest && g.next < g.count ? g.next : g.furthest;
        if (i >= 0 && g.live[i].from > g.live[now].from + WINDOW) {
            i = -1;
        }
        O2nRomfsRingLive *l = i < 0 ? NULL : &g.live[i];
        const uint8_t state = l ? __atomic_load_n(&l->state, __ATOMIC_ACQUIRE) : P_GONE;
        if (state == P_READY) {
            l->refs++;
            if ((uint32_t)i > g.furthest) {
                g.furthest = (uint32_t)i;
            }
            o2n_spin_unlock(&g_lock);
            const bool can = o2n_gate_writable(addr, size);
            if (can) {
                o2n_memcpy((void *)(uintptr_t)addr, g.ring + l->at + (off - g.piece[i].off), size);
            }
            o2n_spin_lock(&g_lock);
            l->served += (uint32_t)size;
            l->refs--;
            g.counts.hits += can;
            g.counts.hit_bytes += can ? size : 0;
            g.counts.misses += !can;
            g.counts.waits += waited;
            o2n_spin_unlock(&g_lock);
            return can;
        }
        /* On its way, or next in line: worth a short wait. */
        const bool soon = state == P_READING || (state == P_TODO && (uint32_t)i <= g.next + 1);
        if (!soon || naps == WAIT_NAPS) {
            if (state == P_TODO) {
                l->state = P_GONE; /* the rest of it is the game's too */
            }
            if (l && (uint32_t)i > g.furthest) {
                g.furthest = (uint32_t)i;
            }
            g.counts.misses++;
            o2n_spin_unlock(&g_lock);
            return false;
        }
        o2n_spin_unlock(&g_lock);
        waited = true;
        nap();
    }
}

/* On the graphics service's thread, above the game's as the reader is. */
static void stop_flag(bool *flag)
{
    while (!o2n_spin_trylock(&g_lock)) {
        nap();
    }
    *flag = false;
    o2n_spin_unlock(&g_lock);
}

void romfs_ring_note(O2nReadPiece *piece)
{
    g.notes.piece = piece;
    __atomic_store_n(&g.noting, piece != NULL, __ATOMIC_RELEASE);
}

bool romfs_ring_note_end(O2nReadPlan *notes)
{
    if (!__atomic_load_n(&g.noting, __ATOMIC_ACQUIRE)) {
        return false;
    }
    stop_flag(&g.noting);
    *notes = g.notes;
    g.notes.piece = NULL;
    return true;
}

void romfs_ring_set(const O2nRomfsRingMem *mem)
{
    g.piece = mem->piece;
    g.count = mem->count;
    g.order = mem->order;
    g.live = mem->live;
    g.ring = mem->ring;
    o2n_readplan_sort(g.piece, g.count, g.order);
    for (uint32_t i = 1; i < g.count; i++) {
        g.live[i].from = g.live[i - 1].from + g.piece[i - 1].len;
    }
}

void romfs_ring_on(void)
{
    __atomic_store_n(&g.on, true, __ATOMIC_RELEASE);
}

bool romfs_ring_off(void)
{
    if (!__atomic_load_n(&g.on, __ATOMIC_ACQUIRE)) {
        return false;
    }
    stop_flag(&g.on);
    __atomic_store_n(&g.stop, true, __ATOMIC_RELEASE);
    return true;
}

const O2nRomfsRingCounts *romfs_ring_wait(void)
{
    for (uint32_t i = 0; i < g.count;) {
        bool busy = true;
        if (o2n_spin_trylock(&g_lock)) {
            busy = g.live[i].refs != 0;
            o2n_spin_unlock(&g_lock);
        }
        if (busy) {
            nap();
        } else {
            i++;
        }
    }
    return &g.counts;
}
