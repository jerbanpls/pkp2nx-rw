// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/*
 * settings.ini (the player's choices), game.ini (what the game's profile
 * gives) and the update file: reading, writing and the helpers that combine
 * them. The layout of every file is the one described in o2n/config.h and
 * config/settings.ini.example.
 *
 * Reading is lenient: a line that is not understood is skipped, a value that
 * is not valid leaves the earlier one (or the default) in place. game.ini
 * also notes the first bad line of each key family (the *_bad_line fields),
 * so the boot can refuse a profile it cannot trust.
 */
#include "o2n/config.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "o2n/bisect.h"
#include "o2n/upscale.h"
#include "o2n/util.h"

/* One line is read in pieces of at most this many bytes (the terminator
   included); a longer line therefore reads as several lines. LINE_BUF is the
   larger one, see each_line. */
#define LINE_BUF 640
#define UPDATE_LINE_BUF 256

const uint32_t o2n_texture_sizes[O2N_TEXTURE_SIZE_COUNT] = {2048, 1024, 512, 256, 128};

/* ---------------------------------------------------------------------- */
/* Names                                                                    */
/* ---------------------------------------------------------------------- */

static const char *const k_trace_names[] = {"off", "first", "all"};
static const char *const k_stop_names[] = {"selftest", "map", "run"};
static const char *const k_level_names[] = {"error", "info", "debug", "trace"};

/* (a number below 0 is a very large one here) */
static const char *name_of(const char *const *names, size_t count, int i)
{
    return (size_t)i < count ? names[i] : "?";
}

const char *o2n_trace_name(O2nTraceMode m)
{
    return name_of(k_trace_names, O2N_ARRAY_SIZE(k_trace_names), (int)m);
}

const char *o2n_stop_name(O2nBootStop s)
{
    return name_of(k_stop_names, O2N_ARRAY_SIZE(k_stop_names), (int)s);
}

const char *o2n_level_name(int level)
{
    return level == -1 ? "off" : name_of(k_level_names, O2N_ARRAY_SIZE(k_level_names), level);
}

/* Profile keys that are gone: the line is refused at boot, and the message
   says what took over. */
static const struct {
    const char *key;
    const char *why;
} k_gone_keys[] = {
    {"reclaim_own", "the runtime now hands back on its own what the game maps for itself"},
    {"gpu_compute_order", "the runtime no longer inserts those barriers"},
};
#define GONE_COUNT ((uint32_t)(sizeof k_gone_keys / sizeof k_gone_keys[0]))

const char *o2n_config_gone(uint32_t key, const char **why)
{
    if (key >= GONE_COUNT)
        key = 0;
    if (why)
        *why = k_gone_keys[key].why;
    return k_gone_keys[key].key;
}

/* ---------------------------------------------------------------------- */
/* Small parsers                                                            */
/* ---------------------------------------------------------------------- */

static bool is_ws(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool is_alnum(char c)
{
    return is_digit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

/* A whole number in any C base (0x.., 0.. octal, decimal), no junk after it. */
static bool parse_num(const char *s, uint32_t *out)
{
    if (!*s)
        return false;
    char *end;
    errno = 0;
    unsigned long v = strtoul(s, &end, 0);
    if (*end || errno || v > 0xffffffffu)
        return false;
    *out = (uint32_t)v;
    return true;
}

static bool parse_num_in(const char *s, uint32_t lo, uint32_t hi, uint32_t *out)
{
    uint32_t v;
    if (!parse_num(s, &v) || v < lo || v > hi)
        return false;
    *out = v;
    return true;
}

/* Plain decimal digits only. */
static bool parse_dec(const char *s, uint32_t *out)
{
    if (!is_digit(*s))
        return false;
    uint64_t v = 0;
    for (; *s; s++) {
        if (!is_digit(*s))
            return false;
        v = v * 10 + (uint32_t)(*s - '0');
        if (v > 0xffffffffu)
            return false;
    }
    *out = (uint32_t)v;
    return true;
}

static bool parse_onoff(const char *s, bool *out)
{
    if (!strcmp(s, "on"))
        *out = true;
    else if (!strcmp(s, "off"))
        *out = false;
    else
        return false;
    return true;
}

/* "<w>x<h>", each a decimal number without a sign, in
   lo..hi. */
static bool parse_size(const char *s, uint32_t lo, uint32_t hi, uint32_t *w, uint32_t *h)
{
    const char *x = strchr(s, 'x');
    if (!x || x == s || !x[1])
        return false;
    char a[12];
    size_t n = (size_t)(x - s);
    if (n >= sizeof a)
        return false;
    memcpy(a, s, n);
    a[n] = 0;
    uint32_t vw, vh;
    if (!parse_dec(a, &vw) || !parse_dec(x + 1, &vh))
        return false;
    if (vw < lo || vw > hi || vh < lo || vh > hi)
        return false;
    *w = vw;
    *h = vh;
    return true;
}

/* A date "YYYY-MM-DD" in 2000..2099 as yyyymmdd. */
bool o2n_parse_date(const char *v, uint32_t *out)
{
    if (strlen(v) != 10 || v[4] != '-' || v[7] != '-')
        return false;
    for (int i = 0; i < 10; i++) {
        if (i != 4 && i != 7 && !is_digit(v[i]))
            return false;
    }
    uint32_t y = (uint32_t)((v[0] - '0') * 1000 + (v[1] - '0') * 100 + (v[2] - '0') * 10 + (v[3] - '0'));
    uint32_t m = (uint32_t)((v[5] - '0') * 10 + (v[6] - '0'));
    uint32_t d = (uint32_t)((v[8] - '0') * 10 + (v[9] - '0'));
    if (y < 2000 || y > 2099 || m < 1 || m > 12 || d < 1)
        return false;
    static const uint8_t days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    uint32_t dim = days[m - 1];
    if (m == 2 && y % 4 == 0)
        dim = 29; /* 2000..2099: every fourth year is a leap year */
    if (d > dim)
        return false;
    *out = y * 10000 + m * 100 + d;
    return true;
}

/* An option name: letters, digits and '_', at most O2N_OPTION_NAME_MAX - 1
   bytes; one ':' with a part on each side makes it "<group>:<value>". */
static bool valid_option_name(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n >= O2N_OPTION_NAME_MAX)
        return false;
    int colons = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == ':') {
            if (i == 0 || i + 1 == n || colons++)
                return false;
        } else if (!is_alnum(s[i]) && s[i] != '_') {
            return false;
        }
    }
    return true;
}

size_t o2n_option_group_len(const char *name)
{
    const char *c = strchr(name, ':');
    return c ? (size_t)(c - name) : 0;
}

bool o2n_option_same_group(const char *a, const char *b)
{
    size_t i = 0;
    while (a[i] && a[i] == b[i] && a[i] != ':')
        i++;
    return i > 0 && a[i] == ':' && b[i] == ':';
}

/* The part of an option's name behind "<group>:", or NULL if it is not in that group. */
static const char *value_in_group(const char *name, const char *group)
{
    const size_t n = strlen(group);
    return n && !strncmp(name, group, n) && name[n] == ':' ? name + n + 1 : NULL;
}

/* ---------------------------------------------------------------------- */
/* Line reading                                                             */
/* ---------------------------------------------------------------------- */

/* Calls line_fn with each line of a file, or each piece of `piece` - 1 bytes of a longer
   one, until it says false. No file has no lines. */
static void each_line(const char *path, int piece, bool (*line_fn)(void *ctx, char *line), void *ctx)
{
    char buf[LINE_BUF];
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    while (fgets(buf, piece, f) && line_fn(ctx, buf))
        continue;
    fclose(f);
}

/* Splits one line read into buf into a key and a value (both trimmed). False
   for a blank line, a comment or a line without '='. */
static bool split_line(char *buf, char **key, char **val)
{
    size_t n = strlen(buf);
    while (n && is_ws(buf[n - 1]))
        buf[--n] = 0;
    char *p = buf;
    while (is_ws(*p))
        p++;
    if (!*p || *p == '#')
        return false;
    char *eq = strchr(p, '=');
    if (!eq)
        return false;
    char *k_end = eq;
    while (k_end > p && is_ws(k_end[-1]))
        k_end--;
    *k_end = 0;
    char *v = eq + 1;
    while (is_ws(*v))
        v++;
    *key = p;
    *val = v;
    return true;
}

/* Cuts the next space-separated word off *s (NUL-terminates it, moves *s to
   what follows after the blanks). NULL when there is none. */
static char *next_word(char **s)
{
    char *p = *s;
    while (*p == ' ' || *p == '\t')
        p++;
    if (!*p) {
        *s = p;
        return NULL;
    }
    char *w = p;
    while (*p && *p != ' ' && *p != '\t')
        p++;
    if (*p)
        *p++ = 0;
    while (*p == ' ' || *p == '\t')
        p++;
    *s = p;
    return w;
}

/* ---------------------------------------------------------------------- */
/* settings.ini                                                             */
/* ---------------------------------------------------------------------- */

void o2n_config_defaults(O2nConfig *cfg)
{
    /* What is not named is 0: off, empty, or not chosen. */
    *cfg = (O2nConfig){
        .version = O2N_CONFIG_VERSION,
        .log_level = -1,
        .boot_stop = O2N_STOP_RUN,
        .retry_stop = O2N_RETRY_STOP_DEFAULT,
        .system_language = true,
        .loading_screen = O2N_LOADING_DITTO,
        .fps_limit = 30,
        .docked_output = 720,
        .render_w = O2N_OUTPUT_WIDTH,
        .render_h = O2N_OUTPUT_HEIGHT,
        .dynamic = true,
        .floor_w = 640,
        .floor_h = 360,
        .cloud_time_port = 8080,
    };
}

const char *const o2n_loading_names[O2N_LOADING_CHOICES] = {"light", "dark", "ditto", "off"};

static int find_choice(const char *v, const char *const *names, int n)
{
    for (int i = 0; i < n; i++) {
        if (!strcmp(v, names[i]))
            return i;
    }
    return -1;
}

/* Finds the option choice `name`; its index, or -1. */
static int cfg_option_index(const O2nConfig *cfg, const char *name)
{
    for (uint32_t i = 0; i < cfg->option_count; i++) {
        if (!strcmp(cfg->option_name[i], name))
            return (int)i;
    }
    return -1;
}

bool o2n_config_set_option(O2nConfig *cfg, const char *name, bool on)
{
    if (!valid_option_name(name))
        return false;
    int i = cfg_option_index(cfg, name);
    if (i < 0) {
        if (cfg->option_count >= O2N_OPTION_MAX)
            return false;
        i = (int)cfg->option_count++;
        o2n_strlcpy(cfg->option_name[i], name, sizeof cfg->option_name[i]);
    }
    cfg->option_on[i] = on;
    return true;
}

