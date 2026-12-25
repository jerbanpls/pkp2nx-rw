/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* RAM compression for the lazy heap: chunks that lie idle are packed into a
   store and their memory is returned; a touch brings them back. Which chunks,
   and when, is for reclaim.c to say. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* ---- set-up ---- */

typedef enum {
    O2N_ZRAM_OFF,
    O2N_ZRAM_ON,
    O2N_ZRAM_BACKOFF, /* on, and a chunk that comes back again and again stays out for longer */
} O2nZramMode;

/* Once, when lazy memory is up; backoff: wanted, but it runs without if need be. */
O2nZramMode o2n_zram_start(bool backoff);
O2nZramMode o2n_zram_mode(void);
void o2n_zram_self_test(void); /* at boot; if it fails, compression is off */

/* ---- choosing chunks ---- */

/* A chunk that was chosen, and its packed copy in the store (0: it has none).
   Whoever takes the copy leaves 0 here, so no copy is used or freed twice. */
typedef struct {
    uint64_t addr;
    uint32_t copy;
} O2nZramPick;

/* Whether the chunk at addr is all there and was not left alone for a while. */
bool o2n_zram_may_pick(uint64_t addr);

/* How badly memory is needed. */
typedef enum { O2N_ZRAM_CALM, O2N_ZRAM_SHORT, O2N_ZRAM_WAITED_FOR } O2nZramNeed;
/* After each search over the heap; few: it did not find all it could take. When
   enough time went by a new lap begins, and what was left alone may go again. */
void o2n_zram_searched(O2nZramNeed need, bool few);

/* Too many came back in a short time: nothing should be packed now that can wait. */
bool o2n_zram_on_hold(void);

/* ---- with the game paused to give back ---- */

void o2n_zram_pack(O2nZramPick *pick);     /* while it runs */
uint64_t o2n_zram_give(O2nZramPick *pick); /* paused; the bytes saved, 0: it stays */
void o2n_zram_drop_copy(O2nZramPick *pick);

/* ---- without a pause: only with a heap that is shown as an alias ---- */

/* On probation: hidden from the game, with their memory, to see who wants them back. */
void o2n_zram_probe(const O2nZramPick *picks, uint32_t n);
uint32_t o2n_zram_probing(void); /* how many are on it now */
/* Those longest on it, for min_age_ns at least; how many there were. */
uint32_t o2n_zram_cold(O2nZramPick *picks, uint32_t room, uint64_t min_age_ns);
/* Such a one is read (false: it is wanted back), what was read packed, and the
   chunk given up for its copy; without a copy the game gets it back. */
bool o2n_zram_read_cold(const O2nZramPick *pick);
void o2n_zram_pack_read(O2nZramPick *pick);
uint64_t o2n_zram_evict(O2nZramPick *pick);

/* All at once, for a thread that waits for memory; fresh: not from probation. */
uint64_t o2n_zram_squeeze(uint64_t addr, bool fresh); /* the bytes saved */
/* That may use memory set aside for it, which is made free again here. */
void o2n_zram_reserve_tidy(void);

/* ---- others ---- */

/* A touch of a chunk that is not there, by its number: 0 it is back, 1 another
   thread is at it, else why not. The exception entry calls this. */
uint32_t o2n_zram_fault(uint64_t idx);
void o2n_zram_back_totals(uint64_t *n, uint64_t *ns); /* chunks brought back, time it took */
bool o2n_zram_in_store(uint64_t addr, uint64_t size); /* whether a range touches the store */
void o2n_zram_log_status(bool final);
void o2n_zram_log_recent(uint64_t now); /* in a crash report: the last ones brought back */
