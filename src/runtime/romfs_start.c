/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "romfs_ring.h"

#include <switch.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "o2n/diagfile.h"
#include "o2n/gate.h"
#include "o2n/log.h"
#include "o2n/romfs_io.h"
#include "o2n/romfs_start.h"

static struct {
    O2nReadPlanHeader head;
    O2nRomfsRingMem mem; /* its list is the last start's */
    O2nReadPlan notes;   /* handed back by the ring, for the file */
    Thread thread;       /* the reader */
    char path[96];
    uint64_t key;
} g;

static void drop(void)
{
    free(g.mem.piece);
    free(g.mem.order);
    free(g.mem.live);
    free(g.mem.ring);
    g.mem = (O2nRomfsRingMem){0};
    romfs_ring_set(&g.mem);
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
        g.mem.piece = malloc((size_t)size - sizeof(g.head));
        ok = g.mem.piece && fread(g.mem.piece, (size_t)size - sizeof(g.head), 1, f) == 1 &&
             o2n_readplan_ok(&g.head, g.mem.piece, (size_t)size, g.key, image_size);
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
        romfs_ring_note(malloc(O2N_READPLAN_MAX * sizeof(O2nReadPiece)));
        O2N_INFO("start reads: no list for these game files yet; this start writes %s",
                 O2N_START_READS_NAME);
        return;
    }
    g.mem.count = g.head.count;
    g.mem.order = malloc(g.mem.count * sizeof(*g.mem.order));
    g.mem.live = calloc(g.mem.count, sizeof(*g.mem.live));
    g.mem.ring = malloc(ROMFS_RING_BYTES);
    if (!g.mem.order || !g.mem.live || !g.mem.ring) {
        O2N_ERR("start reads: no memory; the game reads by itself");
        drop();
        return;
    }
    romfs_ring_set(&g.mem);
    /* Above the game's threads: it waits for the card nearly all the time. */
    Result rc = threadCreate(&g.thread, romfs_ring_reader, NULL, NULL, 0x4000, 0x1B, -2);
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
    romfs_ring_on();
    O2N_INFO("start reads: %u pieces are read ahead, %u MiB at a time", g.head.count,
             ROMFS_RING_BYTES >> 20);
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
    if (romfs_ring_note_end(&g.notes)) {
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
    if (!romfs_ring_off()) {
        return;
    }
    threadWaitForExit(&g.thread);
    threadClose(&g.thread);
    const O2nRomfsRingCounts *n = romfs_ring_wait();
    O2N_INFO("start reads: %lu reads (%lu MiB) served from memory, %lu not, %lu waited; %lu MiB "
             "read ahead, %lu MiB of them for nothing; %lu pieces skipped",
             (unsigned long)n->hits, (unsigned long)(n->hit_bytes >> 20), (unsigned long)n->misses,
             (unsigned long)n->waits, (unsigned long)(n->read_bytes >> 20),
             (unsigned long)(n->wasted >> 20), (unsigned long)n->skipped);
    drop();
}

uint64_t o2n_start_reads_total(void)
{
    return g.head.bytes;
}
