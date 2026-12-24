// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

/*
 * The only way from the settings app to the console's services: the PKP2NX
 * folder on the SD card, the application that runs, and the icons the home
 * screen keeps. The console build takes platform_switch.c; the desktop build,
 * made for screenshots, takes platform_desktop.c, which reads its answers from
 * environment variables.
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The PKP2NX folder. On the desktop $O2N_SD_ROOT names it. */
const char *o2n_ui_root(void);

/* What runs as the console's application, if anything does (pid is 0 if not). "self": that is
   this app, opened in the place of a game. rc is what pm:dmnt answered. */
typedef struct {
    uint64_t pid;
    uint64_t tid;
    uint32_t rc;
    bool self;
} O2nUiApp;

void o2n_ui_running_app(O2nUiApp *out);

/* The rest answer with a result code of the console, 0 when it worked. */

uint32_t o2n_ui_end_app(uint64_t pid);

/* A game's icon as the HOME menu keeps it ("cache") and as the installed game has it
   ("storage"): the sizes (0: there is none), what ns answered for each, and whether the two are
   the same to the byte. */
typedef struct {
    bool same;
    uint64_t cache_bytes, storage_bytes;
    uint32_t rc_cache, rc_storage;
} O2nUiIcon;

uint32_t o2n_ui_icon_compare(uint64_t tid, O2nUiIcon *out);
/* Makes the HOME menu forget all icons and names, so that it reads them again. */
uint32_t o2n_ui_icon_cache_clear(void);

#ifdef __cplusplus
}
#endif
