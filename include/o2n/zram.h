/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/commit.h"

#define O2N_ZRAM_STORE_SIZE (1024ULL << 20)

bool o2n_zram_start(void);
bool o2n_zram_on(void);
void o2n_zram_set_hot_backoff(bool on);
bool o2n_zram_hot_backoff(void);
void o2n_zram_back_totals(uint64_t *n, uint64_t *ns);
void o2n_zram_self_test(void);
uint32_t o2n_zram_fault(uint64_t idx);
bool o2n_zram_candidate(uint64_t idx);
uint32_t o2n_zram_prepare(uint64_t addr);
uint64_t o2n_zram_commit(uint64_t addr, uint32_t rec, const O2nReclaimOps *ops);
uint64_t o2n_zram_commit_live(uint64_t addr, uint32_t rec);
uint64_t o2n_zram_squeeze(uint64_t addr, bool fresh);
bool o2n_zram_in_store(uint64_t addr, uint64_t size);
void o2n_zram_reserve_tidy(void);
bool o2n_zram_probe(uint64_t addr);
uint32_t o2n_zram_cold(uint64_t *addrs, uint32_t max, uint64_t min_age_ns);
bool o2n_zram_copy_cold(uint64_t addr);
uint32_t o2n_zram_pack_copied(uint64_t addr);
uint64_t o2n_zram_evict(uint64_t addr, uint32_t rec);
uint32_t o2n_zram_probing(void);
bool o2n_zram_may_give(bool urgent);
void o2n_zram_forget(uint32_t rec);
void o2n_zram_lap(bool waiting);
void o2n_zram_log_status(bool final);
void o2n_zram_log_recent(uint64_t now);