static void settings_line(O2nConfig *cfg, const char *key, char *val)
{
    int c;
    bool b;
    uint32_t n, w, h;

    if (!strcmp(key, "log_level")) {
        if (!strcmp(val, "off"))
            cfg->log_level = -1;
        else if ((c = find_choice(val, k_level_names, 4)) >= 0)
            cfg->log_level = c;
    } else if (!strcmp(key, "svc_trace")) {
        if ((c = find_choice(val, k_trace_names, 3)) >= 0)
            cfg->svc_trace = (O2nTraceMode)c;
    } else if (!strcmp(key, "ipc_trace")) {
        if ((c = find_choice(val, k_trace_names, 3)) >= 0)
            cfg->ipc_trace = (O2nTraceMode)c;
    } else if (!strcmp(key, "boot_stop")) {
        if ((c = find_choice(val, k_stop_names, 3)) >= 0)
            cfg->boot_stop = (O2nBootStop)c;
    } else if (!strcmp(key, "retry_stop")) {
        if (!strcmp(val, "off"))
            cfg->retry_stop = 0;
        else if (parse_num_in(val, 0, O2N_RETRY_STOP_MAX, &n))
            cfg->retry_stop = n;
    } else if (!strcmp(key, "overlay")) {
        if (parse_onoff(val, &b))
            cfg->overlay = b;
    } else if (!strcmp(key, "video_capture")) {
        if (parse_onoff(val, &b))
            cfg->video_capture = b;
    } else if (!strcmp(key, "system_language")) {
        if (parse_onoff(val, &b))
            cfg->system_language = b;
    } else if (!strcmp(key, "loading_screen")) {
        if ((c = find_choice(val, o2n_loading_names, O2N_LOADING_CHOICES)) >= 0)
            cfg->loading_screen = (uint32_t)c;
    } else if (!strcmp(key, "fps_limit")) {
        if (!strcmp(val, "off"))
            cfg->fps_limit = 0;
        else if (parse_num_in(val, O2N_FPS_LIMIT_MIN, O2N_FPS_LIMIT_MAX, &n))
            cfg->fps_limit = n;
    } else if (!strcmp(key, "render")) {
        if (parse_size(val, 16, 4096, &w, &h)) {
            cfg->render_w = (uint16_t)w;
            cfg->render_h = (uint16_t)h;
            cfg->render_set = true;
        }
    } else if (!strcmp(key, "upscaling")) {
        if (!strcmp(val, "none")) {
            cfg->upscaling[0] = 0;
            cfg->upscaling_set = true;
        } else if (*val && strlen(val) < sizeof cfg->upscaling) {
            bool ok = true;
            for (const char *p = val; *p; p++) {
                if (!is_alnum(*p) && *p != '_')
                    ok = false;
            }
            if (ok) {
                o2n_strlcpy(cfg->upscaling, val, sizeof cfg->upscaling);
                cfg->upscaling_set = true;
            }
        }
    } else if (!strcmp(key, "dynamic")) {
        if (parse_onoff(val, &b)) {
            cfg->dynamic = b;
            cfg->dynamic_set = true;
        }
    } else if (!strcmp(key, "dynamic_floor")) {
        if (parse_size(val, 16, 4096, &w, &h)) {
            cfg->floor_w = (uint16_t)w;
            cfg->floor_h = (uint16_t)h;
            cfg->floor_set = true;
        }
    } else if (!strcmp(key, "texture_size")) {
        if (!strcmp(val, "full")) {
            cfg->texture_size = 0;
            cfg->texture_size_set = true;
        } else {
            for (uint32_t i = 0; i < O2N_TEXTURE_SIZE_COUNT; i++) {
                char name[8];
                o2n_snprintf(name, sizeof name, "%u", (unsigned)o2n_texture_sizes[i]);
                if (!strcmp(val, name)) {
                    cfg->texture_size = o2n_texture_sizes[i];
                    cfg->texture_size_set = true;
                }
            }
        }
    } else if (!strcmp(key, "ram_compression")) {
        if (parse_onoff(val, &b)) {
            cfg->ram_compression = b;
            cfg->ram_compression_set = true;
        }
    } else if (!strcmp(key, "romfs_read_ahead")) {
        if (parse_onoff(val, &b))
            cfg->romfs_read_ahead = b;
    } else if (!strcmp(key, "gpu_pool_premap")) {
        if (parse_onoff(val, &b))
            cfg->gpu_pool_premap = b;
    } else if (!strcmp(key, "frame_gen")) {
        if (parse_onoff(val, &b))
            cfg->frame_gen = b;
    } else if (!strcmp(key, "fourth_core")) {
        static const char *const names[] = {"off", "on", "service"};
        if ((c = find_choice(val, names, 3)) >= 0) {
            cfg->fourth_core = (uint32_t)c;
            cfg->fourth_core_set = true;
        }
    } else if (!strcmp(key, "online_events")) {
        if (parse_onoff(val, &b)) {
            cfg->online_events = b;
            cfg->online_events_set = true;
        }
    } else if (!strcmp(key, "clock_date")) {
        if (!strcmp(val, "real"))
            cfg->clock_date = 0;
        else if (o2n_parse_date(val, &n))
            cfg->clock_date = n;
    } else if (!strcmp(key, "docked_output")) {
        if (!strcmp(val, "720"))
            cfg->docked_output = 720;
        else if (!strcmp(val, "1080"))
            cfg->docked_output = 1080;
    } else if (!strcmp(key, "cloud_host")) {
        if (strlen(val) < sizeof cfg->cloud_host)
            o2n_strlcpy(cfg->cloud_host, val, sizeof cfg->cloud_host);
    } else if (!strcmp(key, "cloud_time_port")) {
        if (parse_num_in(val, 1, 65535, &n))
            cfg->cloud_time_port = (uint16_t)n;
    } else if (!strcmp(key, "diagnostics")) {
        if (parse_onoff(val, &b))
            cfg->diagnostics = b;
    } else if (!strcmp(key, "draw_timing")) {
        if (parse_onoff(val, &b))
            cfg->draw_timing = b;
    } else if (!strcmp(key, "gpu_timing")) {
        if (!strcmp(val, "auto"))
            cfg->gpu_timing = 0;
        else if (!strcmp(val, "on"))
            cfg->gpu_timing = 1;
        else if (!strcmp(val, "off"))
            cfg->gpu_timing = 2;
    } else if (!strcmp(key, "draw_dump_sticks")) {
        if (parse_onoff(val, &b))
            cfg->draw_dump_sticks = b;
    } else if (!strcmp(key, "option")) {
        char *rest = val;
        char *name = next_word(&rest);
        char *state = next_word(&rest);
        if (name && state && !*rest && parse_onoff(state, &b))
            o2n_config_set_option(cfg, name, b);
    }
}

static bool settings_file_line(void *cfg, char *line)
{
    char *key, *val;
    if (split_line(line, &key, &val))
        settings_line(cfg, key, val);
    return true;
}

bool o2n_config_load(O2nConfig *cfg, const char *path)
{
    o2n_config_defaults(cfg);
    each_line(path, LINE_BUF, settings_file_line, cfg);
    return true;
}

/* On the host, writes through a fresh "<path>.tmp.N"
   (N counts up past leftovers of an earlier, interrupted save), then renamed
   over path. */
static bool write_settings_file(const char *path, const char *text, size_t len)
{
#ifdef __SWITCH__
    /* The SD filesystem cannot rename a file over an existing destination.
       Save through the opened destination on this platform. */
    FILE *f = fopen(path, "wb");
    if (!f)
        return false;
    bool ok = fwrite(text, 1, len, f) == len;
    ok = (fflush(f) == 0) && ok && !ferror(f);
    return (fclose(f) == 0) && ok;
#else
    char tmp[O2N_PATH_MAX + 32];
    FILE *f = NULL;
    for (unsigned n = 0; n < 1000000u; n++) {
        if (o2n_snprintf(tmp, sizeof tmp, "%s.tmp.%u", path, n) >= (int)sizeof tmp)
            return false;
        f = fopen(tmp, "wbx");
        if (f)
            break;
        if (errno != EEXIST)
            return false;
    }
    if (!f)
        return false;
    bool ok = fwrite(text, 1, len, f) == len;
    ok = (fflush(f) == 0) && ok && !ferror(f);
    ok = (fclose(f) == 0) && ok;
    if (ok && rename(tmp, path) != 0)
        ok = false;
    if (!ok)
        remove(tmp);
    return ok;
#endif
}

/* A growing text buffer for what a save writes (a settings file is well under
   a few KiB; the cap only guards the arithmetic). */
typedef struct {
    char *p;
    size_t len, cap;
    bool bad;
} Out;

static void out_add(Out *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void out_add(Out *o, const char *fmt, ...)
{
    if (o->bad)
        return;
    char line[512];
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line, fmt, ap);
    __builtin_va_end(ap);
    if (n < 0 || (size_t)n >= sizeof line) {
        o->bad = true;
        return;
    }
    if (o->len + (size_t)n + 1 > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 2048;
        while (cap < o->len + (size_t)n + 1)
            cap *= 2;
        char *p = realloc(o->p, cap);
        if (!p) {
            o->bad = true;
            return;
        }
        o->p = p;
        o->cap = cap;
    }
    memcpy(o->p + o->len, line, (size_t)n + 1);
    o->len += (size_t)n;
}

static const char *onoff(bool v)
{
    return v ? "on" : "off";
}

