// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

/*
 * The only way from the settings app to the console's services: the PKP2NX
 * folder on the SD card, the application that runs, and the icons the home
 * screen keeps. The console build takes platform_switch.c; the desktop build,
 * made for screenshots, takes platform_desktop.c, which reads its answers from
 * environment variables. titles.h is the part that installs.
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

#ifdef __cplusplus
}
#endif
