/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_SITE_NONE (-1)
#define O2N_SITE_UNSUPPORTED (-2)

typedef enum {
    O2N_SITE_RET_PAC = 0,
    O2N_SITE_NOP,
    O2N_SITE_RCPC,
    O2N_SITE_LSE,
    O2N_SITE_SVC,
    O2N_SITE_TICK,
    O2N_SITE_KINDS
} O2nSiteKind;

typedef struct {
    bool scale_ticks;
    uint64_t gate_entry;
} O2nRewriteOptions;

typedef struct {
    uint32_t sites[O2N_SITE_KINDS];
    uint32_t unsupported;
    uint32_t first_unsupported_off;
    uint32_t first_unsupported_insn;
    uint64_t patch_words;
    uint8_t svc_seen[0x100 / 8];
} O2nRewriteStats;

typedef struct {
    uint32_t *text;
    size_t text_words;
    uint64_t text_addr;
    uint32_t *patch;
    size_t patch_cap;
    size_t patch_used;
    uint64_t patch_addr;
} O2nRewriteTarget;

int o2n_rewrite_classify(uint32_t insn, const O2nRewriteOptions *opt);
size_t o2n_rewrite_stub_words(uint32_t insn, const O2nRewriteOptions *opt);
void o2n_rewrite_scan(const uint32_t *text, size_t words,
                      const O2nRewriteOptions *opt, O2nRewriteStats *st);
int o2n_rewrite_apply(O2nRewriteTarget *t, const O2nRewriteOptions *opt,
                      O2nRewriteStats *st, char *err, size_t errsz);
long o2n_rewrite_emit(uint32_t insn, uint64_t site_addr, uint64_t stub_addr,
                      const O2nRewriteOptions *opt,
                      uint32_t *out, size_t cap, size_t *used);
uint32_t o2n_rewrite_inplace(uint32_t insn);
const char *o2n_site_kind_name(int kind);
