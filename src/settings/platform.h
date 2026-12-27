// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

/*
 * The only way from the settings app to the console's services: the PKP2NX
 * folder on the SD card, the application that runs, the icons the home screen
 * keeps, and a game's save. The console build takes platform_switch*.c; the
 * desktop build, made for screenshots and tests, takes platform_desktop*.c,
 * which read their answers from environment variables. titles.h is the
 * part that installs.
 *
 * Every "rc" and every uint32_t that is returned is a result code of the
 * console, 0 when it worked.
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The PKP2NX folder. On the desktop $O2N_SD_ROOT names it. */
const char *o2n_ui_root(void);

/* What runs as the console's application. With an rc nothing else is known; pid is 0 when
   nothing runs. "self": that is this app, opened in the place of a game. */
typedef struct {
    uint32_t rc;
    uint64_t pid, tid;
    bool self;
} O2nUiApp;

O2nUiApp o2n_ui_running_app(void);
/* Ends what an answer of o2n_ui_running_app is about. */
uint32_t o2n_ui_end_app(const O2nUiApp *app);

/* One copy of a game's icon: its size, 0 when there is none. */
typedef struct {
    uint32_t rc;
    uint64_t bytes;
} O2nUiIconCopy;

typedef struct {
    uint32_t rc;             /* not 0: nothing could be asked */
    O2nUiIconCopy menu;      /* as the HOME menu remembers it */
    O2nUiIconCopy installed; /* as the installed game has it */
    bool same;               /* both are there and equal to the byte */
} O2nUiIcon;

O2nUiIcon o2n_ui_icon_compare(uint64_t tid);
/* Makes the HOME menu forget all icons and names, so that it reads them again. */
uint32_t o2n_ui_icon_cache_clear(void);

/* ---- The fan ---- */

typedef struct {
    uint32_t rc;    /* not 0: nothing could be asked */
    float celsius;  /* the chip */
    float level;    /* 0 to 1 */
} O2nUiFan;

O2nUiFan o2n_ui_fan_now(void);
/* The folder with the programs that the console starts by itself. */
const char *o2n_ui_fan_programs(void);
/* Starts our fan program, which has to be in that folder, or ends it. */
uint32_t o2n_ui_fan_start(void);
void o2n_ui_fan_stop(void);

/* ---- A game's save (platform_*_saves.c) ---- */

/* An account of the console. */
typedef struct {
    uint64_t id[2];
    char name[40]; /* UTF-8; empty when it could not be read */
} O2nUiPlayer;

/* The accounts that have a save of this title; how many goes to *count. */
uint32_t o2n_ui_save_players(uint64_t tid, O2nUiPlayer *players, uint32_t most, uint32_t *count);

typedef struct {
    uint32_t rc;      /* not 0: it is not open */
    const char *path; /* its files are below this path, for the C library */
    uint64_t room;    /* how much more fits into it */
    uint64_t journal; /* how much may be written between two commits; 0: not known */
} O2nUiSave;

/* Opens the save of this title and account, one at a time. It never makes one. The console
   refuses while the game runs. */
O2nUiSave o2n_ui_save_open(uint64_t tid, const O2nUiPlayer *player, bool write);
/* Makes everything written since the last commit part of the save, all of it at one moment. No
   file of the save may be open. */
uint32_t o2n_ui_save_commit(void);
/* Closes the save. What was not committed is gone, as when the power goes. */
void o2n_ui_save_close(void);
/* Gives a closed save room for this much more, for good. */
uint32_t o2n_ui_save_grow(uint64_t tid, const O2nUiPlayer *player, uint64_t more);

/* Free bytes on the SD card; 0 when that is not known. */
uint64_t o2n_ui_card_room(void);
/* Has the card write down what it was told so far. */
void o2n_ui_card_flush(void);

#ifdef __cplusplus
}
#endif
