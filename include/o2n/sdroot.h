/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define O2N_SD_ROOT_NEW "sdmc:/switch/pkp2nx"
#define O2N_SD_ROOT_OLD "sdmc:/switch/ounce2nx"
#define O2N_SD_MOVE_OK "updates/move-ok"

const char *o2n_sd_root(void);
void o2n_sd_root_reset(void);

const char *o2n_sd_games_dir(void);
const char *o2n_sd_log_dir(void);
const char *o2n_sd_cstest_dir(void);
const char *o2n_sd_drawdump_file(void);
const char *o2n_sd_cloud_ca_path(void);
const char *o2n_sd_lsfg_cache_dir(void);

const char *o2n_sd_pick(const char *newer, const char *older);
int o2n_sd_move_dirs(const char *newer, const char *older);
int o2n_sd_move(void);
int o2n_sd_move_result(void);

#ifdef __cplusplus
}
#endif