bool o2n_config_save(const O2nConfig *cfg, const char *path)
{
    Out o = {0};
    out_add(&o, "# PKP2NX game settings. Written by the settings app.\n");
    out_add(&o, "version = %d\n", O2N_CONFIG_VERSION);
    out_add(&o, "log_level = %s\n", o2n_level_name(cfg->log_level));
    out_add(&o, "svc_trace = %s\n", o2n_trace_name(cfg->svc_trace));
    out_add(&o, "ipc_trace = %s\n", o2n_trace_name(cfg->ipc_trace));
    out_add(&o, "boot_stop = %s\n", o2n_stop_name(cfg->boot_stop));
    if (cfg->retry_stop)
        out_add(&o, "retry_stop = %u\n", (unsigned)cfg->retry_stop);
    else
        out_add(&o, "retry_stop = off\n");
    out_add(&o, "overlay = %s\n", onoff(cfg->overlay));
    out_add(&o, "video_capture = %s\n", onoff(cfg->video_capture));
    out_add(&o, "system_language = %s\n", onoff(cfg->system_language));
    out_add(&o, "loading_screen = %s\n",
            o2n_loading_names[cfg->loading_screen < O2N_LOADING_CHOICES ? cfg->loading_screen : 0]);
    out_add(&o, "render = %ux%u\n", (unsigned)cfg->render_w, (unsigned)cfg->render_h);
    out_add(&o, "upscaling = %s\n", cfg->upscaling[0] ? cfg->upscaling : "none");
    out_add(&o, "dynamic = %s\n", onoff(cfg->dynamic));
    out_add(&o, "dynamic_floor = %ux%u\n", (unsigned)cfg->floor_w, (unsigned)cfg->floor_h);
    if (cfg->texture_size)
        out_add(&o, "texture_size = %u\n", (unsigned)cfg->texture_size);
    else
        out_add(&o, "texture_size = full\n");
    out_add(&o, "ram_compression = %s\n", onoff(cfg->ram_compression));
    out_add(&o, "romfs_read_ahead = %s\n", onoff(cfg->romfs_read_ahead));
    out_add(&o, "gpu_pool_premap = %s\n", onoff(cfg->gpu_pool_premap));
    out_add(&o, "frame_gen = %s\n", onoff(cfg->frame_gen));
    out_add(&o, "fourth_core = %s\n",
            cfg->fourth_core == 2 ? "service" : cfg->fourth_core == 1 ? "on" : "off");
    out_add(&o, "online_events = %s\n", onoff(cfg->online_events));
    if (cfg->cloud_host[0]) {
        out_add(&o, "cloud_host = %s\n", cfg->cloud_host);
        if (cfg->cloud_time_port != 8080)
            out_add(&o, "cloud_time_port = %u\n", (unsigned)cfg->cloud_time_port);
    }
    if (cfg->clock_date)
        out_add(&o, "clock_date = %04u-%02u-%02u\n", (unsigned)(cfg->clock_date / 10000),
                (unsigned)(cfg->clock_date / 100 % 100), (unsigned)(cfg->clock_date % 100));
    else
        out_add(&o, "clock_date = real\n");
    if (cfg->docked_output == 1080)
        out_add(&o, "docked_output = 1080\n");
    if (cfg->fps_limit)
        out_add(&o, "fps_limit = %u\n", (unsigned)cfg->fps_limit);
    else
        out_add(&o, "fps_limit = off\n");
    out_add(&o, "diagnostics = %s\n", onoff(cfg->diagnostics));
    out_add(&o, "draw_timing = %s\n", onoff(cfg->draw_timing));
    out_add(&o, "draw_dump_sticks = %s\n", onoff(cfg->draw_dump_sticks));
    if (cfg->gpu_timing == 1)
        out_add(&o, "gpu_timing = on\n");
    else if (cfg->gpu_timing == 2)
        out_add(&o, "gpu_timing = off\n");
    for (uint32_t i = 0; i < cfg->option_count && i < O2N_OPTION_MAX; i++)
        out_add(&o, "option = %s %s\n", cfg->option_name[i], onoff(cfg->option_on[i]));
    bool ok = !o.bad && write_settings_file(path, o.p, o.len);
    free(o.p);
    return ok;
}

/* ---------------------------------------------------------------------- */
/* The update file                                                          */
/* ---------------------------------------------------------------------- */

static bool update_file_line(void *ctx, char *line)
{
    static const char url_key[] = "update_url=";
    O2nUpdateConfig *out = ctx;
    line[strcspn(line, "\r\n")] = 0;
    if (!line[0])
        return true;
    if (!strncmp(line, url_key, sizeof url_key - 1)) {
        const char *url = line + sizeof url_key - 1;
        if (strlen(url) < sizeof out->url) {
            o2n_strlcpy(out->url, url, sizeof out->url);
            return true;
        }
    }
    out->enabled = !strcmp(line, "updates=on");
    /* Anything else: updates stay off, and the rest is not read. */
    return out->enabled || !strcmp(line, "updates=off");
}

void o2n_update_load(O2nUpdateConfig *out, const char *path)
{
    memset(out, 0, sizeof *out);
    each_line(path, UPDATE_LINE_BUF, update_file_line, out);
}

bool o2n_update_save(const O2nUpdateConfig *cfg, const char *path)
{
    char text[sizeof cfg->url + 64];
    int n = o2n_snprintf(text, sizeof text, "update_url=%s\nupdates=%s\n", cfg->url,
                         cfg->enabled ? "on" : "off");
    if (n < 0 || (size_t)n >= sizeof text)
        return false;
    return write_settings_file(path, text, (size_t)n);
}

/* ---------------------------------------------------------------------- */
/* game.ini                                                                 */
/* ---------------------------------------------------------------------- */

/* Where the parsing is: the profile being filled in and the 1-based number of
   the line being read. */
typedef struct {
    O2nGameInfo *gi;
    uint32_t line;
    uint32_t keep_line; /* the first present_gate_keep line, 0 if none */
} Reader;

#define MARK_BAD(r, field)         \
    do {                           \
        if (!(r)->gi->field)       \
            (r)->gi->field = (r)->line; \
    } while (0)

/* The keys that are one value out of a short list of words, or a number in a
   range, are described by a row of this table. */
enum { KIND_WORDS, KIND_RANGE, KIND_EVEN, KIND_POW2, KIND_ONOFF, KIND_ONOFF_OR_OFF };

typedef struct {
    const char *key;
    uint8_t kind;
    uint8_t size;      /* bytes of the field: 1, 4 */
    uint32_t off;      /* where the field is in O2nGameInfo */
    uint32_t bad_off;  /* the *_bad_line field; 0 for none */
    uint32_t lo, hi;   /* KIND_RANGE, KIND_POW2: the numbers allowed */
    const char *words; /* KIND_WORDS: the words, '|' between; the value is
                          the index unless `vals` is set */
    const uint8_t *vals;
} Plain;

#define F(f) (uint32_t)offsetof(O2nGameInfo, f)
#define BAD(f) (uint32_t)offsetof(O2nGameInfo, f)

static const uint8_t v_l2wait[] = {0, 1, 3};

static const Plain k_plain[] = {
    /* memory (mem_bad_line) */
    {"memory", KIND_WORDS, 4, F(memory), BAD(mem_bad_line), 0, 0, "lazy|real", NULL},
    {"lazy_heap_mib", KIND_EVEN, 4, F(lazy_heap_mib), BAD(mem_bad_line), O2N_LAZY_HEAP_MIB_MIN,
     O2N_LAZY_HEAP_MIB_MAX, NULL, NULL},
    {"lazy_chunk_kib", KIND_POW2, 4, F(lazy_chunk_kib), BAD(mem_bad_line), 4, 2048, NULL, NULL},
    {"lazy_alias", KIND_ONOFF, 1, F(lazy_alias), BAD(mem_bad_line), 0, 0, NULL, NULL},
    {"zram_pools", KIND_ONOFF, 1, F(zram_pools), BAD(mem_bad_line), 0, 0, NULL, NULL},
    {"gpu_map_headroom_mib", KIND_RANGE, 4, F(map_headroom_mib), BAD(mem_bad_line), 0, 1024, NULL,
     NULL},
    {"gpu_map_quick", KIND_ONOFF_OR_OFF, 1, F(map_quick), BAD(mem_bad_line), 0, 0, NULL, NULL},
    {"zram_hot_backoff", KIND_ONOFF_OR_OFF, 1, F(zram_hot_backoff), BAD(mem_bad_line), 0, 0, NULL, NULL},
    {"shader_prefetch_mib", KIND_RANGE, 4, F(shader_prefetch_mib), BAD(mem_bad_line), 0, 64, NULL,
     NULL},
    {"reclaim_urgent_below_mib", KIND_RANGE, 4, F(reclaim_urgent_below_mib), BAD(mem_bad_line), 0,
     1024, NULL, NULL},
    {"memory_wait_wake", KIND_ONOFF_OR_OFF, 1, F(memory_wait_wake), BAD(mem_bad_line), 0, 0, NULL, NULL},
    {"ram_compression", KIND_ONOFF_OR_OFF, 1, F(ram_compression), BAD(mem_bad_line), 0, 0, NULL, NULL},
    /* the rest, each with its own bad line */
    {"handheld_clocks", KIND_WORDS, 4, F(handheld_clocks), BAD(clocks_bad_line), 0, 0,
     "retail|memory_1600|system", NULL},
    {"gpu_barrier_l2", KIND_WORDS, 4, F(barrier_l2), BAD(barrier_l2_bad_line), 0, 0,
     "off|on|alternate", NULL},
    {"gpu_bind_cache", KIND_WORDS, 4, F(bind_cache), BAD(bind_cache_bad_line), 0, 0,
     "off|on|alternate", NULL},
    {"gpu_gs_fold", KIND_WORDS, 4, F(gs_fold), BAD(gs_fold_bad_line), 0, 0, "off|on|alternate",
     NULL},
    {"lock_spin", KIND_WORDS, 4, F(lock_spin), BAD(lock_spin_bad_line), 0, 0, "off|on|alternate",
     NULL},
    {"nvn_command_ask", KIND_WORDS, 4, F(nvn_command_ask), BAD(nvn_command_ask_bad_line), 0, 0,
     "driver|remember|spill|alternate", NULL},
    {"present_pacing", KIND_ONOFF, 1, F(present_pacing), BAD(present_pacing_bad_line), 0, 0, NULL,
     NULL},
    {"gpu_clear_skip", KIND_WORDS, 4, F(clear_skip), BAD(clear_skip_bad_line), 0, 0,
     "on|off|alternate", NULL},
    {"gpu_sync_ahead", KIND_WORDS, 4, F(sync_ahead), BAD(sync_ahead_bad_line), 0, 0,
     "off|on|alternate", NULL},
    {"gpu_frame_ahead", KIND_WORDS, 4, F(frame_ahead), BAD(frame_ahead_bad_line), 0, 0,
     "off|on|alternate", NULL},
    {"gpu_render_condition", KIND_WORDS, 4, F(render_cond), BAD(render_cond_bad_line), 0, 0,
     "on|off|alternate", NULL},
    {"gpu_tiled_cache", KIND_WORDS, 4, F(tiled_cache), BAD(tiled_cache_bad_line), 0, 0,
     "off|on|alternate", NULL},
    {"gpu_cached_pools", KIND_WORDS, 4, F(cached_pools), BAD(cached_pools_bad_line), 0, 0,
     "uncached|cached", NULL},
    {"gpu_uncached_pools", KIND_WORDS, 4, F(uncached_pools), BAD(uncached_pools_bad_line), 0, 0,
     "uncached|cached", NULL},
    {"gpu_ordered_dither", KIND_WORDS, 4, F(dither), BAD(dither_bad_line), 0, 0, "keep|flat",
     NULL},
    {"gpu_timestamps", KIND_WORDS, 4, F(timestamps), BAD(timestamps_bad_line), 0, 0, "ns|raw",
     NULL},
    {"gpu_marks", KIND_WORDS, 4, F(marks), BAD(marks_bad_line), 0, 0, "off|on", NULL},
    {"fourth_core", KIND_WORDS, 4, F(fourth_core), BAD(fourth_core_bad_line), 0, 0,
     "off|on|service", NULL},
    {"online_events", KIND_ONOFF_OR_OFF, 1, F(online_events), BAD(events_bad_line), 0, 0, NULL, NULL},
    {"gpu_readback", KIND_WORDS, 4, F(readback), BAD(readback_bad_line), 0, 0, "off|on", NULL},
    {"gpu_passthrough_test", KIND_WORDS, 4, F(passthrough_test), BAD(passthrough_test_bad_line),
     0, 0, "off|on", NULL},
    {"zalias_probe", KIND_WORDS, 4, F(zalias_probe), BAD(zalias_probe_bad_line), 0, 0, "off|on",
     NULL},
    {"gpu_present_wait", KIND_WORDS, 4, F(present_wait), BAD(present_wait_bad_line), 0, 0,
     "service|game", NULL},
    {"gpu_serialize", KIND_WORDS, 4, F(serialize), BAD(serialize_bad_line), 0, 0,
     "off|lists|calls|queues|kick|own", NULL},
    {"gpu_zcull", KIND_WORDS, 4, F(zcull), BAD(zcull_bad_line), 0, 0, "all|main|off", NULL},
    {"gpu_target_barrier", KIND_WORDS, 4, F(target_barrier), BAD(target_barrier_bad_line), 0, 0,
     "on|off|alternate", NULL},
    {"gpu_l2_wait", KIND_WORDS, 4, F(l2_wait), BAD(l2_wait_bad_line), 0, 0, "off|barriers|lists",
     v_l2wait},
    {"gpu_list_split", KIND_WORDS, 4, F(list_split_off), BAD(list_split_bad_line), 0, 0,
     "on|off", NULL},
    {"gpu_kick_split", KIND_WORDS, 4, F(kick_split_on), BAD(kick_split_bad_line), 0, 0,
     "off|on", NULL},
    {"gpu_dry_fence", KIND_WORDS, 4, F(dry_fence_off), BAD(dry_fence_bad_line), 0, 0, "on|off",
     NULL},
    {"gpu_replay_rare", KIND_WORDS, 4, F(replay_rare_off), BAD(replay_rare_bad_line), 0, 0,
     "on|off", NULL},
    {"gpu_async_submit", KIND_WORDS, 4, F(async_submit_off), BAD(async_submit_bad_line), 0, 0,
     "on|off", NULL},
    {"caller_priority", KIND_WORDS, 4, F(caller_prio_own), BAD(caller_prio_bad_line), 0, 0,
     "current|own", NULL},
    {"dynamic", KIND_WORDS, 1, F(dynamic_off), BAD(dynamic_bad_line), 0, 0, "on|off", NULL},
    {"vibration_gain", KIND_RANGE, 4, F(vibration_gain), 0, 10, 1000, NULL, NULL},
};

