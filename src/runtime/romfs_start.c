/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <switch.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "o2n/diagfile.h"
#include "o2n/gate.h"
#include "o2n/log.h"
#include "o2n/readplan.h"
#include "o2n/romfs_io.h"
#include "o2n/romfs_start.h"
#include "o2n/spin.h"
#include "o2n/util.h"

/* What is read ahead waits in a ring, oldest first. When the ring is full, a
   piece goes if the game has read all it reads of it, or is BEHIND further
   on. Distances are bytes of the list: its pieces are of 1 KiB as well as
   1 MiB, and thousands of the small ones pass in a second. */
#define RING_BYTES (24u << 20)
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

typedef struct {
    uint64_t from;   /* bytes of the list before it */
    uint32_t at;     /* in the ring */
    uint32_t served; /* bytes */
    uint16_t refs;   /* copies going on */
    uint8_t state;
} Live;

static struct {
    bool on;      /* reads are served */
    bool noting;  /* reads are noted */
    bool stop;    /* for the thread */
    O2nReadPlan notes;
    O2nReadPlanHeader head;
    O2nReadPiece *piece; /* the last start's */
    uint16_t *order;
    Live *live;
    uint8_t *ring;
    uint32_t next, oldest, furthest; /* the piece to read; the oldest kept; the game's latest */
    uint32_t write;                  /* the ring's place for the next piece */
    Thread thread;
    char path[96];
    uint64_t key;
    uint64_t hits, hit_bytes, misses, waits, read_bytes, wasted, skipped;
} g;

static O2nSpin g_lock = O2N_SPIN_INIT; /* the notes, live, next, oldest, furthest */

static void nap(void)
{
    svcSleepThread(NAP_NS);
}

/* Under the lock: whether piece i's bytes can go. */
static bool spent(uint32_t i)
{
    const Live *l = &g.live[i];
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
        *at = len <= RING_BYTES - g.write ? g.write : 0;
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
        g.wasted += g.live[g.oldest].served ? 0 : g.piece[g.oldest].len;
        g.live[g.oldest].state = P_GONE;
    }
    return true;
}

static void reader_main(void *arg)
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
            for (; g.next < g.head.count && g.live[g.next].from < goal; g.next++) {
                g.live[g.next].state = P_GONE;
                g.skipped++;
            }
        }
        while (g.next < g.head.count && g.live[g.next].state != P_TODO) {
            g.next++;
        }
        if (g.next == g.head.count) {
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
        g.read_bytes += g.piece[i].len;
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
        int i = o2n_readplan_find(g.piece, g.head.count, g.order, g.oldest, off, size);
        const uint32_t now = g.next > g.furthest && g.next < g.head.count ? g.next : g.furthest;
        if (i >= 0 && g.live[i].from > g.live[now].from + WINDOW) {
            i = -1;
        }
        Live *l = i < 0 ? NULL : &g.live[i];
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
            g.hits += can;
            g.hit_bytes += can ? size : 0;
            g.misses += !can;
            g.waits += waited;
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
            g.misses++;
            o2n_spin_unlock(&g_lock);
            return false;
        }
        o2n_spin_unlock(&g_lock);
        waited = true;
        nap();
    }
}

static void drop(void)
{
    free(g.piece);
    free(g.order);
    free(g.live);
    free(g.ring);
    g.piece = NULL;
    g.order = NULL;
    g.live = NULL;
    g.ring = NULL;
}

/* The last start's list; false: none that fits. */
static bool load(uint64_t image_size)
{
    FILE *f = fopen(g.path, "rb");
    if (!f) {
        return false;
    }
    setvbuf(f, NULL, _IONBF, 0);
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    bool ok = size > (long)sizeof(g.head) &&
              size <= (long)(sizeof(g.head) + O2N_READPLAN_MAX * sizeof(O2nReadPiece)) &&
              fread(&g.head, sizeof(g.head), 1, f) == 1;
    if (ok) {
        g.piece = malloc((size_t)size - sizeof(g.head));
        ok = g.piece && fread(g.piece, (size_t)size - sizeof(g.head), 1, f) == 1 &&
             o2n_readplan_ok(&g.head, g.piece, (size_t)size, g.key, image_size);
    }
    fclose(f);
    return ok;
}

