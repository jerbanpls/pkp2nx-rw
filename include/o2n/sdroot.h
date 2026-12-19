#pragma once
/* The PKP2NX folder on the SD card. It is sdmc:/switch/pkp2nx; setups made
 * before PKP1.2-pre3 have sdmc:/switch/ounce2nx, which is used until it is
 * moved. The settings app allows the move (o2n_sd_allow_move) when no update
 * can be undone any more, and the game's runtime does it at its next start
 * (o2n_sd_move), when nothing of the folder is open: the settings app runs
 * from inside the folder and could not rename it. */
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define O2N_SD_ROOT_NEW "sdmc:/switch/pkp2nx"
#define O2N_SD_ROOT_OLD "sdmc:/switch/ounce2nx"
/* In the old folder: the settings app's permission for the move. */
#define O2N_SD_MOVE_OK "updates/move-ok"

/* The folder in use: the new one when it exists (beside the old one: when it
   has games/), else the old one when it exists, else the new one. Worked out
   once; o2n_sd_root_reset forgets it. */
const char *o2n_sd_root(void);
void o2n_sd_root_reset(void);
/* Paths under it, kept for the process. */
const char *o2n_sd_games_dir(void);
const char *o2n_sd_log_dir(void);
const char *o2n_sd_cstest_dir(void);
const char *o2n_sd_drawdump_file(void);
const char *o2n_sd_cloud_ca_path(void);
const char *o2n_sd_lsfg_cache_dir(void);

/* The choice itself, for tests (the rule above). */
const char *o2n_sd_pick(const char *newer, const char *older);
/* Moves older to newer when older has O2N_SD_MOVE_OK and newer does not
   exist; the permission is removed first. 1 moved, 0 nothing to do, -1 the
   rename failed (the old folder stays in use). */
int o2n_sd_move_dirs(const char *newer, const char *older);
int o2n_sd_move(void);
/* What the last o2n_sd_move did (1, 0 or -1), for the log. */
int o2n_sd_move_result(void);

#ifdef __cplusplus
}
#endif
