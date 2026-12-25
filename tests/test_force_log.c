/* Testing features forces a Normal log (o2n_log_force_info, src/runtime/logfile.c):
   Off opens last.log and rotates the old one to prev.log, Errors only is raised
   without a new file, Debug is never lowered.
   Build: cc -std=gnu11 -Iinclude -Itests/platform_mock tests/test_force_log.c src/runtime/logfile.c src/common/log.c -o test_force_log
   Run with a new empty scratch folder as the only argument. */
#include <o2n/boot.h>
#include <o2n/config.h>
#include <o2n/log.h>

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>
#include <unistd.h>

static char g_dir[400];

/* Stubs for what the two sources need from the rest of the runtime. */
const char *o2n_sd_log_dir(void) { return g_dir; }
const char *o2n_sd_games_dir(void) { return g_dir; }
const char *o2n_setting_word(O2nWordList list, int level)
{
    (void)list;
    static const char *n[] = {"off", "error", "info", "debug", "trace"};
    return level >= -1 && level <= 3 ? n[level + 1] : "?";
}
void svcSleepThread(s64 ns) { usleep((useconds_t)(ns / 1000)); }
void o2n_memcpy(void *dst, const void *src, size_t n) { memcpy(dst, src, n); }
size_t o2n_strlen(const char *s) { return strlen(s); }
size_t o2n_strlcpy(char *dst, const char *src, size_t dstsz)
{
    snprintf(dst, dstsz, "%s", src);
    return strlen(src);
}
int o2n_vsnprintf(char *dst, size_t dstsz, const char *fmt, va_list ap)
{
    return vsnprintf(dst, dstsz, fmt, ap);
}
int o2n_snprintf(char *dst, size_t dstsz, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(dst, dstsz, fmt, ap);
    va_end(ap);
    return n;
}

static const char *at(const char *name)
{
    static char p[512];
    snprintf(p, sizeof(p), "%s/%s", g_dir, name);
    return p;
}

static void put(const char *name, const char *text)
{
    FILE *f = fopen(at(name), "w");
    assert(f);
    fputs(text, f);
    fclose(f);
}

static int has(const char *name, const char *text)
{
    static char buf[8192];
    FILE *f = fopen(at(name), "r");
    if (!f) return 0;
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = 0;
    fclose(f);
    return strstr(buf, text) != NULL;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    snprintf(g_dir, sizeof(g_dir), "%s", argv[1]);

    /* Log detail Off: no file; a late start opens one, keeps the old as prev.log. */
    put("last.log", "an older run\n");
    o2n_log_set_level(O2N_LOG_OFF);
    O2N_INFO("not written: the log is off");
    o2n_logfile_pump();
    assert(o2n_log_force_info("Testing features turned on"));
    assert(o2n_log_get_level() == O2N_LOG_INFO);
    O2N_INFO("a Testing row ran");
    o2n_logfile_pump();
    assert(has("prev.log", "an older run"));
    assert(has("last.log", "Testing features turned on"));
    assert(has("last.log", "a Testing row ran"));
    assert(!has("last.log", "not written"));
    /* A second call changes nothing. */
    assert(o2n_log_force_info("again"));
    o2n_logfile_pump();
    assert(!has("last.log", "again"));
    o2n_logfile_close();

    /* Errors only: the open file stays; the level goes up. */
    assert(o2n_log_begin(NULL, true));
    o2n_log_set_level(O2N_LOG_ERROR);
    O2N_INFO("not written: errors only");
    assert(o2n_log_force_info("Testing features turned on"));
    O2N_INFO("now written");
    o2n_logfile_pump();
    assert(has("last.log", "now written") && !has("last.log", "not written: errors only"));
    assert(has("prev.log", "a Testing row ran")); /* the rotation of the open above */
    o2n_logfile_close();

    /* Debug stays Debug. */
    o2n_log_set_level(O2N_LOG_DEBUG);
    assert(o2n_log_force_info("x"));
    assert(o2n_log_get_level() == O2N_LOG_DEBUG);

    /* A summary has the run's notes in its first line, and the build in the second. */
    o2n_summary_attempt("b1", "a1");
    o2n_summary_write("Plain.");
    assert(has("last-summary.txt", "Plain.\nBuild b1 attempt a1\n"));
    o2n_summary_note("One.");
    o2n_summary_note("Two.");
    o2n_summary_write("Text.");
    assert(has("last-summary.txt", "Text. One. Two.\nBuild b1 attempt a1\n"));
    o2n_summary_attempt("b1", "a2"); /* the next start */
    o2n_summary_write("Text.");
    assert(has("last-summary.txt", "Text.\nBuild b1 attempt a2\n"));

    puts("test_force_log: all passed");
    return 0;
}
