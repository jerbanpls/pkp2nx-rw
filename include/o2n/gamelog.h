/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "o2n/config.h"
#include "o2n/patch.h"
#include "o2n/peek.h"

#define O2N_GAME_LOG_LINES 2000u
#define O2N_GAME_LOG_PEEKED 6u
#define O2N_PROBE_SHOWN 4u
#define O2N_PROBE_VALUES 64u

void o2n_game_log_entry(void);
void o2n_game_log_frame(const char *fmt, const uint64_t *gp,
                        const uint64_t *cs, uint64_t lr, uint64_t sp);
void o2n_game_log_set_peeks(const O2nPeek *p, uint32_t n);
uint32_t o2n_probe_hits(uint32_t *out, uint32_t max);
void o2n_probe_name(uint32_t i, char *out, size_t size);
void o2n_probe_entry(void);
void o2n_probe_frame(uint32_t index, uint64_t *regs);
void o2n_probe_set(const O2nPatch *p, uint32_t n,
                   const O2nPeekCond *c, uint32_t nc);
void o2n_probe_set_values(const O2nPeek *v, uint32_t nv);
void o2n_probe_set_gate(uint32_t slot, uint32_t reg);
void o2n_probe_set_load(uint32_t slot, uint32_t reg);
void o2n_probe_set_steps(uint32_t slot, uint32_t reg);
uint32_t o2n_game_log_count(void);
