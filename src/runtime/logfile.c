/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/boot.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "o2n/config.h"
#include "o2n/log.h"
#include "o2n/lsfg_status.h"
#include "o2n/version.h"

static char g_log_dir[O2N_PATH_MAX - 64];
static FILE *g_log_file = NULL;
static void (*g_mirror)(const char *line, size_t len) = NULL;
static uint64_t g_seen_dropped = 0;
static atomic_int g_pumping    = 0; /* a pump, or o2n_log_force_info's open, runs */

static char g_attempt_line[64];
static char g_run_build[24];
static char g_run_attempt[24];

static void sink_line(void *ctx, const char *line, size_t len)
{
    (void)ctx;
    if (g_log_file) {
        fwrite(line, 1, len, g_log_file);
        fputc('\n', g_log_file);
    }
    if (g_mirror)
        g_mirror(line, len);
}

const char *o2n_log_dir(void)
{
    if (!g_log_dir[0])
        snprintf(g_log_dir, sizeof(g_log_dir), "%s", O2N_LOG_DIR);
    return g_log_dir;
}

void o2n_log_set_dir(const char *game)
{
    if (!game || !game[0])
        return;
    char dir[O2N_PATH_MAX - 64];
    int n = snprintf(dir, sizeof(dir), "%s/%s/%s", O2N_GAMES_DIR, game, O2N_GAME_LOG_DIR);
    if (n <= 0 || (size_t)n >= sizeof(dir))
        return;
    mkdir(dir, 0777);
    struct stat st;
    if (stat(dir, &st) == 0 && S_ISDIR(st.st_mode))
        snprintf(g_log_dir, sizeof(g_log_dir), "%s", dir);
}

/* last.log becomes prev.log, and a new one is opened; none is open now. */
static bool open_new(const char *path)
{
    const char *dir = o2n_log_dir();
    char tmp[O2N_PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s/prev.log", dir);
    remove(tmp);
    rename(path, tmp);

    for (int i = 1; i <= 16; ++i) {
        snprintf(tmp, sizeof(tmp), "%s/screen-%d.bmp", dir, i);
        remove(tmp);
        snprintf(tmp, sizeof(tmp), "%s/rb-%d.bin", dir, i);
        remove(tmp);
    }

    g_log_file = fopen(path, "w");
    if (!g_log_file)
        return false;
    setvbuf(g_log_file, NULL, _IOFBF, 16384);
    return true;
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
    if (!g_log_file) {
        /* Log detail Off: no file yet. Take the writer so no pump runs
           while it is opened; busy now, try again on the next call. */
        if (atomic_exchange_explicit(&g_pumping, 1, memory_order_acquire)) {
            return false;
        }
        char path[O2N_PATH_MAX];
        snprintf(path, sizeof(path), "%s/last.log", o2n_log_dir());
        opened = open_new(path);
        atomic_store_explicit(&g_pumping, 0, memory_order_release);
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

void o2n_logfile_pump(void)
{
    if (atomic_exchange_explicit(&g_pumping, 1, memory_order_acquire) != 0)
        return;

    size_t wrote     = 0;
    uint64_t dropped = o2n_log_dropped();
    if (dropped != g_seen_dropped) {
        char msg[96];
        int n = snprintf(msg, sizeof(msg), "E log ring overflow: %llu lines dropped so far",
                         (unsigned long long)dropped);
        if (n > 0) {
            sink_line(NULL, msg, (size_t)n);
            wrote = 1;
        }
        g_seen_dropped = dropped;
    }

    wrote += o2n_log_drain(sink_line, NULL);
    if (g_log_file && wrote > 0) {
        fflush(g_log_file);
        fsync(fileno(g_log_file));
    }

    atomic_store_explicit(&g_pumping, 0, memory_order_release);
}

void o2n_logfile_close(void)
{
    if (!g_log_file)
        return;
    o2n_logfile_pump();
    fclose(g_log_file);
    g_log_file = NULL;
}

void o2n_logfile_set_mirror(void (*print)(const char *line, size_t len))
{
    g_mirror = print;
}

void o2n_summary_attempt(const char *build, const char *attempt)
{
    snprintf(g_run_build, sizeof(g_run_build), "%s", build ? build : "");
    snprintf(g_run_attempt, sizeof(g_run_attempt), "%s", attempt ? attempt : "");
    snprintf(g_attempt_line, sizeof(g_attempt_line), O2N_RUN_ID_FMT, g_run_build, g_run_attempt);
}

void o2n_summary_ids(const char **build, const char **attempt)
{
    if (build)
        *build = g_run_build;
    if (attempt)
        *attempt = g_run_attempt;
}

void o2n_version_note(const char *version, const char *build)
{
    char path[O2N_PATH_MAX], want[96], have[96];
    snprintf(path, sizeof(path), "%s/" O2N_RUNTIME_VERSION_FILE, o2n_log_dir());
    snprintf(want, sizeof(want), "%s %s\n", version, build);
    FILE *f = fopen(path, "r");
    if (f) {
        have[fread(have, 1, sizeof(have) - 1u, f)] = '\0';
        fclose(f);
        if (!strcmp(have, want))
            return; /* one write per version, not one per start */
    }
    f = fopen(path, "w");
    if (!f)
        return;
    fputs(want, f);
    fclose(f);
}

void o2n_summary_write(const char *text)
{
    char path[O2N_PATH_MAX];
    snprintf(path, sizeof(path), "%s/last-summary.txt", o2n_log_dir());
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    fputs(text ? text : "", f);
    fputc('\n', f);
    fputs(g_attempt_line, f);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
}

bool o2n_summary_read(char *out, size_t outsz)
{
    if (!out || outsz == 0)
        return false;
    char path[O2N_PATH_MAX];
    snprintf(path, sizeof(path), "%s/last-summary.txt", o2n_log_dir());
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    size_t n = fread(out, 1, outsz - 1u, f);
    out[n]   = '\0';
    fclose(f);
    return n > 0;
}
