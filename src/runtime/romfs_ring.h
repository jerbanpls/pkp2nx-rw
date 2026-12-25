/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What romfs_start.c has read ahead, and the serving of the game's reads from
   it (o2n_start_reads_serve). That runs on the game's threads, which have no C
   library: files, memory and the reader's thread are romfs_start.c's. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/readplan.h"

#define ROMFS_RING_BYTES (24u << 20)

/* A piece of the list, as it comes and goes. All zero: still to be read. */
typedef struct {
    uint64_t from;   /* bytes of the list before it */
    uint32_t at;     /* in the ring */
    uint32_t served; /* bytes */
    uint16_t refs;   /* copies going on */
    uint8_t state;
} O2nRomfsRingLive;

/* The caller's memory, which stays until romfs_ring_wait has returned. */
typedef struct {
    O2nReadPiece *piece; /* count of them: the list */
    uint32_t count;
    uint16_t *order;        /* count of them */
    O2nRomfsRingLive *live; /* count of them, zeroed */
    uint8_t *ring;          /* ROMFS_RING_BYTES, as they are */
} O2nRomfsRingMem;

typedef struct {
    uint64_t hits, hit_bytes, misses, waits, read_bytes, wasted, skipped;
} O2nRomfsRingCounts;

/* The game's reads are noted into piece, which has O2N_READPLAN_MAX of them;
   NULL: they are not. */
void romfs_ring_note(O2nReadPiece *piece);
/* Ends that, and hands the notes back; false: none were being made. */
bool romfs_ring_note_end(O2nReadPlan *notes);

/* While nothing is read or served: the memory to use; all zero takes it away. */
void romfs_ring_set(const O2nRomfsRingMem *mem);
/* The reader's thread: reads the list's pieces, until the last or romfs_ring_off. */
void romfs_ring_reader(void *arg);
/* The game's reads are served from now on. */
void romfs_ring_on(void);
/* No more are, and the reader is told to end; false: none were served. */
bool romfs_ring_off(void);
/* After romfs_ring_off and the reader's end: returns once no copy is going on
   any more. The counts stay as they are from then on. */
const O2nRomfsRingCounts *romfs_ring_wait(void);
