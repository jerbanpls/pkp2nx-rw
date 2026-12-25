/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Returning memory the game has mapped itself: 64 KiB chunks that hold only zeros (or what a hash says can be made again) are unmapped, and mapped again on a touch. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/commit.h"

/* the chunk, and limits of the kept list */
#define O2N_GB_SHIFT 16
#define O2N_GB_CHUNK (1ull << O2N_GB_SHIFT)
#define O2N_GB_KEEP_MAX 2048u         /* entries */
#define O2N_GB_KEEP_RUN (1ull << 20)  /* the most bytes in one entry */

/* one range watched; the fault handler reads the first members */
typedef struct {
    uint64_t base;                   /* start */
    uint64_t size;                   /* length */
    uint64_t *bits;                  /* chunks that are out */
    uint64_t out;                    /* bytes out now */
    uint64_t peak;                   /* most out */
    uint64_t given;                  /* bytes given in all */
    uint64_t taken;                  /* bytes taken back */
    uint64_t faults;                 /* touches of an out chunk */
    uint32_t own;                    /* the runtime's own range */
    uint32_t pad;
    uint64_t reclaimed;              /* by the background pass */
    uint64_t *dropped;               /* chunks of no more use */
    uint64_t drop_bytes;             /* their bytes */
    /* the system calls while the game runs (give, drop, back) and while it is
       paused (reclaim) */
    const O2nReclaimOps *running, *paused;
} O2nGiveback;

_Static_assert(offsetof(O2nGiveback, base) == 0x00 &&
               offsetof(O2nGiveback, size) == 0x08 &&
               offsetof(O2nGiveback, bits) == 0x10 &&
               offsetof(O2nGiveback, out) == 0x18 &&
               offsetof(O2nGiveback, taken) == 0x30 &&
               offsetof(O2nGiveback, faults) == 0x38 &&
               offsetof(O2nGiveback, own) == 0x40,
               "O2nGiveback assembly offsets");
_Static_assert(O2N_GB_SHIFT == 16, "O2N_GB_SHIFT");

/* a range given back that still had contents elsewhere */
typedef struct {
    uint64_t addr;
    uint64_t size;
    uint64_t hash;                   /* of what it held */
} O2nGbKept;

/* a number for the contents of a range; only ever compared with another of the same run */
typedef uint64_t (*O2nGbHashFn)(uint64_t addr, uint64_t size);

/* the list of them, for the memory of one range */
typedef struct {
    const O2nGiveback *of;           /* set before the first use, like hash and the bitmaps */
    O2nGbHashFn hash;
    O2nGbKept e[O2N_GB_KEEP_MAX];    /* oldest first */
    uint32_t n;                      /* entries */
    uint64_t bytes;
    uint64_t pushed;                 /* bytes that went off the full list */
    uint64_t *bits;                  /* bitmap: chunks that an entry has */
    uint64_t *reused;                /* bitmaps: written again, */
    uint64_t *lost;                  /* and not restored */
} O2nGbKeep;

/* the game's one range and its list (pool_memory.c) */
extern O2nGbKeep g_o2n_gb_keep;
extern O2nGiveback g_o2n_gb;

/* ---- the range ---- */
size_t o2n_gb_words(uint64_t size); /* 64-bit words in a bitmap for size bytes */
bool o2n_gb_init(O2nGiveback *g, uint64_t base, uint64_t size, uint64_t *bits,
                 const O2nReclaimOps *running, const O2nReclaimOps *paused);
bool o2n_gb_is_out(const O2nGiveback *g, uint64_t addr);
uint64_t o2n_gb_out(const O2nGiveback *g, uint64_t addr, uint64_t size); /* bytes */
/* give zero chunks, drop useless ones, map again */
uint64_t o2n_gb_give(O2nGiveback *g, uint64_t addr, uint64_t size);
uint64_t o2n_gb_drop(O2nGiveback *g, uint64_t addr, uint64_t size);
/* bytes dropped and still out, in every chunk that the range touches */
uint64_t o2n_gb_drop_check(const O2nGiveback *g, uint64_t addr, uint64_t size);
uint32_t o2n_gb_back(O2nGiveback *g, uint64_t addr, uint64_t size);
/* one chunk, if it is all zeros */
O2nReclaimResult o2n_gb_reclaim(O2nGiveback *g, uint64_t addr, uint64_t size);
/* someone else maps or unmaps there: no whole chunk of it counts as out; bytes that did */
uint64_t o2n_gb_forget(O2nGiveback *g, uint64_t addr, uint64_t size);
/* ---- kept ranges ---- */
uint64_t o2n_gb_hash(uint64_t addr, uint64_t size); /* the one for O2nGbKeep.hash */
uint64_t o2n_gb_keep(O2nGbKeep *k, uint64_t addr, uint64_t size);
void o2n_gb_keep_remove(O2nGbKeep *k, uint32_t i); /* entry i */
uint64_t o2n_gb_kept_check(const O2nGbKeep *k, uint64_t addr, uint64_t size);
/* memory made over by someone else */
uint64_t o2n_gb_keep_made_over(O2nGbKeep *k, uint64_t addr, uint64_t size, uint64_t *lost);
bool o2n_gb_kept_reused(const O2nGbKeep *k, uint64_t addr, uint64_t size);
bool o2n_gb_is_lost(const O2nGbKeep *k, uint64_t addr); /* cannot be restored */
void o2n_gb_keep_forget(O2nGbKeep *k, uint64_t addr, uint64_t size);
/* take one back after checking its hash; g: the range the list is for */
O2nReclaimResult o2n_gb_reclaim_kept(O2nGbKeep *k, O2nGiveback *g, const O2nGbKept *e);
/* ---- the graphics side of it ---- */
bool o2n_nvn_kept_trylock(void); /* the list, for a reclaim; false: in use */
void o2n_nvn_kept_unlock(uint64_t given); /* bytes of the kept data reclaimed meanwhile */
bool o2n_nvn_gb_ready(void); /* sets the range up at the first call */
void o2n_nvn_gb_forget(uint64_t addr, uint64_t size); /* the game maps or unmaps there itself */
