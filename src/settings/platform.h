#pragma once

/*
 * What the settings app asks of the console, behind one seam: the SD folder,
 * the running application, ending it, and the home screen's icon cache.
 * platform_switch.c uses the system services; platform_desktop.c answers
 * from environment variables for the desktop build (screenshots).
 */

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The PKP2NX folder: o2n_sd_root() (o2n/sdroot.h) on the console; $O2N_SD_ROOT
   on the desktop. */
const char *o2n_ui_root(void);

typedef struct {
    uint32_t rc;   /* pm:dmnt result; 0 when it answered */
    uint64_t pid;  /* 0: no application runs */
    uint64_t tid;  /* its program ID */
    bool self;     /* this app runs as the application (title takeover) */
} O2nUiApp;

void o2n_ui_running_app(O2nUiApp *out);
/* Ends a process (pm:shell). Returns the result code, 0 on success. */
uint32_t o2n_ui_end_app(uint64_t pid);

typedef struct {
    uint32_t rc_cache, rc_storage; /* ns results of the two reads */
    uint64_t cache_bytes, storage_bytes; /* icon sizes, 0 when missing */
    bool same;                     /* both present and byte for byte equal */
} O2nUiIcon;

/* Compares the home screen's cached icon of a title with the installed one. */
uint32_t o2n_ui_icon_compare(uint64_t tid, O2nUiIcon *out);
/* Empties the home screen's icon and name cache (ns command 401). */
uint32_t o2n_ui_icon_cache_clear(void);

#ifdef __cplusplus
}
#endif