void o2n_start_reads_begin(const char *dir, uint64_t image_size, uint64_t key)
{
    if (snprintf(g.path, sizeof(g.path), "%s/%s", dir, O2N_START_READS_NAME) >=
        (int)sizeof(g.path)) {
        return;
    }
    g.key = key;
    if (!load(image_size)) {
        drop();
        g.head = (O2nReadPlanHeader){0};
        g.notes.piece = malloc(O2N_READPLAN_MAX * sizeof(O2nReadPiece));
        __atomic_store_n(&g.noting, g.notes.piece != NULL, __ATOMIC_RELEASE);
        O2N_INFO("start reads: no list for these game files yet; this start writes %s",
                 O2N_START_READS_NAME);
        return;
    }
    g.order = malloc(g.head.count * sizeof(*g.order));
    g.live = calloc(g.head.count, sizeof(*g.live));
    g.ring = malloc(RING_BYTES);
    if (!g.order || !g.live || !g.ring) {
        O2N_ERR("start reads: no memory; the game reads by itself");
        drop();
        return;
    }
    o2n_readplan_sort(g.piece, g.head.count, g.order);
    for (uint32_t i = 1; i < g.head.count; i++) {
        g.live[i].from = g.live[i - 1].from + g.piece[i - 1].len;
    }
    /* Above the game's threads: it waits for the card nearly all the time. */
    Result rc = threadCreate(&g.thread, reader_main, NULL, NULL, 0x4000, 0x1B, -2);
    if (R_SUCCEEDED(rc)) {
        svcSetThreadCoreMask(g.thread.handle, -3, 0x7);
        rc = threadStart(&g.thread);
        if (R_FAILED(rc)) {
            threadClose(&g.thread);
        }
    }
    if (R_FAILED(rc)) {
        O2N_ERR("start reads: thread: 0x%x; the game reads by itself", rc);
        drop();
        return;
    }
    o2n_gate_note_own_thread("start reads", g.thread.handle);
    __atomic_store_n(&g.on, true, __ATOMIC_RELEASE);
    O2N_INFO("start reads: %u pieces are read ahead, %u MiB at a time", g.head.count,
             RING_BYTES >> 20);
}

/* This is the graphics service's thread, above the game's as the reader is. */
static void stop_flag(bool *flag)
{
    while (!o2n_spin_trylock(&g_lock)) {
        nap();
    }
    *flag = false;
    o2n_spin_unlock(&g_lock);
}

static void saved(O2nDiagFile *d, bool ok)
{
    (void)d;
    free(g.notes.piece);
    g.notes.piece = NULL;
    O2N_INFO("start reads: %u pieces %s %s", g.head.count, ok ? "are in" : "could not be written to",
             O2N_START_READS_NAME);
}

void o2n_start_reads_end(bool whole)
{
    static O2nDiagFile file;
    static O2nDiagSeg seg[2];
    if (__atomic_load_n(&g.noting, __ATOMIC_ACQUIRE)) {
        stop_flag(&g.noting);
        if (!whole) {
            free(g.notes.piece);
            g.notes.piece = NULL;
            O2N_INFO("start reads: the start was cut short; the list is not written");
            return;
        }
        uint64_t reads, bytes;
        o2n_romfs_io_stats(&reads, &bytes);
        memcpy(g.head.magic, "PKR1", 4);
        g.head.count = g.notes.count;
        g.head.key = g.key;
        g.head.bytes = bytes;
        seg[0] = (O2nDiagSeg){&g.head, sizeof(g.head)};
        seg[1] = (O2nDiagSeg){g.notes.piece, g.notes.count * sizeof(O2nReadPiece)};
        memcpy(file.path, g.path, sizeof(file.path));
        file.size = seg[0].size + seg[1].size;
        file.segs = seg;
        file.nsegs = 2;
        file.done = saved;
        if (!g.notes.count || !o2n_diagfile_post(&file)) {
            O2N_ERR("start reads: the list is not written");
        }
        return;
    }
    if (!__atomic_load_n(&g.on, __ATOMIC_ACQUIRE)) {
        return;
    }
    stop_flag(&g.on);
    __atomic_store_n(&g.stop, true, __ATOMIC_RELEASE);
    threadWaitForExit(&g.thread);
    threadClose(&g.thread);
    for (uint32_t i = 0; i < g.head.count;) {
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
    O2N_INFO("start reads: %lu reads (%lu MiB) served from memory, %lu not, %lu waited; %lu MiB "
             "read ahead, %lu MiB of them for nothing; %lu pieces skipped",
             (unsigned long)g.hits, (unsigned long)(g.hit_bytes >> 20), (unsigned long)g.misses,
             (unsigned long)g.waits, (unsigned long)(g.read_bytes >> 20),
             (unsigned long)(g.wasted >> 20), (unsigned long)g.skipped);
    drop();
}

uint64_t o2n_start_reads_total(void)
{
    return g.head.bytes;
}
