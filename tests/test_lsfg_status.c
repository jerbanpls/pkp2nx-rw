/* The LSFG status record as the runtime fills and writes it, read back and
   shown by Settings against the game's last-summary.txt and the installed
   cache. Build: cc -Iinclude tests/test_lsfg_status.c src/common/lsfg_status.c
   Run with a scratch folder as the only argument. */
#include <o2n/lsfg_status.h>

#include <assert.h>
#include <stdio.h>
#include <string.h>

static char g_dir[400];

static const char *at(const char *name)
{
    static char p[512];
    snprintf(p, sizeof(p), "%s/%s", g_dir, name);
    return p;
}

static void put(const char *name, const void *data, size_t n)
{
    FILE *f = fopen(at(name), "wb");
    assert(f && fwrite(data, 1, n, f) == n);
    fclose(f);
}

/* What the runtime does: fill from its run ids and cache key, then write. */
static void runtime_writes(o2n_lsfg_state_t state, const char *reason, const char *build,
                           const char *attempt, const char *key, unsigned pairs,
                           unsigned generated, bool partial)
{
    o2n_lsfg_status_t st;
    o2n_lsfg_status_fill(&st, state, reason, build, attempt, key, pairs, generated, partial);
    assert(o2n_lsfg_status_write(at(O2N_LSFG_STATUS_FILE), &st));
}

static void shown(const char *summary, const char *key, bool on, char *buf, size_t cap)
{
    char build[24], attempt[24];
    o2n_lsfg_run_ids(summary, build, sizeof(build), attempt, sizeof(attempt));
    o2n_lsfg_status_t st;
    o2n_lsfg_status_read(at(O2N_LSFG_STATUS_FILE), &st);
    o2n_lsfg_status_format(&st, build, attempt, key, on, buf, cap);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    snprintf(g_dir, sizeof(g_dir), "%s", argv[1]);
    char buf[256], key[40], key2[40];

    /* Cache identity: from the manifest, changes with it, none without it. */
    assert(!o2n_lsfg_cache_key(g_dir, key, sizeof(key)) && key[0] == 0);
    put("manifest.bin", "manifest-one", 12);
    assert(o2n_lsfg_cache_key(g_dir, key, sizeof(key)) && strncmp(key, "m12-", 4) == 0);
    put("manifest.bin", "manifest-two", 12);
    assert(o2n_lsfg_cache_key(g_dir, key2, sizeof(key2)) && strcmp(key, key2) != 0);

    /* The summary's run line, written with the runtime's own format. */
    char summary[256];
    int n = snprintf(summary, sizeof(summary), "Played 12 minutes. Exit code 0.\n");
    snprintf(summary + n, sizeof(summary) - n, O2N_RUN_ID_FMT, "89916d97022e056f",
             "0000001a2b3c4d5e");
    char b[24], a[24];
    assert(o2n_lsfg_run_ids(summary, b, sizeof(b), a, sizeof(a)));
    assert(strcmp(b, "89916d97022e056f") == 0 && strcmp(a, "0000001a2b3c4d5e") == 0);
    assert(!o2n_lsfg_run_ids("no run line\n", b, sizeof(b), a, sizeof(a)) && !b[0]);

    /* Nothing recorded yet. */
    shown(summary, key2, false, buf, sizeof(buf));
    assert(strcmp(buf, "Off") == 0);
    shown(summary, key2, true, buf, sizeof(buf));
    assert(strcmp(buf, "Enabled, awaiting launch") == 0);

    /* The last run generated: shown as that run's evidence. */
    runtime_writes(O2N_LSFG_STATE_GENERATING, NULL, "89916d97022e056f", "0000001a2b3c4d5e", key2,
                   600, 598, true);
    shown(summary, key2, true, buf, sizeof(buf));
    assert(strstr(buf, "Last run: Generating | 598 generated / 600 pairs (2 skipped), run did "
                       "not end cleanly"));
    shown(summary, key2, false, buf, sizeof(buf));
    assert(strncmp(buf, "Off (last run: Generating", 25) == 0);

    /* Another build, another attempt, or no summary: stale, never current. */
    char other[256];
    snprintf(other, sizeof(other), O2N_RUN_ID_FMT, "aaaaaaaaaaaaaaaa", "0000001a2b3c4d5e");
    shown(other, key2, true, buf, sizeof(buf));
    assert(strstr(buf, "stale: the status is from an earlier run"));
    snprintf(other, sizeof(other), O2N_RUN_ID_FMT, "89916d97022e056f", "00000099aaaaaaaa");
    shown(other, key2, true, buf, sizeof(buf));
    assert(strstr(buf, "stale: the status is from an earlier run"));
    shown("", key2, true, buf, sizeof(buf));
    assert(strstr(buf, "stale"));
    shown("", key2, false, buf, sizeof(buf));
    assert(strcmp(buf, "Off") == 0);

    /* The cache was replaced or removed after the run: stale. */
    shown(summary, key, true, buf, sizeof(buf));
    assert(strstr(buf, "stale: the cache changed"));
    shown(summary, "", true, buf, sizeof(buf));
    assert(strstr(buf, "stale: the cache changed"));

    /* A fallback keeps its reason; a reason cannot break the file. */
    runtime_writes(O2N_LSFG_STATE_FALLBACK, "a dispatch's bindings\nstate=generating",
                   "89916d97022e056f", "0000001a2b3c4d5e", key2, 40, 12, false);
    shown(summary, key2, true, buf, sizeof(buf));
    assert(strstr(buf, "Last run: Fallback (a dispatch's bindings?state=generating) | 12 "
                       "generated / 40 pairs (28 skipped)"));

    /* A cache that was missing at run time matches a still-missing cache. */
    runtime_writes(O2N_LSFG_STATE_FALLBACK, "cannot load shaders", "89916d97022e056f",
                   "0000001a2b3c4d5e", "", 0, 0, false);
    shown(summary, "", true, buf, sizeof(buf));
    assert(strstr(buf, "Last run: Fallback (cannot load shaders)"));

    /* A record without its run (as the previous format wrote it) is ignored. */
    put(O2N_LSFG_STATUS_FILE, "state=generating\npairs=3\ngenerated=1\n", 36);
    shown(summary, key2, true, buf, sizeof(buf));
    assert(strcmp(buf, "Enabled, awaiting launch") == 0);

    remove(at(O2N_LSFG_STATUS_FILE));
    remove(at("manifest.bin"));
    printf("test_lsfg_status: PASS\n");
    return 0;
}