static void store(void *field, uint8_t size, uint32_t v)
{
    if (size == 1)
        *(uint8_t *)field = (uint8_t)v;
    else
        *(uint32_t *)field = v;
}

/* Finds `v` among the '|'-separated words of `list`; its index or -1. */
static int word_index(const char *v, const char *list)
{
    size_t n = strlen(v);
    int idx = 0;
    while (*list) {
        const char *bar = strchr(list, '|');
        size_t len = bar ? (size_t)(bar - list) : strlen(list);
        if (len == n && !memcmp(list, v, n))
            return idx;
        if (!bar)
            break;
        list = bar + 1;
        idx++;
    }
    return -1;
}

static bool plain_line(Reader *r, const char *key, const char *val)
{
    for (size_t i = 0; i < sizeof k_plain / sizeof k_plain[0]; i++) {
        const Plain *p = &k_plain[i];
        if (strcmp(key, p->key))
            continue;
        uint32_t v = 0;
        bool ok = false;
        switch (p->kind) {
        case KIND_WORDS: {
            int idx = word_index(val, p->words);
            if (idx >= 0) {
                v = p->vals ? p->vals[idx] : (uint32_t)idx;
                ok = true;
            }
            break;
        }
        case KIND_RANGE:
            ok = parse_num_in(val, p->lo, p->hi, &v);
            break;
        case KIND_EVEN:
            ok = parse_num_in(val, p->lo, p->hi, &v) && !(v & 1);
            break;
        case KIND_POW2:
            ok = parse_num_in(val, p->lo, p->hi, &v) && !(v & (v - 1));
            break;
        case KIND_ONOFF:
        case KIND_ONOFF_OR_OFF: {
            bool b = false;
            ok = parse_onoff(val, &b);
            v = b;
            break;
        }
        }
        if (ok) {
            store((uint8_t *)r->gi + p->off, p->size, v);
        } else {
            if (p->kind == KIND_ONOFF_OR_OFF)
                store((uint8_t *)r->gi + p->off, p->size, 0);
            if (p->bad_off) {
                uint32_t *bad = (uint32_t *)((uint8_t *)r->gi + p->bad_off);
                if (!*bad)
                    *bad = r->line;
            }
        }
        return true;
    }
    return false;
}

/* The index of a declared option, or -1. */
static int gi_option_index(const O2nGameInfo *gi, const char *name)
{
    for (uint32_t i = 0; i < gi->option_count; i++) {
        if (!strcmp(gi->option[i].name, name))
            return (int)i;
    }
    return -1;
}

/* A leading "@<option>" word of `val`: the declared option's number + 1, 0 if
   there is none, -1 for a name that is not declared (or an empty one). The
   word is cut off val. */
static int take_option(const O2nGameInfo *gi, char **val)
{
    char *s = *val;
    if (*s != '@')
        return 0;
    char *w = next_word(&s);
    int idx = gi_option_index(gi, w + 1);
    if (!w[1] || idx < 0)
        return -1;
    *val = s;
    return idx + 1;
}

static void opt_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    char *rest = val;
    char *name = next_word(&rest);
    char *state = next_word(&rest);
    bool on = false;
    bool ok = name && state && *rest && strlen(rest) < O2N_OPTION_LABEL_MAX &&
              valid_option_name(name) && parse_onoff(state, &on) &&
              gi->option_count < O2N_OPTION_MAX && gi_option_index(gi, name) < 0;
    if (ok && on) {
        for (uint32_t i = 0; i < gi->option_count; i++) {
            if (gi->option[i].default_on && o2n_option_same_group(gi->option[i].name, name))
                ok = false;
        }
    }
    if (!ok) {
        MARK_BAD(r, option_bad_line);
        return;
    }
    O2nOption *o = &gi->option[gi->option_count++];
    o2n_strlcpy(o->name, name, sizeof o->name);
    o2n_strlcpy(o->label, rest, sizeof o->label);
    o->default_on = on;
    o->note[0] = 0;
}

static void note_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    char *rest = val;
    char *name = next_word(&rest);
    int idx = name ? gi_option_index(gi, name) : -1;
    if (idx < 0 || !*rest || strlen(rest) >= O2N_OPTION_NOTE_MAX || gi->option[idx].note[0]) {
        MARK_BAD(r, option_bad_line);
        return;
    }
    o2n_strlcpy(gi->option[idx].note, rest, sizeof gi->option[idx].note);
}

static void patch_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    int opt = take_option(gi, &val);
    if (opt < 0)
        MARK_BAD(r, option_bad_line);
    bool ok = false;
    if (opt >= 0 && gi->patch_count < O2N_PATCH_MAX) {
        O2nPatch *p = &gi->patch[gi->patch_count];
        if (o2n_patch_parse(val, p)) {
            p->option = (uint8_t)opt;
            gi->patch_count++;
            ok = true;
        }
    }
    if (!ok) {
        gi->patch_bad++;
        MARK_BAD(r, patch_bad_line);
    }
}

/* ---- scene lines ---- */

static bool is_movz(uint32_t w)
{
    return (w & 0x7f800000u) == 0x52800000u;
}

static bool is_movk(uint32_t w)
{
    return (w & 0x7f800000u) == 0x72800000u;
}

/* The 16-bit immediate's shift of a mov wide word, in 16-bit steps; false when
   a 32-bit form names a shift past 16. */
static bool mov_shift(uint32_t w, uint32_t *hw)
{
    *hw = (w >> 21) & 3u;
    return (w >> 31) || *hw < 2u;
}

