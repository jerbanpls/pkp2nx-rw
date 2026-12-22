/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/hook.h"
#include "o2n/nso.h"
#include "o2n/patch.h"
#include "o2n/rewrite.h"

#define O2N_RO_RC(d) (((uint32_t)(d) << 9) | 22u)
#define O2N_RO_RC_OUT_OF_ADDRESS_SPACE O2N_RO_RC(2)
#define O2N_RO_RC_ALREADY_LOADED O2N_RO_RC(3)
#define O2N_RO_RC_INVALID_NRO O2N_RO_RC(4)
#define O2N_RO_RC_INVALID_NRR O2N_RO_RC(6)
#define O2N_RO_RC_TOO_MANY_NRO O2N_RO_RC(7)
#define O2N_RO_RC_TOO_MANY_NRR O2N_RO_RC(8)
#define O2N_RO_RC_INTERNAL O2N_RO_RC(1023)
#define O2N_RO_RC_INVALID_ADDRESS O2N_RO_RC(1025)
#define O2N_RO_RC_INVALID_SIZE O2N_RO_RC(1026)
#define O2N_RO_RC_NOT_LOADED O2N_RO_RC(1028)
#define O2N_RO_RC_NOT_REGISTERED O2N_RO_RC(1029)

#define O2N_RO_MAX_NRR 64
#define O2N_RO_MAX_NRO 64
#define O2N_RO_MAX_IDS 32
#define O2N_RO_PAGE 0x1000ull
#define O2N_RO_BRANCH_REACH (128ull << 20)
#define O2N_RO_MAP_TRIES 4

typedef struct {
    O2nNsoHeader hdr;
    uint64_t image_size;
} O2nNro;

typedef struct {
    void *ctx;
    uint32_t (*commit)(void *ctx, uint64_t addr, uint64_t size);
    void (*hold)(void *ctx, uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size);
    bool (*plain)(void *ctx, uint64_t addr, uint64_t size);
    bool (*readable)(void *ctx, uint64_t addr, uint64_t size);
    void (*sha256)(void *ctx, const void *data, uint64_t size, uint8_t out[32]);
    void *(*alloc)(void *ctx, uint64_t size);
    void (*release)(void *ctx, void *p);
    void (*lock)(void *ctx, bool on);
    uint64_t (*find)(void *ctx, uint64_t size);
    uint32_t (*map)(void *ctx, uint64_t dst, uint64_t src, uint64_t size);
    uint32_t (*unmap)(void *ctx, uint64_t dst, uint64_t src, uint64_t size);
    uint32_t (*protect)(void *ctx, uint64_t addr, uint64_t size, uint32_t perm);
    void (*save)(void *ctx, const void *img, uint64_t size,
                 const uint8_t build_id[32], const char *name);
} O2nRoOps;

typedef struct {
    uint64_t addr;
    uint64_t size;
} O2nRoNrr;

typedef struct {
    uint64_t base;
    uint64_t start;
    uint64_t nro_src;
    uint64_t nro_size;
    uint64_t bss_src;
    uint64_t bss_size;
    void *patch_mem;
    uint64_t patch_size;
    uint64_t text_size;
    uint64_t ro_size;
    uint8_t build_id[32];
    char name[12];
} O2nRoModule;

typedef struct {
    O2nRoNrr nrr[O2N_RO_MAX_NRR];
    O2nRoModule mod[O2N_RO_MAX_NRO];
    uint8_t ids[O2N_RO_MAX_IDS][32];
    uint32_t nids;
    O2nRewriteOptions opt;
    const O2nHookDef *hooks;
    uint32_t hook_count;
    const O2nPatch *patches;
    uint32_t patch_count;
    O2nPatchTextFn text;
    void *text_ctx;
    const O2nPatch *game_log;
    const O2nPatch *probe;
    uint32_t game_log_count;
    uint32_t probe_count;
    uint64_t game_log_target;
    uint64_t probe_target;
} O2nRo;

typedef struct {
    O2nRewriteStats st;
    uint64_t patch_used;
    int hooks;
    int patches;
    int entries;
    uint32_t map_retries;
    int slot;
} O2nRoLoadInfo;

int o2n_nro_parse(const uint8_t *img, uint64_t nro_size, uint64_t bss_size,
                  O2nNro *out, char *err, size_t errsz);
int o2n_nrr_parse(const uint8_t *nrr, uint64_t size,
                  uint32_t *table, uint32_t *count, char *err, size_t errsz);
uint32_t o2n_ro_register(O2nRo *ro, const O2nRoOps *ops, uint64_t addr,
                         uint64_t size, char *err, size_t errsz);
uint32_t o2n_ro_unregister(O2nRo *ro, uint64_t addr);
uint32_t o2n_ro_map(O2nRo *ro, const O2nRoOps *ops,
                    uint64_t nro_addr, uint64_t nro_size,
                    uint64_t bss_addr, uint64_t bss_size,
                    uint64_t *out, O2nRoLoadInfo *info, char *err, size_t errsz);
uint32_t o2n_ro_unmap(O2nRo *ro, const O2nRoOps *ops, uint64_t base,
                      int *slot, char *err, size_t errsz);
void o2n_ro_setup(const O2nRewriteOptions *opt);
void o2n_ro_set_patches(const O2nPatch *patches, uint32_t count,
                        O2nPatchTextFn text, void *ctx);
void o2n_ro_set_entries(const O2nPatch *game_log, uint32_t game_log_count,
                        const O2nPatch *probe, uint32_t probe_count);
