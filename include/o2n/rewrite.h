/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Before the game's code runs, instructions this console lacks (and the system calls) are replaced: in place, or by a branch to a stub. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* results of o2n_rewrite_classify() below 0 */
#define O2N_SITE_NONE (-1)
#define O2N_SITE_UNSUPPORTED (-2)

/* kinds of instructions replaced */
typedef enum {
    O2N_SITE_RET_PAC = 0,
    O2N_SITE_NOP,
    O2N_SITE_RCPC,
    O2N_SITE_LSE,
    O2N_SITE_SVC,
    O2N_SITE_TICK,
    O2N_SITE_KINDS
} O2nSiteKind;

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

/* room for one stub */
typedef struct {
    uint32_t *out;                   /* writable */
    size_t cap;                      /* in words */
    uint64_t addr;                   /* where it will run */
    size_t used;                     /* by the stub; more than cap: it did not fit */
} O2nStubRoom;

/* ---- one instruction ---- */
int o2n_rewrite_classify(uint32_t insn, const O2nRewriteOptions *opt);
size_t o2n_rewrite_stub_words(uint32_t insn, const O2nRewriteOptions *opt);
/* Writes the stub of the instruction at site_addr. Returns the word that the site has to
   branch to, or below 0: no room, out of a branch's reach, or not a kind with a stub. */
long o2n_rewrite_emit(O2nStubRoom *room, uint32_t insn, uint64_t site_addr,
                      const O2nRewriteOptions *opt);
/* ---- a whole module ---- */
void o2n_rewrite_scan(const uint32_t *text, size_t words,
                      const O2nRewriteOptions *opt, O2nRewriteStats *st);
int o2n_rewrite_apply(O2nRewriteTarget *t, const O2nRewriteOptions *opt,
                      O2nRewriteStats *st, char *err, size_t errsz);
uint32_t o2n_rewrite_inplace(uint32_t insn);
/* for the log */
const char *o2n_site_kind_name(int kind);
