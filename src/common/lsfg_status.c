#include <o2n/lsfg_status.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0)
        return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t n = strlen(src);
    if (n >= cap)
        n = cap - 1;
    memcpy(dst, src, n);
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
    case O2N_LSFG_STATE_ENABLED_AWAITING: return "Enabled awaiting launch";
    case O2N_LSFG_STATE_WAITING: return "Waiting for eligible frames";
    case O2N_LSFG_STATE_GENERATING: return "Generating";
    case O2N_LSFG_STATE_FALLBACK: return "Fallback";
    }
    return "Unknown";
}

static o2n_lsfg_state_t parse_state(const char *val)
{
    if (strcmp(val, "enabled_awaiting") == 0) return O2N_LSFG_STATE_ENABLED_AWAITING;
    if (strcmp(val, "waiting") == 0) return O2N_LSFG_STATE_WAITING;
    if (strcmp(val, "generating") == 0) return O2N_LSFG_STATE_GENERATING;
    if (strcmp(val, "fallback") == 0) return O2N_LSFG_STATE_FALLBACK;
    return O2N_LSFG_STATE_OFF;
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

bool o2n_lsfg_status_read(const char *path, o2n_lsfg_status_t *st)
{
    if (!path || !st)
        return false;
    o2n_lsfg_status_init(st);
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    char line[256];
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
            st->state = parse_state(v);
            st->valid = true;
        } else if (strcmp(k, "reason") == 0) {
            copy_str(st->reason, sizeof(st->reason), v);
        } else if (strcmp(k, "build_id") == 0) {
            copy_str(st->build_id, sizeof(st->build_id), v);
        } else if (strcmp(k, "title_id") == 0) {
            copy_str(st->title_id, sizeof(st->title_id), v);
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
    return st->valid;
}

bool o2n_lsfg_status_write(const char *path, const o2n_lsfg_status_t *st)
{
    if (!path || !st)
        return false;
    FILE *f = fopen(path, "w");
    if (!f)
        return false;
    fprintf(f,
            "state=%s\n"
            "reason=%s\n"
            "build_id=%s\n"
            "title_id=%s\n"
            "cache_key=%s\n"
            "pairs=%llu\n"
            "generated=%llu\n"
            "skipped=%llu\n"
            "partial=%d\n",
            state_token(st->state),
            st->reason,
            st->build_id,
            st->title_id,
            st->cache_key,
            (unsigned long long)st->pairs,
            (unsigned long long)st->generated,
            (unsigned long long)st->skipped,
            st->partial ? 1 : 0);
    fclose(f);
    return true;
}

void o2n_lsfg_status_format(const o2n_lsfg_status_t *st,
                            const char *cur_build,
                            const char *cur_title,
                            bool frame_gen_on,
                            char *out,
                            size_t out_cap)
{
    if (!out || out_cap == 0)
        return;
    if (!frame_gen_on) {
        if (st && st->valid) {
            snprintf(out, out_cap, "Off (Last run: %s, %llu gen / %llu pairs%s)",
                     o2n_lsfg_state_name(st->state),
                     (unsigned long long)st->generated,
                     (unsigned long long)st->pairs,
                     st->partial ? ", partial" : "");
        } else {
            snprintf(out, out_cap, "Off");
        }
        return;
    }
    if (!st || !st->valid) {
        snprintf(out, out_cap, "Enabled awaiting launch");
        return;
    }
    bool stale = (cur_build && cur_build[0] && st->build_id[0] && strcmp(cur_build, st->build_id) != 0) ||
                 (cur_title && cur_title[0] && st->title_id[0] && strcmp(cur_title, st->title_id) != 0);
    if (stale) {
        snprintf(out, out_cap, "Enabled awaiting launch (previous build last run: %s, stale)",
                 o2n_lsfg_state_name(st->state));
        return;
    }
    if (st->state == O2N_LSFG_STATE_FALLBACK && st->reason[0]) {
        snprintf(out, out_cap, "Last run: Fallback (%s) | %llu gen / %llu pairs (%llu skipped)%s",
                 st->reason,
                 (unsigned long long)st->generated,
                 (unsigned long long)st->pairs,
                 (unsigned long long)st->skipped,
                 st->partial ? " | partial" : "");
        return;
    }
    snprintf(out, out_cap, "Last run: %s | %llu gen / %llu pairs (%llu skipped)%s",
             o2n_lsfg_state_name(st->state),
             (unsigned long long)st->generated,
             (unsigned long long)st->pairs,
             (unsigned long long)st->skipped,
             st->partial ? " | partial" : "");
}
