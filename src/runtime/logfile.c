/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/boot.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <switch.h>

#include "o2n/config.h"
#include "o2n/log.h"
#include "o2n/lsfg_status.h"
#include "o2n/util.h"
#include "o2n/version.h"

static char g_game_dir[O2N_PATH_MAX - 64]; /* this run's folder; "": the shared one */
static FILE *g_log_file;
static O2nLogPrint g_mirror;
static uint64_t g_lost_told; /* lines the ring dropped, as last written */
static atomic_bool g_writing; /* one thread works on the file (writer_take) */

static char g_attempt_line[64];
static char g_notes[320]; /* o2n_summary_note */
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

/* Never waits: false while another thread writes. */
static bool writer_take(void)
{
    return !atomic_exchange_explicit(&g_writing, true, memory_order_acquire);
}

static void writer_give(void)
{
    atomic_store_explicit(&g_writing, false, memory_order_release);
}

/* ---- the folder ---- */

/* Also for threads that keep off the C library, so only our own formatting is used. */
int o2n_log_path(char *out, size_t size, const char *fmt, ...)
{
    const int dir = o2n_snprintf(out, size, "%s/", g_game_dir[0] ? g_game_dir : O2N_LOG_DIR);
    const size_t used = (size_t)dir < size ? (size_t)dir : size; /* all: the rest only counts */
    va_list ap;
    va_start(ap, fmt);
    const int name = o2n_vsnprintf(out + used, size - used, fmt, ap);
    va_end(ap);
    return dir + name;
}

/* The game's folder gets one for its logs. If that cannot be, the logs go where
   they went before. */
static void use_folder_of(const char *game)
{
    char want[sizeof(g_game_dir)];
    struct stat is;
    const int len = snprintf(want, sizeof(want), "%s/%s/%s", O2N_GAMES_DIR, game, O2N_GAME_LOG_DIR);
    if (len <= 0 || (size_t)len >= sizeof(want)) {
        return;
    }
    mkdir(want, 0777);
    if (!stat(want, &is) && S_ISDIR(is.st_mode)) {
        memcpy(g_game_dir, want, (size_t)len + 1);
    }
}

/* ---- the file ---- */

/* last.log becomes prev.log, and a new one is opened; none is open now. Only the boot
   and the one that holds the writer come here, so the two paths need no stack. */
static bool open_new(void)
{
    static char last[O2N_PATH_MAX], other[O2N_PATH_MAX];
    o2n_log_path(last, sizeof(last), "last.log");
    o2n_log_path(other, sizeof(other), "prev.log");
    remove(other);
    rename(last, other);

    for (int i = 1; i <= 16; ++i) { /* the pictures of the run before */
        o2n_log_path(other, sizeof(other), "screen-%d.bmp", i);
        remove(other);
        o2n_log_path(other, sizeof(other), "rb-%d.bin", i);
        remove(other);
    }

    g_log_file = fopen(last, "w");
    if (!g_log_file)
        return false;
    setvbuf(g_log_file, NULL, _IOFBF, 16384);
    return true;
}

bool o2n_log_begin(const char *game, bool to_file)
{
    o2n_logfile_close(); /* one still open from the run before */
    if (game && *game) {
        use_folder_of(game);
    }
    return !to_file || open_new();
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
        if (!writer_take()) {
            return false;
        }
        opened = open_new();
        writer_give();
        if (!opened) {
            return true; /* no file can be made: nothing more to try */
        }
    }
    o2n_log_set_level(O2N_LOG_INFO);
    O2N_INFO("log: Normal from now on for this run (%s); Log detail is %s and stays so in the "
             "settings.%s", why ? why : "asked for", o2n_setting_word(O2N_WORDS_LOG_LEVEL, was),
             opened ? " This log starts here: the boot lines and frame pacing from the start "
                      "are missing (they come at the next game start)."
                    : "");
    o2n_logfile_pump();
    return true;
}

/* The ring drops lines when it is full. Says so in the log itself, once for each
   time that the count has grown. */
static bool tell_lost(void)
{
    char line[96];
    const uint64_t lost = o2n_log_dropped();
    if (lost == g_lost_told) {
        return false;
    }
    g_lost_told = lost;
    const int len = snprintf(line, sizeof(line),
                             "E log ring overflow: %llu lines dropped so far",
                             (unsigned long long)lost);
    sink_line(NULL, line, (size_t)len);
    return true;
}

/* What the ring has goes to the file; by the one that holds the writer. */
static void drain(void)
{
    bool news = tell_lost();
    news |= o2n_log_drain(sink_line, NULL) != 0;
    if (news && g_log_file) { /* on the card now: the console may go off any moment */
        fflush(g_log_file);
        fsync(fileno(g_log_file));
    }
}

void o2n_logfile_pump(void)
{
    if (writer_take()) { /* else that one writes ours, too */
        drain();
        writer_give();
    }
}

/* Another thread may be writing: it gets CLOSE_WAIT_MS to finish. After that the
   file stays open. The process ends, and the last pump put the rest on the card. */
#define CLOSE_WAIT_MS 500
void o2n_logfile_close(void)
{
    if (!g_log_file) {
        return;
    }
    for (int ms = 0; !writer_take(); ms++) {
        if (ms == CLOSE_WAIT_MS) {
            return;
        }
        svcSleepThread(1000000);
    }
    drain();
    fclose(g_log_file);
    g_log_file = NULL;
    writer_give();
}

void o2n_logfile_set_mirror(O2nLogPrint print)
{
    g_mirror = print;
}

void o2n_summary_attempt(const char *build, const char *attempt)
{
    snprintf(g_run_build, sizeof(g_run_build), "%s", build ? build : "");
    snprintf(g_run_attempt, sizeof(g_run_attempt), "%s", attempt ? attempt : "");
    snprintf(g_attempt_line, sizeof(g_attempt_line), O2N_RUN_ID_FMT, g_run_build, g_run_attempt);
    g_notes[0] = '\0';
}

void o2n_summary_note(const char *note)
{
    const size_t used = strlen(g_notes);
    snprintf(g_notes + used, sizeof(g_notes) - used, " %s", note);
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
    o2n_log_path(path, sizeof(path), O2N_RUNTIME_VERSION_FILE);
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

/* The text the launcher shows after a run. */
static FILE *summary_file(void)
{
    char at[O2N_PATH_MAX];
    o2n_log_path(at, sizeof(at), "last-summary.txt");
    return fopen(at, "w");
}

/* It must be on the card at once: the process may be killed next. */
void o2n_summary_write(const char *text)
{
    FILE *const out = summary_file();
    if (out) {
        fprintf(out, "%s%s\n%s", text ? text : "", g_notes, g_attempt_line);
        fflush(out);
        fsync(fileno(out));
        fclose(out);
    }
}