static void scene_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    char *rest = val;
    char *mo = next_word(&rest);
    char *old_w = next_word(&rest);
    char *new_w = next_word(&rest);
    char *what = next_word(&rest);
    bool ok = what != NULL && gi->scene_site_count < O2N_SCENE_SITE_MAX;
    O2nSceneSite site;
    memset(&site, 0, sizeof site);
    if (ok) {
        char line[O2N_PATCH_MODULE_MAX + 128 + O2N_PATCH_NOTE_MAX + 16];
        o2n_snprintf(line, sizeof line, "%s %s %s %s", mo, old_w, new_w, rest);
        ok = o2n_patch_parse(line, &site.site);
    }
    if (ok) {
        const O2nPatch *p = &site.site;
        uint32_t w = p->new_word, hw = 0;
        bool plain = !p->branch;
        bool zero = plain && w == 0;
        bool mov = plain && (is_movz(w) || is_movk(w)) && mov_shift(w, &hw);
        /* "<what>[-<rank>/<ranks>]" */
        char kind[24];
        const char *dash = strchr(what, '-');
        size_t kn = dash ? (size_t)(dash - what) : strlen(what);
        if (kn >= sizeof kind) {
            ok = false;
        } else {
            memcpy(kind, what, kn);
            kind[kn] = 0;
        }
        if (ok && dash) {
            uint32_t a, b;
            const char *slash = strchr(dash + 1, '/');
            char num[12];
            if (!slash || slash == dash + 1 || (size_t)(slash - dash - 1) >= sizeof num) {
                ok = false;
            } else {
                memcpy(num, dash + 1, (size_t)(slash - dash - 1));
                num[slash - dash - 1] = 0;
                ok = parse_dec(num, &a) && parse_dec(slash + 1, &b) && b >= 1 &&
                     b <= O2N_SCENE_RANK_MAX && a <= b;
                if (ok) {
                    site.rank = (uint8_t)a;
                    site.ranks = (uint8_t)b;
                }
            }
        }
        bool sized = false; /* a handheld.* / docked.* value */
        if (ok) {
            if (!strcmp(kind, "fixed")) {
                site.mode = O2N_SCENE_FIXED;
            } else if (!strcmp(kind, "dyn")) {
                site.mode = O2N_SCENE_DYN;
            } else if (!strncmp(kind, "handheld.", 9) || !strncmp(kind, "docked.", 7)) {
                bool hh = kind[0] == 'h';
                const char *t = kind + (hh ? 9 : 7);
                site.mode = hh ? O2N_SCENE_HANDHELD : O2N_SCENE_DOCKED;
                if ((t[0] == 'w' || t[0] == 'h') && (!t[1] || (t[1] == 'f' && !t[2]))) {
                    site.height = t[0] == 'h';
                    site.as_float = t[1] == 'f';
                    sized = true;
                    if (site.as_float)
                        ok = zero || (is_movz(w) && plain && mov_shift(w, &hw) && hw == 1);
                    else
                        ok = zero || (plain && is_movz(w) && mov_shift(w, &hw) && hw == 0) ||
                             (plain && is_movk(w) && mov);
                } else {
                    ok = false;
                }
            } else if (!strcmp(kind, "fps") || !strcmp(kind, "fpsf")) {
                site.mode = O2N_SCENE_FPS;
                site.as_float = kind[3] == 'f';
                ok = zero || (is_movz(w) && plain && mov_shift(w, &hw) &&
                                    hw == (uint32_t)site.as_float);
            } else if (!strcmp(kind, "floor.lo") || !strcmp(kind, "floor.hi")) {
                site.mode = O2N_SCENE_FLOOR;
                site.half = kind[6] == 'h';
                ok = mov && hw == (uint32_t)site.half;
            } else if (!strcmp(kind, "live.lo") || !strcmp(kind, "live.hi")) {
                site.mode = O2N_SCENE_LIVE;
                site.half = kind[5] == 'h';
                ok = zero;
            } else if (!strcmp(kind, "interval")) {
                site.mode = O2N_SCENE_INTERVAL;
                ok = zero || (is_movz(w) && plain && mov_shift(w, &hw) && hw == 0);
            } else {
                ok = false;
            }
        }
        if (ok && dash && !sized)
            ok = false;
    }
    if (ok)
        gi->scene_site[gi->scene_site_count++] = site;
    else
        MARK_BAD(r, scene_bad_line);
}

/* ---- lines that hook an instruction of the game ---- */

/* "x<n>" (or "w<n>" when `w_ok`) with n in 0..15. */
static bool parse_reg(const char *s, bool w_ok, uint8_t *reg)
{
    if (!(s[0] == 'x' || (w_ok && s[0] == 'w')) || !is_digit(s[1]))
        return false;
    uint32_t n;
    if (!parse_dec(s + 1, &n) || n > 15)
        return false;
    *reg = (uint8_t)n;
    return true;
}

/* Fills `hook` from "<module>+0x<offset> 0x<word>" and `note`. `tail` is
   the rest of the line from the register on, of which `used` bytes are the
   register and "max<k>" words. */
static bool parse_hook(O2nPatch *hook, const char *where, const char *word, const char *tail,
                       size_t used)
{
    char line[O2N_PATCH_MODULE_MAX + 128 + LINE_BUF];
    o2n_snprintf(line, sizeof line, "%s %s %s", where, word, tail);
    if (!o2n_patch_parse_entry(line, hook))
        return false;
    /* The entry keeps what fits of the tail as its note; the register (and
       "max<k>") words at its start are not part of the note. */
    size_t kept = strlen(hook->note);
    if (used > kept)
        used = kept;
    memmove(hook->note, hook->note + used, kept - used + 1);
    return true;
}

/* A "max<k>" word after the register: k in 1..O2N_PGATE_KMAX, no leading zero. */
static bool parse_kmax(const char *w, uint8_t *kmax)
{
    uint32_t k;
    if (strncmp(w, "max", 3) || !parse_dec(w + 3, &k) || w[3] == '0' || k < 1 ||
        k > O2N_PGATE_KMAX)
        return false;
    *kmax = (uint8_t)k;
    return true;
}

static void gate_like_line(Reader *r, char *val, bool is_gate)
{
    O2nGameInfo *gi = r->gi;
    O2nPatch *hook = is_gate ? &gi->present_gate : &gi->frame_steps;
    uint8_t *reg = is_gate ? &gi->present_gate_reg : &gi->frame_steps_reg;
    uint8_t *kmax = is_gate ? &gi->present_gate_kmax : &gi->frame_steps_kmax;
    bool *has = is_gate ? &gi->has_present_gate : &gi->has_frame_steps;
    uint32_t *bad = is_gate ? &gi->present_gate_bad_line : &gi->frame_steps_bad_line;
    char *rest = val;
    char *where = next_word(&rest);
    char *word = next_word(&rest);
    char tail[LINE_BUF];
    o2n_strlcpy(tail, rest, sizeof tail);
    char *tail_start = rest;
    char *regw = next_word(&rest);
    uint8_t rg = 0, km = 0;
    bool ok = regw && !*has && parse_reg(regw, is_gate, &rg);
    if (ok && !strncmp(rest, "max", 3)) {
        char *m = next_word(&rest);
        ok = parse_kmax(m, &km);
    }
    O2nPatch tmp;
    memset(&tmp, 0, sizeof tmp);
    ok = ok && parse_hook(&tmp, where, word, tail, (size_t)(rest - tail_start));
    if (!ok) {
        if (!*bad)
            *bad = r->line;
        return;
    }
    *hook = tmp;
    *reg = rg;
    *kmax = km;
    *has = true;
}

/* "<digits>[.<digit>]" as tenths of a percent. */
static bool parse_tenths(const char *s, uint32_t *out)
{
    char whole[8];
    const char *dot = strchr(s, '.');
    size_t n = dot ? (size_t)(dot - s) : strlen(s);
    if (n == 0 || n >= sizeof whole)
        return false;
    memcpy(whole, s, n);
    whole[n] = 0;
    uint32_t w, frac = 0;
    if (!parse_dec(whole, &w))
        return false;
    if (dot) {
        if (!is_digit(dot[1]) || dot[2])
            return false;
        frac = (uint32_t)(dot[1] - '0');
    }
    *out = w * 10 + frac;
    return true;
}

/* "<percent>/<frames>" with the frames in 1..255. */
static bool parse_pct_frames(const char *s, uint32_t *tenths, uint8_t *frames)
{
    char pct[16];
    const char *slash = strchr(s, '/');
    if (!slash || (size_t)(slash - s) >= sizeof pct)
        return false;
    memcpy(pct, s, (size_t)(slash - s));
    pct[slash - s] = 0;
    uint32_t n;
    if (!parse_tenths(pct, tenths) || !parse_dec(slash + 1, &n) || n < 1 || n > 255)
        return false;
    *frames = (uint8_t)n;
    return true;
}

static void gpu_time_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    char *rest = val;
    char *where = next_word(&rest);
    char *word = next_word(&rest);
    char tail[LINE_BUF];
    o2n_strlcpy(tail, rest, sizeof tail);
    char *tail_start = rest;
    char *regw = next_word(&rest);
    uint8_t rg = 0, over_n = 0, under_n = 0;
    uint32_t over = 0, under = 0, hold = 0;
    bool with_hold = false;
    bool ok = regw && !gi->has_scene_gpu_time && parse_reg(regw, false, &rg);
    if (ok && !strncmp(rest, "over ", 5)) {
        char *kw = next_word(&rest);
        char *ov = next_word(&rest);
        char *kw2 = next_word(&rest);
        char *un = next_word(&rest);
        char *kw3 = next_word(&rest);
        char *ho = next_word(&rest);
        (void)kw;
        ok = ov && kw2 && un && kw3 && ho && !strcmp(kw2, "under") && !strcmp(kw3, "hold") &&
             parse_pct_frames(ov, &over, &over_n) && parse_pct_frames(un, &under, &under_n) &&
             parse_tenths(ho, &hold) && over <= 3000 && under >= 10 && hold > under && hold < over;
        with_hold = true;
    }
    O2nPatch tmp;
    memset(&tmp, 0, sizeof tmp);
    ok = ok && parse_hook(&tmp, where, word, tail, (size_t)(rest - tail_start));
    if (!ok) {
        MARK_BAD(r, scene_gpu_time_bad_line);
        return;
    }
    gi->scene_gpu_time = tmp;
    gi->scene_gpu_time_reg = rg;
    gi->has_scene_gpu_time = true;
    if (with_hold) {
        gi->scene_gpu_over = (uint16_t)over;
        gi->scene_gpu_under = (uint16_t)under;
        gi->scene_gpu_hold = (uint16_t)hold;
        gi->scene_gpu_over_n = over_n;
        gi->scene_gpu_under_n = under_n;
    }
}

/* ---- lists of keys ---- */

static bool hex16(const char *s, uint64_t *out)
{
    uint64_t v = 0;
    for (int i = 0; i < 16; i++) {
        char c = s[i];
        uint32_t d;
        if (c >= '0' && c <= '9')
            d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            d = (uint32_t)(c - 'A' + 10);
        else
            return false;
        v = v << 4 | d;
    }
    *out = v;
    return true;
}

/* A word that is exactly one 16-digit key. */
static bool take_key(char **rest, uint64_t *key)
{
    char *w = next_word(rest);
    return w && strlen(w) == 16 && hex16(w, key);
}

static void swap_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    int opt = take_option(gi, &val);
    O2nShaderSwap *s = &gi->shader_swap[gi->shader_swap_count < O2N_SHADER_SWAP_MAX ? gi->shader_swap_count : 0];
    uint64_t from, to;
    char *rest = val;
    bool ok = opt >= 0 && gi->shader_swap_count < O2N_SHADER_SWAP_MAX && take_key(&rest, &from) &&
              take_key(&rest, &to) && from != to;
    if (!ok) {
        MARK_BAD(r, shader_swap_bad_line);
        return;
    }
    s->from = from;
    s->to = to;
    s->option = (uint8_t)opt;
    gi->shader_swap_count++;
}

static void depth_off_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    int opt = take_option(gi, &val);
    uint64_t key;
    char *rest = val;
    bool ok = opt >= 0 && gi->shader_depth_off_count < O2N_SHADER_DEPTH_OFF_MAX &&
              take_key(&rest, &key);
    for (uint32_t i = 0; ok && i < gi->shader_depth_off_count; i++) {
        if (gi->shader_depth_off[i].key == key)
            ok = false;
    }
    if (!ok) {
        MARK_BAD(r, shader_depth_off_bad_line);
        return;
    }
    gi->shader_depth_off[gi->shader_depth_off_count].key = key;
    gi->shader_depth_off[gi->shader_depth_off_count].option = (uint8_t)opt;
    gi->shader_depth_off_count++;
}

