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

/* ---- The running application ---- */

typedef struct {
    uint64_t pid;  /* 0: no application runs */
    uint64_t tid;  /* its program ID */
    uint32_t rc;   /* pm:dmnt result; 0 when it answered */
    bool self;     /* this app runs as the application (title takeover) */
} O2nUiApp;

void o2n_ui_running_app(O2nUiApp *out);
/* Ends a process (pm:shell). Returns the result code, 0 on success. */
uint32_t o2n_ui_end_app(uint64_t pid);

/* ---- The home screen's icon cache ---- */

typedef struct {
    bool same;                             /* both there, byte for byte equal */
    uint64_t cache_bytes, storage_bytes;   /* icon sizes, 0 when missing */
    uint32_t rc_cache, rc_storage;         /* ns results of the two reads */
} O2nUiIcon;

/* The home screen's cached icon of a title against the installed one. */
uint32_t o2n_ui_icon_compare(uint64_t tid, O2nUiIcon *out);
/* Empties the cache of icons and names (ns command 401). */
uint32_t o2n_ui_icon_cache_clear(void);

/* ---- Files ---- */

/* The PKP2NX folder: o2n_sd_root() (o2n/sdroot.h) on the console, $O2N_SD_ROOT
   on the desktop. */
const char *o2n_ui_root(void);

#ifdef __cplusplus
}
#endif
