#include <o2n/lsfg_status.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Printable ASCII only, one line: a value never breaks the file's format. */
static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0)
        return;
    size_t n = 0;
    for (; src && src[n] && n + 1 < cap; n++) {
        unsigned char c = (unsigned char)src[n];
        dst[n] = (c >= 0x20 && c < 0x7f) ? (char)c : '?';
    }
    dst[n] = '\0';
}

void o2n_lsfg_status_init(o2n_lsfg_status_t *st)
{
    if (!st)
        return;
    memset(st, 0, sizeof(*st));
    st->state = O2N_LSFG_STATE_OFF;
}

const char *o2n_lsfg_state_name(o2n_lsfg_state_t s)
{
    switch (s) {
    case O2N_LSFG_STATE_OFF: return "Off";
    case O2N_LSFG_STATE_ENABLED_AWAITING: return "Enabled, awaiting launch";
    case O2N_LSFG_STATE_WAITING: return "Waiting for eligible frames";
    case O2N_LSFG_STATE_GENERATING: return "Generating";
    case O2N_LSFG_STATE_FALLBACK: return "Fallback";
    }
    return "Unknown";
}

static const char *state_token(o2n_lsfg_state_t s)
{
    switch (s) {
    case O2N_LSFG_STATE_OFF: return "off";
    case O2N_LSFG_STATE_ENABLED_AWAITING: return "enabled_awaiting";
    case O2N_LSFG_STATE_WAITING: return "waiting";
    case O2N_LSFG_STATE_GENERATING: return "generating";
    case O2N_LSFG_STATE_FALLBACK: return "fallback";
    }
    return "off";
}

static bool parse_state(const char *val, o2n_lsfg_state_t *out)
{
    static const o2n_lsfg_state_t all[] = {
        O2N_LSFG_STATE_OFF, O2N_LSFG_STATE_ENABLED_AWAITING, O2N_LSFG_STATE_WAITING,
        O2N_LSFG_STATE_GENERATING, O2N_LSFG_STATE_FALLBACK,
    };
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        if (strcmp(val, state_token(all[i])) == 0) {
            *out = all[i];
            return true;
        }
    }
    return false;
}

void o2n_lsfg_status_fill(o2n_lsfg_status_t *st, o2n_lsfg_state_t state, const char *reason,
                          const char *build, const char *attempt, const char *cache_key,
                          uint64_t pairs, uint64_t generated, bool partial)
{
    o2n_lsfg_status_init(st);
    st->state = state;
    copy_str(st->reason, sizeof(st->reason), reason);
    copy_str(st->build_id, sizeof(st->build_id), build);
    copy_str(st->attempt, sizeof(st->attempt), attempt);
    copy_str(st->cache_key, sizeof(st->cache_key), cache_key);
    st->pairs = pairs;
    st->generated = generated;
    st->skipped = pairs >= generated ? pairs - generated : 0;
    st->partial = partial;
    st->valid = true;
}

bool o2n_lsfg_status_read(const char *path, o2n_lsfg_status_t *st)
{
    if (!path || !st)
        return false;
    o2n_lsfg_status_init(st);
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    char line[160];
    bool state = false;
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = '\0';
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = '\0';
        const char *k = line;
        const char *v = eq + 1;
        if (strcmp(k, "state") == 0) {
            state = parse_state(v, &st->state);
        } else if (strcmp(k, "reason") == 0) {
            copy_str(st->reason, sizeof(st->reason), v);
        } else if (strcmp(k, "build_id") == 0) {
            copy_str(st->build_id, sizeof(st->build_id), v);
        } else if (strcmp(k, "attempt") == 0) {
            copy_str(st->attempt, sizeof(st->attempt), v);
        } else if (strcmp(k, "cache_key") == 0) {
            copy_str(st->cache_key, sizeof(st->cache_key), v);
        } else if (strcmp(k, "pairs") == 0) {
            st->pairs = strtoull(v, NULL, 10);
        } else if (strcmp(k, "generated") == 0) {
            st->generated = strtoull(v, NULL, 10);
        } else if (strcmp(k, "skipped") == 0) {
            st->skipped = strtoull(v, NULL, 10);
        } else if (strcmp(k, "partial") == 0) {
            st->partial = (strcmp(v, "1") == 0);
        }
    }
    fclose(f);
    /* A record without its run is not evidence of anything. */
    st->valid = state && st->build_id[0] && st->attempt[0];
    return st->valid;
}