static void max_aniso_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    int opt = take_option(gi, &val);
    uint32_t n;
    if (opt < 0 || !parse_dec(val, &n) || val[0] == '0' || (n != 1 && n != 2 && n != 4 && n != 8 && n != 16)) {
        MARK_BAD(r, max_aniso_bad_line);
        return;
    }
    if (opt)
        gi->max_aniso_opt[opt - 1] = (uint8_t)n;
    else
        gi->max_aniso = n;
}

static void fxaa_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    int opt = take_option(gi, &val);
    if (opt < 0 || strcmp(val, "on") || gi->scene_fxaa) {
        MARK_BAD(r, scene_fxaa_bad_line);
        return;
    }
    gi->scene_fxaa = true;
    gi->scene_fxaa_opt = (uint32_t)opt;
}

static void upscale_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    char *rest = val;
    char *group = next_word(&rest);
    char *plain = next_word(&rest);
    bool ok = group && !*rest && !gi->upscale_group[0] && strlen(group) < O2N_OPTION_NAME_MAX;
    if (ok) {
        for (const char *c = group; *c; c++) {
            if (!is_alnum(*c) && *c != '_')
                ok = false;
        }
    }
    bool member = false;
    for (uint32_t i = 0; ok && !member && i < gi->option_count; i++)
        member = value_in_group(gi->option[i].name, group) != NULL;
    char full[O2N_OPTION_NAME_MAX];
    if (ok && !member)
        ok = false;
    if (ok && plain) {
        o2n_snprintf(full, sizeof full, "%s:%s", group, plain);
        ok = strlen(group) + 1 + strlen(plain) < O2N_OPTION_NAME_MAX && gi_option_index(gi, full) >= 0;
    }
    if (!ok) {
        MARK_BAD(r, option_bad_line);
        return;
    }
    o2n_strlcpy(gi->upscale_group, group, sizeof gi->upscale_group);
    if (plain)
        o2n_strlcpy(gi->upscale_plain, full, sizeof gi->upscale_plain);
}

static void on_flag_line(Reader *r, char *val, bool *flag)
{
    if (!*flag && !strcmp(val, "on"))
        *flag = true;
    else
        MARK_BAD(r, option_bad_line);
}

/* A path inside the RomFS: names with one '/' between them, none of them "." or "..". */
static bool valid_hide_path(const char *s)
{
    size_t name = 0, dots = 0; /* bytes of the current name, and how many are dots */
    for (const char *p = s;; p++) {
        if (*p && *p != '/') {
            name++;
            dots += *p == '.';
            continue;
        }
        if (name <= 2 && dots == name) /* an empty one, too */
            return false;
        if (!*p)
            return p - s < O2N_ROMFS_HIDE_LEN;
        name = dots = 0;
    }
}

/* A language code as in "en-US": it begins with a letter. */
static bool valid_language(const char *s)
{
    size_t n = 0;
    while (is_alnum(s[n]) || (n && s[n] == '-'))
        n++;
    return n && !s[n] && !is_digit(s[0]) && n < sizeof((O2nGameInfo *)0)->language;
}

static void event_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    char *rest = val;
    char *a = next_word(&rest);
    char *b = next_word(&rest);
    uint32_t da, db;
    if (!a || !b || !*rest || strlen(rest) >= O2N_EVENT_LABEL_MAX || !o2n_parse_date(a, &da) ||
        !o2n_parse_date(b, &db) || da > db || gi->event_count >= O2N_EVENT_MAX) {
        MARK_BAD(r, events_bad_line);
        return;
    }
    gi->event_start[gi->event_count] = da;
    gi->event_end[gi->event_count] = db;
    o2n_strlcpy(gi->event_label[gi->event_count], rest, sizeof gi->event_label[0]);
    gi->event_count++;
}

/* A list of numbered slots filled by a parser that takes the whole value. */
#define LIST_LINE(r, val, arr, count, max, bad, call)  \
    do {                                               \
        if ((r)->gi->count < (max) && (call)) {        \
            (r)->gi->count++;                          \
        } else {                                       \
            MARK_BAD(r, bad);                          \
        }                                              \
    } while (0)

static bool parse_two_numbers(const char *v, uint32_t lo, uint32_t hi, uint32_t out[2])
{
    char buf[40];
    if (strlen(v) >= sizeof buf)
        return false;
    memcpy(buf, v, strlen(v) + 1);
    char *rest = buf;
    char *a = next_word(&rest);
    char *b = next_word(&rest);
    return a && b && !*rest && parse_dec(a, &out[0]) && parse_dec(b, &out[1]) && out[0] >= lo &&
           out[0] < out[1] && out[1] <= hi;
}

static void game_line(Reader *r, const char *key, char *val)
{
    O2nGameInfo *gi = r->gi;
    uint32_t n, w, h, two[2];
    uint64_t u;
    char *end;

    /* Repeated patch, code and scene lines dominate large profiles.
       Dispatch them before searching the single-value table. */
    if (!strcmp(key, "title_id")) {
        errno = 0;
        u = strtoull(val, &end, 0);
        if (*val && !*end && !errno && u != ~0ull)
            gi->title_id = u;
    } else if (!strcmp(key, "name")) {
        o2n_strlcpy(gi->name, val, sizeof gi->name);
    } else if (!strcmp(key, "patch")) {
        patch_line(r, val);
    } else if (!strcmp(key, "code")) {
        if (!o2n_code_parse(val, &gi->code))
            MARK_BAD(r, code_bad_line);
    } else if (!strcmp(key, "scene_size")) {
        scene_line(r, val);
    } else if (plain_line(r, key, val)) {
        /* handled by the table */
    } else if (!strcmp(key, "option")) {
        opt_line(r, val);
    } else if (!strcmp(key, "note")) {
        note_line(r, val);
    } else if (!strcmp(key, "size_step")) {
        char *x = strchr(val, 'x');
        char a[12];
        bool ok = x && x != val && (size_t)(x - val) < sizeof a && !gi->scene_step_w;
        if (ok) {
            memcpy(a, val, (size_t)(x - val));
            a[x - val] = 0;
            ok = parse_dec(a, &w) && parse_dec(x + 1, &h) && w >= 1 && w <= 512 && h >= 1 && h <= 512;
        }
        if (ok) {
            gi->scene_step_w = (uint16_t)w;
            gi->scene_step_h = (uint16_t)h;
        } else {
            MARK_BAD(r, scene_bad_line);
        }
    } else if (!strcmp(key, "scene_aim")) {
        if (!gi->scene_aim && parse_dec(val, &n) && n >= 50 && n <= 100)
            gi->scene_aim = (uint8_t)n;
        else
            MARK_BAD(r, scene_bad_line);
    } else if (!strcmp(key, "size")) {
        if (!gi->size_old_line)
            gi->size_old_line = r->line;
    } else if (!strcmp(key, "present_gate")) {
        gate_like_line(r, val, true);
    } else if (!strcmp(key, "frame_steps")) {
        gate_like_line(r, val, false);
    } else if (!strcmp(key, "scene_gpu_time")) {
        gpu_time_line(r, val);
    } else if (!strcmp(key, "present_gate_keep")) {
        if (!r->keep_line)
            r->keep_line = r->line;
        if (!*val || !o2n_bisect_add_keys(val, gi->present_gate_keep, &gi->present_gate_keep_n,
                                          O2N_PGATE_KEEP_MAX))
            MARK_BAD(r, present_gate_keep_bad_line);
    } else if (!strcmp(key, "shader_swap")) {
        swap_line(r, val);
    } else if (!strcmp(key, "shader_depth_off")) {
        depth_off_line(r, val);
    } else if (!strcmp(key, "gpu_max_anisotropy")) {
        max_aniso_line(r, val);
    } else if (!strcmp(key, "texture_size")) {
        static const char *const names[] = {"2048", "1024", "512", "256", "128"};
        if (!strcmp(val, "full"))
            gi->texture_size = 0;
        else {
            int i = find_choice(val, names, 5);
            if (i >= 0)
                gi->texture_size = o2n_texture_sizes[i];
            else
                MARK_BAD(r, texture_size_bad_line);
        }
    } else if (!strcmp(key, "render")) {
        if (parse_size(val, 16, 4096, &w, &h)) {
            gi->render_w = (uint16_t)w;
            gi->render_h = (uint16_t)h;
        } else {
            MARK_BAD(r, render_bad_line);
        }
    } else if (!strcmp(key, "dynamic_floor")) {
        if (parse_size(val, 16, 4096, &w, &h)) {
            gi->floor_w = (uint16_t)w;
            gi->floor_h = (uint16_t)h;
        } else {
            MARK_BAD(r, floor_bad_line);
        }
    } else if (!strcmp(key, "gpu_swapchain_images")) {
        static const char *const names[] = {"game", "2", "3", "4"};
        int i = find_choice(val, names, 4);
        if (i >= 0)
            gi->swapchain_images = i ? (uint32_t)(i + 1) : 0;
        else
            MARK_BAD(r, swapchain_images_bad_line);
    } else if (!strcmp(key, "nvn_command_min")) {
        static const uint32_t ok[] = {512, 1024, 2048, 4096, 8192, 16384};
        bool found = false;
        if (parse_dec(val, &n)) {
            for (size_t i = 0; i < 6; i++) {
                if (ok[i] == n && val[0] != '0')
                    found = true;
            }
        }
        if (found)
            gi->nvn_command_min = n;
        else
            MARK_BAD(r, nvn_command_min_bad_line);
    } else if (!strcmp(key, "nvn_discard_pool")) {
        if (val[0] != '0' && parse_dec(val, &n) && n >= 1 && n <= 7)
            gi->nvn_discard_pool = n;
        else
            MARK_BAD(r, nvn_discard_bad_line);
    } else if (!strcmp(key, "stall_samples")) {
        if (parse_two_numbers(val, 5, 3600, two)) {
            gi->stall_sample_s[0] = two[0];
            gi->stall_sample_s[1] = two[1];
        } else {
            MARK_BAD(r, stall_samples_bad_line);
        }
    } else if (!strcmp(key, "local_comm_id")) {
        u = strtoull(val, &end, 16);
        if (*val && !*end)
            gi->local_comm_id = u;
    } else if (!strcmp(key, "language")) {
        if (valid_language(val))
            o2n_strlcpy(gi->language, val, sizeof gi->language);
        else
            MARK_BAD(r, language_bad_line);
    } else if (!strcmp(key, "romfs_hide")) {
        if (gi->romfs_hide_count < O2N_ROMFS_HIDE_MAX && valid_hide_path(val))
            o2n_strlcpy(gi->romfs_hide[gi->romfs_hide_count++], val, sizeof gi->romfs_hide[0]);
        else
            MARK_BAD(r, romfs_hide_bad_line);
    } else if (!strcmp(key, "event")) {
        event_line(r, val);
    } else if (!strcmp(key, "stall_dump")) {
        LIST_LINE(r, val, stall_dump, stall_dump_count, O2N_PEEK_MAX, stall_dump_bad_line,
                  o2n_peek_parse(val, &gi->stall_dump[gi->stall_dump_count]));
    } else if (!strcmp(key, "game_log")) {
        LIST_LINE(r, val, game_log, game_log_count, O2N_GAME_LOG_MAX, game_log_bad_line,
                  o2n_patch_parse_entry(val, &gi->game_log[gi->game_log_count]));
    } else if (!strcmp(key, "probe")) {
        LIST_LINE(r, val, probe, probe_count, O2N_PROBE_MAX, probe_bad_line,
                  o2n_patch_parse_entry(val, &gi->probe[gi->probe_count]));
    } else if (!strcmp(key, "probe_if")) {
        LIST_LINE(r, val, probe_if, probe_if_count, O2N_PROBE_MAX, probe_if_bad_line,
                  o2n_peek_parse_cond(val, &gi->probe_if[gi->probe_if_count]));
    } else if (!strcmp(key, "probe_values")) {
        LIST_LINE(r, val, probe_values, probe_values_count, O2N_PROBE_MAX, probe_values_bad_line,
                  o2n_peek_parse_value(val, &gi->probe_values[gi->probe_values_count]));
    } else if (!strcmp(key, "gpu_bisect")) {
        if (!o2n_bisect_add_keys(val, gi->bisect, &gi->bisect_n, 256))
            MARK_BAD(r, bisect_bad_line);
    } else if (!strcmp(key, "gpu_bisect_ms")) {
        if (val[0] != '+' && parse_num_in(val, 100, 60000, &n) && parse_dec(val, &n))
            gi->bisect_ms = n;
        else
            MARK_BAD(r, bisect_bad_line);
    } else if (!strcmp(key, "gpu_skip")) {
        if (!o2n_bisect_add_keys(val, gi->skip, &gi->skip_n, 64))
            MARK_BAD(r, skip_bad_line);
    } else if (!strcmp(key, "upscale")) {
        upscale_line(r, val);
    } else if (!strcmp(key, "scene_upscale")) {
        on_flag_line(r, val, &gi->scene_upscale);
    } else if (!strcmp(key, "upscale_always")) {
        on_flag_line(r, val, &gi->upscale_always);
    } else if (!strcmp(key, "scene_fxaa")) {
        fxaa_line(r, val);
    } else {
        for (uint32_t i = 0; i < GONE_COUNT; i++) {
            if (!strcmp(key, k_gone_keys[i].key) && !gi->gone_line) {
                gi->gone_line = r->line;
                gi->gone_key = i;
            }
        }
    }
}

