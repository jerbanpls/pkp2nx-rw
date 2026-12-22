/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#ifndef O2N_MODHOOK_H
#define O2N_MODHOOK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/rewrite.h"

#ifdef __cplusplus
extern "C" {
#endif

#define O2N_MOD_HOOK_MAX 96
#define O2N_MOD_VENEER_WORDS 20

enum {
    O2N_MOD_CONTINUE = 0,
    O2N_MOD_RETURN = 1,
    O2N_MOD_SKIP = 2
};

typedef union O2nModV128 {
    uint64_t d[2];
    uint32_t w[4];
    float f[4];
    double df[2];
} O2nModV128;

typedef struct O2nModCtx {
    uint64_t x[32];
    uint64_t nzcv;
    uint64_t pad;
    O2nModV128 v[32];
} O2nModCtx;

typedef int (*O2nModHandler)(O2nModCtx *ctx, uint64_t addr, void *user);

typedef struct O2nModHost {
    uint64_t main_base;
    uint64_t main_text;
    const char *game_dir;
    const uint8_t *main_build_id;
    bool (*hook)(uint32_t off, uint32_t word, O2nModHandler fn, void *user, const char *name);
    void (*log)(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
    bool (*readable)(uint64_t addr, uint64_t size);
    uint64_t (*pad_buttons)(void);
    uint32_t (*main_word)(uint32_t off);
    int64_t (*clock_offset)(void);
    void (*set_clock_offset)(int64_t seconds);
    int64_t (*console_time)(void);
    uint64_t (*sdk_symbol)(const char *name);
    const char *cloud_host;
    uint16_t cloud_time_port;
    bool (*set_clock_rate)(uint32_t percent);
    uint32_t (*clock_rate)(void);
} O2nModHost;

uint64_t o2n_boot_sdk_symbol(const char *name);
void o2n_mods_install(const O2nModHost *host);
void o2n_mods_background(void);
uint64_t o2n_mod_reserve_words(void);
const char *o2n_mod_unmovable(uint32_t insn);
bool o2n_mod_encode(uint64_t at_addr, uint32_t insn, uint64_t veneer_addr,
                    uint32_t index, uint64_t target,
                    uint32_t veneer[O2N_MOD_VENEER_WORDS], uint32_t *at_insn);
void o2n_mods_set_cloud(const char *host, uint16_t port);
int o2n_mods_boot(uint8_t *img, uint64_t text_size, uint64_t img_addr,
                  const uint8_t *build_id, const char *game_dir,
                  O2nRewriteTarget *t);
void o2n_mods_start(void);
void o2n_mod_entry(void);
int o2n_mod_dispatch(uint32_t index, O2nModCtx *ctx);

#ifdef __cplusplus
}
#endif

#endif
