/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Starting one game, the log files of the run and the short run summary that
   the settings app shows. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "o2n/config.h"

/* ---- Start ---- */

/* What the launcher lends the runtime: its text screen, until the game draws. */
typedef struct {
    void (*print)(const char *text, size_t len);
    void (*release_display)(void); /* called once, when the game takes the screen */
} O2nBootHooks;

/* Both answer 0, or not 0 with the reason in err. */
int o2n_selftest(char *err, size_t errsz);
int o2n_boot(const O2nConfig *cfg, const O2nGameInfo *gi, const char *game,
             const O2nBootHooks *hooks, char *err, size_t errsz);

/* Where the boot and the memory reclaim are right now: text for a hang report. */
extern const char *volatile g_o2n_step, *volatile g_o2n_reclaim_step;
extern volatile uint32_t g_o2n_reclaim_low;

/* ---- Log files ---- */

/* The folder of this run's logs: the game's own once set_dir named the game. */
void o2n_log_set_dir(const char *game);
const char *o2n_log_dir(void);

/* One file at a time; pump writes what was logged since the last call. */
bool o2n_logfile_open(const char *file);
void o2n_logfile_set_mirror(void (*print)(const char *text, size_t len));
void o2n_logfile_pump(void);
void o2n_logfile_close(void);

/* O2nModHost.force_log (o2n/modhook.h): this run's log at Normal or more. */
bool o2n_log_force_info(const char *why);

/* ---- Run summary ---- */

/* The two names a summary belongs to: which build, which attempt to start. */
void o2n_summary_attempt(const char *build, const char *attempt);
void o2n_summary_ids(const char **build, const char **attempt);
/* Keeps O2N_RUNTIME_VERSION_FILE (o2n/version.h) at this version and build. */
void o2n_version_note(const char *version, const char *build);

bool o2n_summary_read(char *out, size_t outsz);
void o2n_summary_write(const char *text);
