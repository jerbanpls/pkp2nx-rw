/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "o2n/config.h"

typedef struct {
    void (*print)(const char *line, size_t len);
    void (*release_display)(void);
} O2nBootHooks;

int o2n_boot(const O2nConfig *cfg, const O2nGameInfo *gi, const char *game,
             const O2nBootHooks *hooks, char *err, size_t errsz);
int o2n_selftest(char *err, size_t errsz);

const char *o2n_log_dir(void);
void o2n_log_set_dir(const char *game);
bool o2n_logfile_open(const char *path);
/* O2nModHost.force_log (o2n/modhook.h): this run's log at Normal or more. */
bool o2n_log_force_info(const char *why);
void o2n_logfile_pump(void);
void o2n_logfile_close(void);
void o2n_logfile_set_mirror(void (*print)(const char *line, size_t len));

void o2n_summary_attempt(const char *build, const char *attempt);
void o2n_summary_ids(const char **build, const char **attempt);
void o2n_summary_write(const char *text);
bool o2n_summary_read(char *out, size_t outsz);

extern const char *volatile g_o2n_step;
extern const char *volatile g_o2n_reclaim_step;
extern volatile uint32_t g_o2n_reclaim_low;
