/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Starting one game, the log files of the run and the short run summary that
   the settings app shows. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/config.h"

/* ---- Start ---- */

/* A line of text without an end mark. */
typedef void (*O2nLogPrint)(const char *text, size_t len);

/* What the launcher lends the runtime: its text screen, until the game draws. */
typedef struct {
    O2nLogPrint print;
    void (*release_display)(void); /* called once, when the game takes the screen */
} O2nBootHooks;

typedef struct {
    const O2nConfig *cfg;
    const O2nGameInfo *gi;
    const char *game;   /* its folder's name */
    O2nBootHooks hooks; /* each may be NULL */
} O2nBootJob;

/* Both answer 0, or not 0 with the reason in err. */
/* Tries the runtime on a few instructions of its own (selftest.c). */
int o2n_selftest(char *err, size_t errsz);
/* Runs the game, and returns only if it was never entered. */
int o2n_boot(const O2nBootJob *job, char *err, size_t errsz);

/* Where the boot and the memory reclaim are right now: text for a hang report. */
extern const char *volatile g_o2n_step, *volatile g_o2n_reclaim_step;
/* 1 while a background reclaim pass has the supervisor below the game's threads; the
   run watchdog makes it 2 to end that for good (reclaim.c). */
extern volatile uint32_t g_o2n_reclaim_low;

/* ---- Log files ---- */

/* The path of a file in the folder of this run's logs; its name is given like
   printf's. Returns the length as snprintf does. */
int o2n_log_path(char *out, size_t size, const char *name, ...)
    __attribute__((format(printf, 3, 4)));

/* From here on the logs go to the folder of this game (NULL or "": as before).
   to_file: also starts a new last.log there; false if it cannot be made. */
bool o2n_log_begin(const char *game, bool to_file);

/* Each line goes to print, too; NULL: no more. */
void o2n_logfile_set_mirror(O2nLogPrint print);
/* Writes what was logged since the last call. Any thread may call it. */
void o2n_logfile_pump(void);
/* Writes the rest and closes the file. */
void o2n_logfile_close(void);

/* O2nModHost.force_log (o2n/modhook.h): this run's log at Normal or more. */
bool o2n_log_force_info(const char *why);

/* ---- Run summary ---- */

/* The two names a summary belongs to: which build, which attempt to start. */
void o2n_summary_attempt(const char *build, const char *attempt);
void o2n_summary_ids(const char **build, const char **attempt);
/* Keeps O2N_RUNTIME_VERSION_FILE (o2n/version.h) at this version and build. */
void o2n_version_note(const char *version, const char *build);

/* A sentence that every summary of this run has at its end. In the same line:
   the settings app takes the second one for the build and the attempt. */
void o2n_summary_note(const char *note);

/* What the settings app shows of this run: replaces the text before it, and is on the
   card when the call returns. */
void o2n_summary_write(const char *text);
