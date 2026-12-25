/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Before the game's code runs, instructions this console lacks (and the system calls) are replaced: in place, or by a branch to a stub. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* kinds of instructions replaced */
enum {
    O2N_SITE_RET_PAC = 0,
    O2N_SITE_NOP,
    O2N_SITE_RCPC,
    O2N_SITE_LSE,
    O2N_SITE_SVC,
    O2N_SITE_TICK,
    O2N_SITE_KINDS
};

/* what to replace beyond the fixed set */
typedef struct {
    bool scale_ticks;
    uint64_t gate_entry;
} O2nRewriteOptions;

/* counts for the log */
typedef struct {
    uint32_t sites[O2N_SITE_KINDS];  /* found, by kind */
    uint32_t unsupported;            /* no replacement */
    uint32_t first_unsupported_off;  /* the first of those */
    uint32_t first_unsupported_insn;
    uint64_t patch_words;            /* stub space needed */
    uint8_t svc_seen[0x100 / 8];
} O2nRewriteStats;

/* the code worked on and where the stubs go */
typedef struct {
    uint32_t *text;                  /* code, writable */
    size_t text_words;
    uint64_t text_addr;              /* where it will run */
    uint32_t *patch;                 /* stubs, writable */
    size_t patch_cap;                /* in words */
    size_t patch_used;
    uint64_t patch_addr;             /* where they will run */
} O2nRewriteTarget;

/* ---- a whole module ---- */
void o2n_rewrite_scan(const uint32_t *text, size_t words,
                      const O2nRewriteOptions *opt, O2nRewriteStats *st);
int o2n_rewrite_apply(O2nRewriteTarget *t, const O2nRewriteOptions *opt,
                      O2nRewriteStats *st, char *err, size_t errsz);