bool o2n_lsfg_status_write(const char *path, const o2n_lsfg_status_t *st)
{
    if (!path || !st)
        return false;
    FILE *f = fopen(path, "w");
    if (!f)
        return false;
    int n = fprintf(f,
                    "state=%s\n"
                    "reason=%s\n"
                    "build_id=%s\n"
                    "attempt=%s\n"
                    "cache_key=%s\n"
                    "pairs=%llu\n"
                    "generated=%llu\n"
                    "skipped=%llu\n"
                    "partial=%d\n",
                    state_token(st->state), st->reason, st->build_id, st->attempt, st->cache_key,
                    (unsigned long long)st->pairs, (unsigned long long)st->generated,
                    (unsigned long long)st->skipped, st->partial ? 1 : 0);
    return (fclose(f) == 0) && n > 0;
}

bool o2n_lsfg_run_ids(const char *summary, char *build, size_t build_cap, char *attempt,
                      size_t attempt_cap)
{
    if (build_cap)
        build[0] = '\0';
    if (attempt_cap)
        attempt[0] = '\0';
    if (!summary)
        return false;
    /* The last run line wins (the file ends with it). */
    const char *line = NULL;
    for (const char *p = summary; (p = strstr(p, "Build ")); p++) {
        if (p == summary || p[-1] == '\n')
            line = p;
    }
    if (!line)
        return false;
    char b[64], a[64];
    if (sscanf(line, "Build %63s attempt %63s", b, a) != 2)
        return false;
    copy_str(build, build_cap, b);
    copy_str(attempt, attempt_cap, a);
    return build[0] && attempt[0];
}

bool o2n_lsfg_cache_key(const char *dir, char *out, size_t out_cap)
{
    if (out_cap)
        out[0] = '\0';
    char path[512];
    if (!dir || snprintf(path, sizeof(path), "%s/manifest.bin", dir) >= (int)sizeof(path))
        return false;
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    uint64_t h = 0xcbf29ce484222325ull, size = 0;
    unsigned char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        for (size_t i = 0; i < n; i++) {
            h = (h ^ buf[i]) * 0x100000001b3ull;
        }
        size += n;
    }
    bool ok = !ferror(f) && size > 0;
    fclose(f);
    if (!ok)
        return false;
    snprintf(out, out_cap, "m%llu-%016llx", (unsigned long long)size, (unsigned long long)h);
    return true;
}

static void counters(const o2n_lsfg_status_t *st, char *out, size_t cap)
{
    snprintf(out, cap, "%llu generated / %llu pairs (%llu skipped)%s",
             (unsigned long long)st->generated, (unsigned long long)st->pairs,
             (unsigned long long)st->skipped, st->partial ? ", run did not end cleanly" : "");
}

void o2n_lsfg_status_format(const o2n_lsfg_status_t *st, const char *run_build,
                            const char *run_attempt, const char *cache_key, bool frame_gen_on,
                            char *out, size_t out_cap)
{
    if (!out || out_cap == 0)
        return;
    bool valid = st && st->valid;
    /* Evidence counts only for the game's last run, as last-summary.txt
       names it; a missing summary binds nothing. */
    bool same_run = valid && run_build && run_attempt && run_build[0] && run_attempt[0] &&
                    strcmp(st->build_id, run_build) == 0 &&
                    strcmp(st->attempt, run_attempt) == 0;
    bool same_cache = valid && strcmp(st->cache_key, cache_key ? cache_key : "") == 0;
    char what[96];
    if (valid) {
        counters(st, what, sizeof(what));
    }
    if (!frame_gen_on) {
        if (same_run && same_cache) {
            snprintf(out, out_cap, "Off (last run: %s, %s)", o2n_lsfg_state_name(st->state),
                     what);
        } else {
            snprintf(out, out_cap, "Off");
        }
        return;
    }
    if (!valid) {
        snprintf(out, out_cap, "Enabled, awaiting launch");
        return;
    }
    if (!same_run) {
        snprintf(out, out_cap, "Enabled, awaiting launch (stale: the status is from an "
                               "earlier run)");
        return;
    }
    if (!same_cache) {
        snprintf(out, out_cap, "Enabled, awaiting launch (stale: the cache changed after the "
                               "last run)");
        return;
    }
    if (st->state == O2N_LSFG_STATE_FALLBACK && st->reason[0]) {
        snprintf(out, out_cap, "Last run: Fallback (%s) | %s", st->reason, what);
        return;
    }
    snprintf(out, out_cap, "Last run: %s | %s", o2n_lsfg_state_name(st->state), what);
}
