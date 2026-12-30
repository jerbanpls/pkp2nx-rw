/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#ifndef O2N_MODHOOK_H
#define O2N_MODHOOK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/colortable.h"
#include "o2n/rewrite.h"

#ifdef __cplusplus
extern "C" {
#endif

#define O2N_MOD_HOOK_MAX 160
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
    /* Raises this run's log to Normal (O2N_LOG_INFO) when it is lower,
       opening last.log if Log detail was Off; never lowers it and never
       changes settings.ini. `why` goes into the log. False when the log
       writer was busy: call again later. Not on game threads. */
    bool (*force_log)(const char *why);
    /* Changes `size` bytes of main's read-only data in the load image, before
       the game starts. False (nothing written) outside that data or when the
       bytes there are not `was`. */
    bool (*data)(uint32_t off, const void *was, const void *now, uint32_t size, const char *name);
    /* The colors of the 3D picture (o2n/colortable.h); NULL: the game's own. */
    void (*color_table)(const O2nColorTable *table);
} O2nModHost;

uint64_t o2n_boot_sdk_symbol(const char *name);
void o2n_mods_install(const O2nModHost *host);
void o2n_mods_background(void);
/* Defined weak (absent) in the runtime; a mod folder may define it. Called at
 * boot before the log opens (launcher thread, newlib is fine; the mod is not
 * installed yet, so no host calls): true when this run must log at Normal
 * whatever Log detail says (Pokopia: the Testing features switch in
 * mods.ini). game_dir is as O2nModHost.game_dir. */
bool o2n_mods_want_log(const char *game_dir);
/* Weak and early in the same way: whether the mod folder has anything for the
 * game's main module with this build ID. If not, o2n_mods_want_log does not
 * count: nobody could switch it off in the game. */
bool o2n_mods_fit(const uint8_t *main_build_id);
uint64_t o2n_mod_reserve_words(void);
const char *o2n_mod_unmovable(uint32_t insn);
bool o2n_mod_encode(uint64_t at_addr, uint32_t insn, uint64_t veneer_addr,
                    uint32_t index, uint64_t target,
                    uint32_t veneer[O2N_MOD_VENEER_WORDS], uint32_t *at_insn);
void o2n_mods_set_cloud(const char *host, uint16_t port);
int o2n_mods_boot(uint8_t *img, uint64_t text_size, uint64_t img_addr,
                  uint32_t ro_off, uint32_t ro_size,
                  const uint8_t *build_id, const char *game_dir,
                  O2nRewriteTarget *t);
void o2n_mods_start(void);
void o2n_mod_entry(void);
int o2n_mod_dispatch(uint32_t index, O2nModCtx *ctx);

#ifdef __cplusplus
}
#endif

#endif