static bool game_file_line(void *ctx, char *line)
{
    Reader *r = ctx;
    char *key, *val;
    r->line++;
    if (split_line(line, &key, &val))
        game_line(r, key, val);
    return true;
}

bool o2n_game_info_load(O2nGameInfo *gi, const char *path)
{
    memset(gi, 0, sizeof *gi);
    gi->lazy_heap_mib = O2N_LAZY_HEAP_MIB_DEFAULT;
    gi->lazy_chunk_kib = O2N_LAZY_CHUNK_KIB_DEFAULT;
    gi->lazy_alias = gi->zram_pools = true;
    gi->map_headroom_mib = 128;
    gi->gs_fold = O2N_GS_FOLD_ON;

    Reader r = {.gi = gi};
    each_line(path, LINE_BUF, game_file_line, &r);
    /* Shaders to keep mean nothing without the gate, which may be on a later line. */
    if (r.keep_line && !gi->has_present_gate && !gi->present_gate_keep_bad_line)
        gi->present_gate_keep_bad_line = r.keep_line;
    return gi->title_id != 0;
}

/* ---------------------------------------------------------------------- */
/* Settings and profile together                                            */
/* ---------------------------------------------------------------------- */

/* The index of the upscale group's member that upscaling names, or -1. */
int o2n_upscaling_member(const O2nGameInfo *gi, const O2nConfig *cfg)
{
    for (uint32_t i = 0; cfg && i < gi->option_count; i++) {
        const char *value = value_in_group(gi->option[i].name, gi->upscale_group);
        if (value && !strcmp(value, cfg->upscaling))
            return (int)i;
    }
    return -1;
}

/* The upscale group's member that is on with no upscaling chosen: the plain
   one (upscale's second word), or -1. */
static int plain_member(const O2nGameInfo *gi)
{
    return gi->upscale_plain[0] ? gi_option_index(gi, gi->upscale_plain) : -1;
}

bool o2n_option_on(const O2nGameInfo *gi, const O2nConfig *cfg, uint32_t k, bool *chosen)
{
    bool made = false;
    bool on;
    if (k >= gi->option_count) {
        if (chosen)
            *chosen = false;
        return false;
    }
    const O2nOption *opt = &gi->option[k];
    on = opt->default_on;
    if (value_in_group(opt->name, gi->upscale_group)) {
        int m = o2n_upscaling_member(gi, cfg);
        if (m < 0)
            m = plain_member(gi);
        on = (int)k == m;
        made = cfg && cfg->upscaling_set;
    } else if (cfg) {
        if (o2n_option_group_len(opt->name)) {
            /* A choice for any member of the group decides for all of it: the
               first member (in the profile's order) chosen on is on. */
            int first_on = -1;
            for (uint32_t i = 0; i < gi->option_count; i++) {
                if (!o2n_option_same_group(gi->option[i].name, opt->name))
                    continue;
                int c = cfg_option_index(cfg, gi->option[i].name);
                if (c < 0)
                    continue;
                made = true;
                if (cfg->option_on[c] && first_on < 0)
                    first_on = (int)i;
            }
            if (made)
                on = (int)k == first_on;
        } else {
            int c = cfg_option_index(cfg, opt->name);
            if (c >= 0) {
                made = true;
                on = cfg->option_on[c];
            }
        }
    }
    if (chosen)
        *chosen = made;
    return on;
}

static const O2nSize k_sizes[O2N_RENDER_SIZE_MAX] = {
    {1280, 720}, {1152, 648}, {1024, 576}, {960, 540}, {864, 486}, {768, 432},
    {704, 396},  {640, 360},  {576, 324},  {512, 288}, {448, 252}, {416, 234},
};

/* A size the game's scene can be drawn at: the same whole number of its steps below the
   largest in width and height. A game without steps has the largest only. */
static bool on_scene_step(const O2nGameInfo *gi, const O2nSize *size)
{
    const uint32_t less_w = k_sizes[0].w - size->w, less_h = k_sizes[0].h - size->h;
    const uint32_t step_w = gi->scene_step_w, step_h = gi->scene_step_h;
    if (!step_w || !step_h)
        return !less_w && !less_h;
    if (less_w % step_w || less_h % step_h)
        return false;
    return less_w / step_w == less_h / step_h;
}

uint32_t o2n_render_sizes(const O2nGameInfo *gi, O2nSize *out, uint32_t cap)
{
    uint32_t count = 0;
    for (const O2nSize *size = k_sizes; count < cap && size != k_sizes + O2N_RENDER_SIZE_MAX; size++) {
        if (on_scene_step(gi, size))
            out[count++] = *size;
    }
    return count;
}

uint32_t o2n_render_size_index(const O2nGameInfo *gi, uint32_t w, uint32_t h)
{
    O2nSize offered[O2N_RENDER_SIZE_MAX];
    const uint32_t count = o2n_render_sizes(gi, offered, O2N_RENDER_SIZE_MAX);
    /* The first, from the largest down, that is not above w x h; else the smallest. */
    uint32_t at = 0;
    while (at + 1 < count && (offered[at].w > w || offered[at].h > h))
        at++;
    return at;
}

uint32_t o2n_present_upscale(const O2nGameInfo *gi, const O2nConfig *cfg)
{
    /* A game with upscaling among its own options does it in its scene, not at present. */
    const bool at_present = cfg && !gi->upscale_group[0];
    return at_present ? o2n_up_from_name(cfg->upscaling) : O2N_UP_NONE;
}

uint32_t o2n_scene_upscale(const O2nGameInfo *gi, const O2nConfig *cfg)
{
    const bool in_scene = gi->scene_upscale && o2n_upscaling_member(gi, cfg) >= 0;
    return in_scene ? o2n_up_from_name(cfg->upscaling) : O2N_UP_NONE;
}

bool o2n_scene_fxaa(const O2nGameInfo *gi, const O2nConfig *cfg)
{
    if (!gi->scene_fxaa)
        return false;
    return gi->scene_fxaa_opt == 0 || o2n_option_on(gi, cfg, gi->scene_fxaa_opt - 1, NULL);
}

/* What the profile's scene_size lines write: a bit for each O2N_SCENE_*, and one for
   sizes that stand between the scene's and the floor. */
#define WRITES(mode) (1u << (mode))
#define WRITES_RANKS (1u << 31)

static uint32_t scene_writes(const O2nGameInfo *gi)
{
    uint32_t writes = 0;
    for (const O2nSceneSite *s = gi->scene_site; s != gi->scene_site + gi->scene_site_count; s++)
        writes |= WRITES(s->mode) | (s->ranks ? WRITES_RANKS : 0);
    return writes;
}

bool o2n_scene_dynamic(const O2nGameInfo *gi)
{
    const uint32_t dynamic = WRITES(O2N_SCENE_DYN) | WRITES(O2N_SCENE_LIVE) | WRITES_RANKS;
    return gi->has_scene_gpu_time || (scene_writes(gi) & dynamic);
}

bool o2n_scene_live(const O2nGameInfo *gi)
{
    return scene_writes(gi) & WRITES(O2N_SCENE_LIVE);
}

bool o2n_scene_interval(const O2nGameInfo *gi)
{
    return scene_writes(gi) & WRITES(O2N_SCENE_INTERVAL);
}

static uint64_t scene_size_address;

void o2n_scene_set_live_addr(uint64_t addr)
{
    scene_size_address = addr;
}

/* Whether the player left a setting open, by its *_set flag; it is set from now on. */
static bool left_open(bool *set)
{
    const bool open = !*set;
    *set = true;
    return open;
}

