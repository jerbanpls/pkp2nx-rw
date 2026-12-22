/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#ifndef O2N_LSFG_STATUS_H
#define O2N_LSFG_STATUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/sdroot.h"

#ifdef __cplusplus
extern "C" {
#endif

#define O2N_LSFG_STATUS_FILE "lsfg-status.ini"
#define O2N_RUN_ID_FMT "Build %s attempt %s\n"
#define O2N_LSFG_CACHE_DIR o2n_sd_lsfg_cache_dir()

typedef enum o2n_lsfg_state {
    O2N_LSFG_STATE_OFF = 0,
    O2N_LSFG_STATE_ENABLED_AWAITING,
    O2N_LSFG_STATE_WAITING,
    O2N_LSFG_STATE_GENERATING,
    O2N_LSFG_STATE_FALLBACK
} o2n_lsfg_state_t;

typedef struct o2n_lsfg_status {
    o2n_lsfg_state_t state;
    char reason[64];
    char build_id[24];
    char attempt[24];
    char cache_key[40];
    uint64_t pairs;
    uint64_t generated;
    uint64_t skipped;
    bool partial;
    bool valid;
} o2n_lsfg_status_t;

void o2n_lsfg_status_init(o2n_lsfg_status_t *st);
const char *o2n_lsfg_state_name(o2n_lsfg_state_t s);
void o2n_lsfg_status_fill(o2n_lsfg_status_t *st, o2n_lsfg_state_t state,
                          const char *reason, const char *build,
                          const char *attempt, const char *cache_key,
                          uint64_t pairs, uint64_t generated, bool partial);
bool o2n_lsfg_status_read(const char *path, o2n_lsfg_status_t *st);
bool o2n_lsfg_status_write(const char *path, const o2n_lsfg_status_t *st);
bool o2n_lsfg_run_ids(const char *summary, char *build, size_t build_cap,
                      char *attempt, size_t attempt_cap);
bool o2n_lsfg_cache_key(const char *dir, char *out, size_t out_cap);
void o2n_lsfg_status_format(const o2n_lsfg_status_t *st, const char *run_build,
                            const char *run_attempt, const char *cache_key,
                            bool frame_gen_on, char *out, size_t out_cap);

#ifdef __cplusplus
}
#endif

#endif
