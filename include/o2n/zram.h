/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* RAM compression for the lazy heap: chunks that lie idle are packed into a store and their memory is returned; a touch brings them back. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/commit.h"

/* size of the address range kept for the store */
#define O2N_ZRAM_STORE_SIZE (1024ULL << 20)

/* ---- on and off ---- */
bool o2n_zram_start(void);
bool o2n_zram_on(void);
/* leave chunks alone that come back soon */
void o2n_zram_set_hot_backoff(bool on);
bool o2n_zram_hot_backoff(void);
void o2n_zram_back_totals(uint64_t *n, uint64_t *ns); /* chunks brought back */
void o2n_zram_self_test(void);       /* at start */
/* ---- bringing back ---- */
uint32_t o2n_zram_fault(uint64_t idx);
/* ---- packing ---- */
bool o2n_zram_candidate(uint64_t idx);
/* prepare returns a record, commit gives the memory up */
uint32_t o2n_zram_prepare(uint64_t addr);
uint64_t o2n_zram_commit(uint64_t addr, uint32_t rec, const O2nReclaimOps *ops);
uint64_t o2n_zram_commit_live(uint64_t addr, uint32_t rec);
uint64_t o2n_zram_squeeze(uint64_t addr, bool fresh); /* both at once */
bool o2n_zram_in_store(uint64_t addr, uint64_t size); /* part of the store? */
void o2n_zram_reserve_tidy(void);    /* spare memory */
/* probation: unmapped first, packed only if not touched */
bool o2n_zram_probe(uint64_t addr);
/* idle for long enough */
uint32_t o2n_zram_cold(uint64_t *addrs, uint32_t max, uint64_t min_age_ns);
/* copy now, pack later */
bool o2n_zram_copy_cold(uint64_t addr);
uint32_t o2n_zram_pack_copied(uint64_t addr);
uint64_t o2n_zram_evict(uint64_t addr, uint32_t rec); /* give up a record */
uint32_t o2n_zram_probing(void);     /* on probation now */
/* ---- pacing and reports ---- */
bool o2n_zram_may_give(bool urgent);
/* the chunk of a record was dropped */
void o2n_zram_forget(uint32_t rec);
/* one round of the background thread */
void o2n_zram_lap(bool waiting);
void o2n_zram_log_status(bool final); /* counts */
void o2n_zram_log_recent(uint64_t now);
