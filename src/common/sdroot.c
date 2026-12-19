/* The PKP2NX folder on the SD card and its move from the old name
 * (include/o2n/sdroot.h). */
#include "o2n/sdroot.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *g_root;
static char g_games[96], g_logs[96], g_cstest[96], g_drawdump[96], g_ca[96], g_lsfg[96];

static int is_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

const char *o2n_sd_pick(const char *newer, const char *older)
{
    /* A new folder beside the old one counts once it has games: a file
       copied by hand into an empty one does not split a setup. */
    char games[160];
    snprintf(games, sizeof(games), "%s/games", newer);
    if (is_dir(newer) && (is_dir(games) || !is_dir(older)))
        return newer;
    if (is_dir(older))
        return older;
    return newer;
}

static void under(char *out, size_t n, const char *sub)
{
    snprintf(out, n, "%s/%s", o2n_sd_root(), sub);
}

const char *o2n_sd_root(void)
{
    if (!g_root) {
        g_root = o2n_sd_pick(O2N_SD_ROOT_NEW, O2N_SD_ROOT_OLD);
        under(g_games, sizeof(g_games), "games");
        under(g_logs, sizeof(g_logs), "logs");
        under(g_cstest, sizeof(g_cstest), "cstest");
        under(g_drawdump, sizeof(g_drawdump), "drawdump.txt");
        under(g_ca, sizeof(g_ca), "cloud_ca.der");
        under(g_lsfg, sizeof(g_lsfg), "lsfg/cache");
    }
    return g_root;
}

void o2n_sd_root_reset(void)
{
    g_root = NULL;
}

const char *o2n_sd_games_dir(void) { return o2n_sd_root(), g_games; }
const char *o2n_sd_log_dir(void) { return o2n_sd_root(), g_logs; }
const char *o2n_sd_cstest_dir(void) { return o2n_sd_root(), g_cstest; }
const char *o2n_sd_drawdump_file(void) { return o2n_sd_root(), g_drawdump; }
const char *o2n_sd_cloud_ca_path(void) { return o2n_sd_root(), g_ca; }
const char *o2n_sd_lsfg_cache_dir(void) { return o2n_sd_root(), g_lsfg; }

int o2n_sd_move_dirs(const char *newer, const char *older)
{
    char ok[160];
    struct stat st;
    if (snprintf(ok, sizeof(ok), "%s/%s", older, O2N_SD_MOVE_OK) >= (int)sizeof(ok))
        return 0;
    if (!is_dir(older) || stat(newer, &st) == 0 || stat(ok, &st) != 0)
        return 0;
    /* Asked for once: a refused rename does not retry at every start. */
    unlink(ok);
    if (rename(older, newer) != 0)
        return -1;
    return 1;
}

static int g_moved;

int o2n_sd_move(void)
{
    int r = o2n_sd_move_dirs(O2N_SD_ROOT_NEW, O2N_SD_ROOT_OLD);
    if (r)
        o2n_sd_root_reset();
    g_moved = r;
    return r;
}

int o2n_sd_move_result(void)
{
    return g_moved;
}
