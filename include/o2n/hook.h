/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/nso.h"
#include "o2n/rewrite.h"

#define O2N_HOOK_VENEER_WORDS 6
#define O2N_HOOK_TABLE_MAX 128u
#define O2N_PROBE_VENEER_WORDS 12

typedef struct {
    const char *name;
    uint64_t target;
} O2nHookDef;

typedef struct {
    const char *name;
    uint16_t off;
    bool object;
    bool optional;
} O2nHookSym;

uint64_t o2n_hook_reserve_words(uint32_t n);
uint64_t o2n_hook_find(const uint8_t *img, uint64_t img_size,
                       const O2nNsoHeader *h, const char *name);
uint64_t o2n_hook_find_object(const uint8_t *img, uint64_t img_size,
                              const O2nNsoHeader *h, const char *name);
uint64_t o2n_hook_setter_global(const uint8_t *img, uint64_t img_size,
                                uint64_t mem_size, const O2nNsoHeader *h,
                                const char *name);
bool o2n_hook_encode(uint64_t entry_addr, uint64_t veneer_addr,
                     uint32_t index, uint64_t target,
                     uint32_t veneer[O2N_HOOK_VENEER_WORDS],
                     uint32_t *entry_insn);
bool o2n_hook_install_at(uint8_t *img, uint64_t text_size, uint64_t img_addr,
                         O2nRewriteTarget *t, uint64_t off, uint32_t index,
                         uint64_t target, char *err, size_t errsz);
uint64_t o2n_probe_reserve_words(uint32_t n);
const char *o2n_probe_unmovable(uint32_t insn);
bool o2n_probe_encode(uint64_t at_addr, uint32_t insn, uint64_t veneer_addr,
                      uint32_t index, uint64_t target,
                      uint32_t veneer[O2N_PROBE_VENEER_WORDS],
                      uint32_t *at_insn);
bool o2n_hook_install_probe_at(uint8_t *img, uint64_t text_size,
                               uint64_t img_addr, O2nRewriteTarget *t,
                               uint64_t off, uint32_t index, uint64_t target,
                               char *err, size_t errsz);
int o2n_hook_install(uint8_t *img, uint64_t img_size, const O2nNsoHeader *h,
                     uint64_t img_addr, O2nRewriteTarget *t,
                     const O2nHookDef *defs, uint32_t n, bool *installed,
                     char *err, size_t errsz);