void o2n_config_game_defaults(O2nConfig *cfg, const O2nGameInfo *gi)
{
    /* 0: the profile has no size either, and the general default stays. */
    if (left_open(&cfg->render_set) && gi->render_w) {
        cfg->render_w = gi->render_w;
        cfg->render_h = gi->render_h;
    }
    if (left_open(&cfg->floor_set) && gi->floor_w) {
        cfg->floor_w = gi->floor_w;
        cfg->floor_h = gi->floor_h;
    }
    if (left_open(&cfg->dynamic_set))
        cfg->dynamic = !gi->dynamic_off;
    if (left_open(&cfg->texture_size_set))
        cfg->texture_size = gi->texture_size;
    if (left_open(&cfg->ram_compression_set))
        cfg->ram_compression = gi->ram_compression;
    if (left_open(&cfg->fourth_core_set))
        cfg->fourth_core = gi->fourth_core;
    if (left_open(&cfg->online_events_set))
        cfg->online_events = gi->online_events;
    if (left_open(&cfg->upscaling_set)) {
        /* The first member of the upscale group that is on by default. */
        const char *upscaler = NULL;
        for (uint32_t i = 0; !upscaler && i < gi->option_count; i++) {
            if (gi->option[i].default_on)
                upscaler = value_in_group(gi->option[i].name, gi->upscale_group);
        }
        o2n_strlcpy(cfg->upscaling, upscaler ? upscaler : "", sizeof cfg->upscaling);
    }
}

bool o2n_config_reset(O2nConfig *cfg, const O2nGameInfo *gi, const char *path)
{
    if (remove(path) != 0 && errno != ENOENT)
        return false;
    o2n_config_defaults(cfg);
    if (gi)
        o2n_config_game_defaults(cfg, gi);
    return true;
}

/* ---------------------------------------------------------------------- */
/* The scene size                                                           */
/* ---------------------------------------------------------------------- */

/* How many size steps lie between two widths. */
static uint32_t steps_between(const O2nGameInfo *gi, uint32_t wide, uint32_t narrow)
{
    return gi->scene_step_w ? (wide - narrow) / gi->scene_step_w : 0;
}

bool o2n_scene_choice(const O2nGameInfo *gi, const O2nConfig *cfg, O2nSceneChoice *ch)
{
    *ch = (O2nSceneChoice){0};
    if (!gi->scene_site_count)
        return false;
    O2nConfig as_profile;
    if (!cfg) {
        o2n_config_defaults(&as_profile);
        o2n_config_game_defaults(&as_profile, gi);
        cfg = &as_profile;
    }

    O2nSize sizes[O2N_RENDER_SIZE_MAX]; /* the largest first */
    const uint32_t count = o2n_render_sizes(gi, sizes, O2N_RENDER_SIZE_MAX);
    const uint32_t chosen = o2n_render_size_index(gi, cfg->render_w, cfg->render_h);
    uint32_t lowest = o2n_render_size_index(gi, cfg->floor_w, cfg->floor_h);
    if (lowest == 0 && count > 1)
        lowest = 1; /* the largest size is no floor */
    const uint16_t fps = (uint16_t)cfg->fps_limit;
    const bool dynamic = cfg->dynamic && fps && lowest > chosen && o2n_scene_dynamic(gi);
    const bool upscaler = o2n_upscaling_member(gi, cfg) >= 0;

    const O2nSize scene = sizes[chosen], floor = dynamic ? sizes[lowest] : scene;
    const O2nSize picture = upscaler && !gi->upscale_always ? sizes[0] : scene;
    const uint8_t aim = gi->scene_aim ? gi->scene_aim : 100;
    *ch = (O2nSceneChoice){
        .on = true,
        .rw = scene.w, .rh = scene.h,
        .pw = picture.w, .ph = picture.h,
        .fw = floor.w, .fh = floor.h,
        .upscaler = upscaler,
        .cap = (uint16_t)steps_between(gi, picture.w, scene.w),
        .steps = (uint16_t)steps_between(gi, picture.w, floor.w),
        .fps = fps,
        .aim = aim,
        .fps_budget = (float)fps * 100.0f / (float)aim,
        .dyn = dynamic,
    };
    return true;
}

/* The text for a caller that wants one. */
static void explain(char *err, size_t errsz, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void explain(char *err, size_t errsz, const char *fmt, ...)
{
    if (!err)
        return;
    va_list ap;
    va_start(ap, fmt);
    o2n_vsnprintf(err, errsz, fmt, ap);
    va_end(ap);
}

/* The immediate of a mov wide word, replaced. */
static uint32_t with_imm(uint32_t word, uint32_t imm)
{
    return (word & ~(0xffffu << 5)) | (imm << 5);
}

/* The 32-bit pattern of a float. */
static uint32_t float_bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}

/* The new word of a site that carries a number (a whole one, or a float);
   false, with err, when the number does not fit the site's word. */
static bool encode_site(const O2nSceneSite *s, uint32_t whole, float real, uint32_t sixteen,
                        bool use_sixteen, uint32_t *word, char *err, size_t errsz)
{
    uint32_t w = s->site.new_word;
    uint32_t bits = s->as_float ? float_bits(real) : whole;
    if (use_sixteen) {
        *word = with_imm(w, sixteen);
        return true;
    }
    if (w == 0) {
        *word = bits;
        return true;
    }
    uint32_t imm = bits;
    if (s->as_float) {
        /* The immediate holds a float's high half. A frame budget (33.33 ms at 30 fps) rounds
           down to fit, a hair short of the full frame; a size has to fit exactly. */
        if (s->mode == O2N_SCENE_FPS)
            bits &= ~0xffffu;
        if (bits & 0xffffu) {
            explain(err, errsz, "scene_size %s+0x%x: float bits 0x%08x exceed a single immediate",
                    s->site.module, (unsigned)s->site.offset, (unsigned)bits);
            return false;
        }
        imm = bits >> 16;
    } else if (whole > 0xffffu) {
        explain(err, errsz, "scene_size %s+0x%x: %u does not fit an immediate",
                s->site.module, (unsigned)s->site.offset, (unsigned)whole);
        return false;
    }
    *word = with_imm(w, imm);
    return true;
}

int o2n_scene_patches(const O2nGameInfo *gi, const O2nConfig *cfg, O2nSceneChoice *choice,
                      O2nPatch *out, uint32_t cap, char *err, size_t errsz)
{
    o2n_scene_choice(gi, cfg, choice);
    explain(err, errsz, "%s", "");
    uint32_t n = 0;
    uint32_t interval = choice->fps ? (60u + choice->fps - 1u) / choice->fps : 1u;
    const uint32_t steps_to_floor = steps_between(gi, choice->rw, choice->fw);
    for (uint32_t i = 0; i < gi->scene_site_count; i++) {
        const O2nSceneSite *s = &gi->scene_site[i];
        bool needs_dyn = s->mode == O2N_SCENE_DYN || s->mode == O2N_SCENE_FPS ||
                         s->mode == O2N_SCENE_FLOOR;
        if (needs_dyn && !choice->dyn)
            continue;
        if (n >= cap) {
            explain(err, errsz, "scene patch table full at %s+0x%x (capacity %u)",
                    s->site.module, (unsigned)s->site.offset, (unsigned)cap);
            return -1;
        }
        O2nPatch p = s->site;
        uint32_t whole = 0, sixteen = 0;
        float real = 0.0f;
        bool use16 = false;
        switch (s->mode) {
        case O2N_SCENE_HANDHELD:
        case O2N_SCENE_DOCKED: {
            uint32_t full = s->height ? choice->ph : choice->pw;
            uint32_t step = s->height ? gi->scene_step_h : gi->scene_step_w;
            if (s->ranks) {
                uint32_t base = s->height ? choice->rh : choice->rw;
                uint32_t k = 0;
                if (choice->dyn)
                    k = (steps_to_floor * s->rank * 2u + s->ranks) / (2u * s->ranks);
                whole = base - k * step;
            } else {
                whole = full;
            }
            real = (float)whole;
            break;
        }
        case O2N_SCENE_FPS:
            whole = choice->fps;
            real = choice->fps_budget;
            break;
        case O2N_SCENE_FLOOR: {
            uint32_t bits = float_bits((float)choice->fw / (float)choice->rw);
            sixteen = s->half ? bits >> 16 : bits & 0xffffu;
            use16 = true;
            break;
        }
        case O2N_SCENE_LIVE:
            whole = s->half ? (uint32_t)(scene_size_address >> 32) : (uint32_t)scene_size_address;
            p.new_word = 0;
            break;
        case O2N_SCENE_INTERVAL:
            whole = interval;
            real = (float)interval;
            break;
        default: /* fixed, dyn: the word as written */
            out[n++] = p;
            continue;
        }
        uint32_t word;
        if (s->mode == O2N_SCENE_LIVE)
            word = whole;
        else if (!encode_site(s, whole, real, sixteen, use16, &word, err, errsz))
            return -1;
        p.new_word = word;
        out[n++] = p;
    }
    return (int)n;
}

/* The first patch whose place a later one writes too, or NULL. */
static const O2nPatch *written_twice(const O2nPatch *patches, uint32_t count)
{
    const O2nPatch *end = patches + count;
    for (const O2nPatch *p = patches; p != end; p++) {
        for (const O2nPatch *later = p + 1; later != end; later++) {
            if (later->offset == p->offset && !strcmp(later->module, p->module))
                return p;
        }
    }
    return NULL;
}

int o2n_patch_plan(const O2nGameInfo *gi, const O2nConfig *cfg, O2nSceneChoice *choice,
                   O2nPatch *out, uint32_t cap, uint32_t *scene_words, char *err, size_t errsz)
{
    uint32_t used = 0;
    *scene_words = 0;
    for (const O2nPatch *p = gi->patch; p != gi->patch + gi->patch_count; p++) {
        if (p->option && !o2n_option_on(gi, cfg, p->option - 1u, NULL))
            continue;
        if (used == cap) {
            explain(err, errsz, "patch %s+0x%x: no room for it", p->module, (unsigned)p->offset);
            return -1;
        }
        out[used++] = *p;
    }
    const int scene = o2n_scene_patches(gi, cfg, choice, out + used, cap - used, err, errsz);
    if (scene < 0)
        return -1;
    *scene_words = (uint32_t)scene;
    used += (uint32_t)scene;

    const O2nPatch *twice = written_twice(out, used);
    if (twice) {
        explain(err, errsz, "%s+0x%x is patched twice", twice->module, (unsigned)twice->offset);
        return -1;
    }
    return (int)used;
}
