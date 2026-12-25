/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Listening in on game functions: its own log lines (game.ini game_log) and
   up to O2N_PROBE_MAX chosen instructions (game.ini probe). The entries are
   assembly (src/runtime/hook_asm.s) and hand over the saved registers. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "o2n/config.h"
#include "o2n/patch.h"
#include "o2n/peek.h"

/* ---- The game's log function ---- */

#define O2N_GAME_LOG_LINES  2000u /* messages that are logged; later ones only count */
#define O2N_GAME_LOG_PEEKED 16u   /* messages that come with their memory dumps */

/* The entry the hook jumps to, and what it calls. */
void o2n_game_log_entry(void);
void o2n_game_log_frame(const char *format, const uint64_t *arg_regs, const uint64_t *saved_regs,
                        uint64_t lr, uint64_t sp);
void o2n_game_log_set_peeks(const O2nPeek *peeks, uint32_t n);

/* ---- Probes ---- */

#define O2N_PROBE_SHOWN  16u /* hits of each probe that are logged with the registers */
#define O2N_PROBE_VALUES 64u /* different values of each that are logged */

/* What hook_asm.s has for a probe: the entry that the hooks jump to, and what it calls.
   The function may change regs, which the game goes on with. */
void o2n_probe_entry(void);
void o2n_probe_frame(uint32_t slot, uint64_t *regs);

/* What to watch: the places, the condition for a hit, the values to show. */
void o2n_probe_set(const O2nPatch *places, uint32_t n, const O2nPeekCond *conds, uint32_t nconds);
void o2n_probe_set_values(const O2nPeek *values, uint32_t n);

/* A slot with a job: when the game comes by there, the runtime looks at one of
   its registers and may change it (o2n/config.h). Slot O2N_PROBE_SLOTS: none has it. */
typedef enum {
    O2N_PROBE_GATE,  /* the present gate */
    O2N_PROBE_LOAD,  /* the scene's GPU time */
    O2N_PROBE_STEPS, /* the frame steps */
    O2N_PROBE_JOBS
} O2nProbeJob;

void o2n_probe_set_job(O2nProbeJob job, uint32_t slot, uint32_t reg);

/* For the reports: hits so far of each probe, and the name of one. */
uint32_t o2n_probe_hits(uint32_t *out, uint32_t max); /* returns how many it wrote */
void o2n_probe_name(uint32_t slot, char *out, size_t size);
