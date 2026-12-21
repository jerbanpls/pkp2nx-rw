/* Log ring consumer: launcher main thread only (uses newlib and fsdev). */

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "o2n/boot.h"
#include "o2n/config.h"
#include "o2n/log.h"
#include "o2n/lsfg_status.h"

/* Room left in an O2N_PATH_MAX path for a file name after it. */
static char g_log_dir[O2N_PATH_MAX - 64];

const char *o2n_log_dir(void)
{
    /* The shared folder until o2n_log_set_dir: worked out at run time. */
    if (!g_log_dir[0])
        snprintf(g_log_dir, sizeof(g_log_dir), "%s", O2N_LOG_DIR);
    return g_log_dir;
}

void o2n_log_set_dir(const char *game)
{
    char dir[sizeof(g_log_dir)];
    struct stat st;
    if (!game || !game[0]) {
        return;
    }
    int n = snprintf(dir, sizeof(dir), "%s/%s/%s", O2N_GAMES_DIR, game, O2N_GAME_LOG_DIR);
    if (n <= 0 || (size_t)n >= sizeof(dir)) {
        return;
    }
    mkdir(dir, 0777);
    if (stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) {
        memcpy(g_log_dir, dir, (size_t)n + 1);
    }
}

static FILE *g_file;
static void (*g_mirror)(const char *line, size_t len);
static uint64_t g_dropped_seen;

static void sink(void *ctx, const char *line, size_t len)
{
    (void)ctx;
    if (g_file) {
        fwrite(line, 1, len, g_file);
        fputc('\n', g_file);
    }
    if (g_mirror) {
        g_mirror(line, len);
    }
}

static int g_busy; /* a pump, or a late start (o2n_log_force_info), is running */

/* Rotates last.log to prev.log and opens a new last.log. g_file is NULL. */
static bool open_new(const char *path)
{
    char prev[O2N_PATH_MAX];
    snprintf(prev, sizeof(prev), "%s/prev.log", o2n_log_dir());
    remove(prev);
    rename(path, prev);
    /* The diagnostic dumps of an earlier run (nvn_dk.c), so a pull holds
       only this run's. */
    for (int i = 1; i <= 16; i++) {
        char old[O2N_PATH_MAX];
        snprintf(old, sizeof(old), "%s/screen-%d.bmp", o2n_log_dir(), i);
        remove(old);
        snprintf(old, sizeof(old), "%s/rb-%d.bin", o2n_log_dir(), i);
        remove(old);
    }
    g_file = fopen(path, "w");
    /* newlib's buffer is 1 KiB here: a file system write per KiB of lines.
       Each pump still ends with a flush. */
    if (g_file) {
        setvbuf(g_file, NULL, _IOFBF, 16u << 10);
    }
    return g_file != NULL;
}

bool o2n_logfile_open(const char *path)
{
    o2n_logfile_close();
    return open_new(path);
}

bool o2n_log_force_info(const char *why)
{
    const int was = o2n_log_get_level();
    if (was >= O2N_LOG_INFO) {
        return true;
    }
    bool opened = false;
    if (!g_file) {
        /* Log detail Off: no file yet. Take the writer so no pump runs
           while it is opened; busy now, try again on the next call. */
        if (__atomic_exchange_n(&g_busy, 1, __ATOMIC_ACQUIRE)) {
            return false;
        }
        char path[O2N_PATH_MAX];
        snprintf(path, sizeof(path), "%s/last.log", o2n_log_dir());
        opened = open_new(path);
        __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE);
        if (!opened) {
            return true; /* no file can be made: nothing more to try */
        }
    }
    o2n_log_set_level(O2N_LOG_INFO);
    O2N_INFO("log: Normal from now on for this run (%s); Log detail is %s and stays so in the "
             "settings.%s", why ? why : "asked for", o2n_level_name(was),
             opened ? " This log starts here: the boot lines and frame pacing from the start "
                      "are missing (they come at the next game start)."
                    : "");
    o2n_logfile_pump();
    return true;
}

/* The supervisor's, or the boot and run watchdogs' when the supervisor is
   stuck: one at a time (a pump already running is not waited for). */
void o2n_logfile_pump(void)
{
    if (__atomic_exchange_n(&g_busy, 1, __ATOMIC_ACQUIRE)) {
        return;
    }
    uint64_t dropped = o2n_log_dropped();
    if (dropped != g_dropped_seen) {
        char line[96];
        int n = snprintf(line, sizeof(line), "E log ring overflow: %llu lines dropped so far",
                         (unsigned long long)dropped);
        sink(NULL, line, (size_t)n);
        g_dropped_seen = dropped;
    }
    size_t lines = o2n_log_drain(sink, NULL);
    if (g_file && lines) {
        fflush(g_file);
        fsync(fileno(g_file));
    }
    __atomic_store_n(&g_busy, 0, __ATOMIC_RELEASE);
}

void o2n_logfile_close(void)
{
    if (g_file) {
        o2n_logfile_pump();
        fclose(g_file);
        g_file = NULL;
    }
}

void o2n_logfile_set_mirror(void (*print)(const char *line, size_t len))
{
    g_mirror = print;
}

static char g_attempt[64];
static char g_run_build[24];
static char g_run_attempt[24];

void o2n_summary_attempt(const char *build, const char *attempt)
{
    snprintf(g_attempt, sizeof(g_attempt), O2N_RUN_ID_FMT, build, attempt);
    snprintf(g_run_build, sizeof(g_run_build), "%s", build);
    snprintf(g_run_attempt, sizeof(g_run_attempt), "%s", attempt);
}

void o2n_summary_ids(const char **build, const char **attempt)
{
    *build = g_run_build;
    *attempt = g_run_attempt;
}

void o2n_summary_write(const char *text)
{
    char path[O2N_PATH_MAX];
    snprintf(path, sizeof(path), "%s/last-summary.txt", o2n_log_dir());
    FILE *f = fopen(path, "w");
    if (!f) {
        return;
    }
    fputs(text, f);
    fputc('\n', f);
    fputs(g_attempt, f);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
}

bool o2n_summary_read(char *out, size_t outsz)
{
    char path[O2N_PATH_MAX];
    snprintf(path, sizeof(path), "%s/last-summary.txt", o2n_log_dir());
    FILE *f = fopen(path, "r");
    if (!f) {
        return false;
    }
    size_t n = fread(out, 1, outsz - 1, f);
    out[n] = 0;
    fclose(f);
    return n > 0;
}
