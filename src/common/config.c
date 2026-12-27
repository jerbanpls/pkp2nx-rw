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
 * also notes the first line with each O2nProfileFault, so the boot can refuse a
 * profile it cannot trust.
 */
#include "o2n/config.h"

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "o2n/fan.h"
#include "o2n/bisect.h"
#include "o2n/upscale.h"
#include "o2n/util.h"
#include "o2n/wholefile.h"

/* One line is read in pieces of at most this many bytes (the terminator
   included); a longer line therefore reads as several lines. LINE_BUF is the
   larger one, see each_line. */
#define LINE_BUF 640
#define UPDATE_LINE_BUF 256

/* What a saved settings.ini says about itself; nothing reads it back. */
#define SAVED_VERSION "3"
/* retry_stop: "off" or 0 never stops */
#define RETRY_STOP_MAX 100000

/* ---------------------------------------------------------------------- */
/* Names                                                                    */
/* ---------------------------------------------------------------------- */

/* The words of each list, in the order of its values. */
typedef struct {
    int first;  /* the value of the first word */
    int count;
    const char *word[5];
} Words;

static const Words k_words[] = {
    [O2N_WORDS_LOG_LEVEL] = {-1, 5, {"off", "error", "info", "debug", "trace"}},
    [O2N_WORDS_TRACE] = {0, 3, {"off", "first", "all"}},
    [O2N_WORDS_BOOT_STOP] = {0, 3, {"selftest", "map", "run"}},
    [O2N_WORDS_LOADING] = {0, O2N_LOADING_CHOICES, {"light", "dark", "ditto", "off"}},
    [O2N_WORDS_FOURTH_CORE] = {0, 5, {"off", "on", "service", "shared", "shared_alternate"}},
    [O2N_WORDS_GPU_TIMING] = {0, 3, {"auto", "on", "off"}},
    [O2N_WORDS_FAN] = {0, O2N_FAN_CHOICES, {"console", "quiet", "balanced", "cool"}},
};

const char *o2n_setting_word(O2nWordList list, int value)
{
    const Words *const w = &k_words[list];
    const int at = value - w->first;
    return at >= 0 && at < w->count ? w->word[at] : "?";
}

/* The value of a word of a list; false, and *value as it was, for any other text. */
static bool take_word(const char *v, O2nWordList list, int *value)
{
    const Words *const w = &k_words[list];
    for (int i = 0; i < w->count; i++) {
        if (!strcmp(v, w->word[i])) {
            *value = w->first + i;
            return true;
        }
    }
    return false;
}

/* Profile keys that are gone: the line is refused at boot, and the message
   says what took over. */
static const O2nGoneKey k_gone_keys[] = {
    {"reclaim_own", "the runtime now hands back on its own what the game maps for itself"},
    {"gpu_compute_order", "the runtime no longer inserts those barriers"},
};

const O2nGoneKey *o2n_config_gone(uint32_t key)
{
    return k_gone_keys + (key < O2N_ARRAY_SIZE(k_gone_keys) ? key : 0);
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

static bool same_group(const char *a, const char *b)
{
    size_t i = 0;
    while (a[i] && a[i] == b[i] && a[i] != ':')
        i++;
    return i > 0 && a[i] == ':' && b[i] == ':';
}

const char *o2n_option_value(const char *name, const char *group)
{
    const size_t n = strlen(group);
    return n && !strncmp(name, group, n) && name[n] == ':' ? name + n + 1 : NULL;
}

/* ---------------------------------------------------------------------- */
/* Line reading                                                             */
/* ---------------------------------------------------------------------- */

/* Calls line_fn with each line of a file, or each piece of `piece` - 1 bytes of a longer
   one, until it says false. No file has no lines; false for one that cannot be read. */
static bool each_line(const char *path, int piece, bool (*line_fn)(void *ctx, char *line), void *ctx)
{
    char buf[LINE_BUF];
    FILE *f = o2n_file_open(path);
    if (!f)
        return errno == ENOENT;
    while (fgets(buf, piece, f) && line_fn(ctx, buf))
        continue;
    const bool read = !ferror(f);
    fclose(f);
    return read;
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
        .log_level = -1,
        .boot_stop = O2N_STOP_RUN,
        .system_language = true,
        .loading_screen = O2N_LOADING_DITTO,
        .fps_limit = 30,
        .docked_output = 720,
        .render = {O2N_OUTPUT_WIDTH, O2N_OUTPUT_HEIGHT},
        .dynamic = true,
        .floor = {640, 360},
        .cloud_time_port = 8080,
    };
}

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

/* A size the player may ask for; one that is not good changes nothing. */
static bool take_size(const char *val, O2nSize *size)
{
    uint32_t wide, high;
    const bool good = parse_size(val, 16, 4096, &wide, &high);
    if (good)
        *size = (O2nSize){(uint16_t)wide, (uint16_t)high};
    return good;
}

/* texture_size in either file: "full" or one of the sizes, by name. */
static bool take_texture_size(const char *val, uint32_t *size)
{
    for (uint32_t choice = 0; choice < O2N_TEXTURE_CHOICES; choice++) {
        char name[8] = "full";
        if (choice)
            o2n_snprintf(name, sizeof name, "%u", (unsigned)o2n_texture_size(choice));
        if (!strcmp(val, name)) {
            *size = o2n_texture_size(choice);
            return true;
        }
    }
    return false;
}

/* The upscaler by its name, which the profile may bring; "none" is kept as no name. */
static bool take_upscaling(O2nConfig *cfg, const char *val)
{
    size_t n = 0;
    while (is_alnum(val[n]) || val[n] == '_')
        n++;
    if (!n || val[n] || n >= sizeof cfg->upscaling)
        return false;
    const bool none = !strcmp(val, "none");
    o2n_strlcpy(cfg->upscaling, none ? "" : val, sizeof cfg->upscaling);
    return true;
}

/* How the value of a key is written, and what holds it. */
typedef enum {
    SET_ONOFF,     /* bool */
    SET_WORDS,     /* an int or enum with the words of a list */
    SET_TIMING,    /* gpu_timing: the same in a byte */
    SET_LIMIT,     /* uint32_t from low to high; "off" is 0 */
    SET_SIZE,      /* O2nSize */
    SET_TEXTURE,
    SET_UPSCALING,
    SET_DATE,
    SET_DOCKED,
    SET_HOST,
    SET_PORT
} SettingKind;

typedef struct {
    const char *key;
    SettingKind kind;
    size_t at;            /* of the member in O2nConfig */
    uint32_t chose;       /* its O2N_CHOSE_* bit; 0: it has none */
    O2nWordList words;
    uint32_t low, high;
} Setting;

#define SETTING(key_, kind_, member, ...) \
    {.key = key_, .kind = kind_, .at = offsetof(O2nConfig, member), __VA_ARGS__}
/* In the order in which a save adds them. */
static const Setting k_settings[] = {
    SETTING("log_level", SET_WORDS, log_level, .words = O2N_WORDS_LOG_LEVEL),
    SETTING("svc_trace", SET_WORDS, svc_trace, .words = O2N_WORDS_TRACE),
    SETTING("ipc_trace", SET_WORDS, ipc_trace, .words = O2N_WORDS_TRACE),
    SETTING("boot_stop", SET_WORDS, boot_stop, .words = O2N_WORDS_BOOT_STOP),
    SETTING("retry_stop", SET_LIMIT, retry_stop, .low = 0, .high = RETRY_STOP_MAX),
    SETTING("overlay", SET_ONOFF, overlay),
    SETTING("video_capture", SET_ONOFF, video_capture),
    SETTING("system_language", SET_ONOFF, system_language),
    SETTING("loading_screen", SET_WORDS, loading_screen, .words = O2N_WORDS_LOADING),
    SETTING("custom_picture", SET_ONOFF, custom_picture),
    SETTING("render", SET_SIZE, render, .chose = O2N_CHOSE_RENDER),
    SETTING("upscaling", SET_UPSCALING, upscaling, .chose = O2N_CHOSE_UPSCALING),
    SETTING("dynamic", SET_ONOFF, dynamic, .chose = O2N_CHOSE_DYNAMIC),
    SETTING("dynamic_floor", SET_SIZE, floor, .chose = O2N_CHOSE_FLOOR),
    SETTING("texture_size", SET_TEXTURE, texture_size, .chose = O2N_CHOSE_TEXTURE_SIZE),
    SETTING("ram_compression", SET_ONOFF, ram_compression, .chose = O2N_CHOSE_RAM_COMPRESSION),
    SETTING("extra_memory", SET_ONOFF, extra_memory),
    SETTING("romfs_read_ahead", SET_ONOFF, romfs_read_ahead),
    SETTING("gpu_pool_premap", SET_ONOFF, gpu_pool_premap),
    SETTING("frame_gen", SET_ONOFF, frame_gen),
    SETTING("fourth_core", SET_WORDS, fourth_core, .chose = O2N_CHOSE_FOURTH_CORE,
            .words = O2N_WORDS_FOURTH_CORE),
    SETTING("fan", SET_WORDS, fan, .words = O2N_WORDS_FAN),
    SETTING("online_events", SET_ONOFF, online_events, .chose = O2N_CHOSE_ONLINE_EVENTS),
    SETTING("cloud_host", SET_HOST, cloud_host),
    SETTING("cloud_time_port", SET_PORT, cloud_time_port),
    SETTING("clock_date", SET_DATE, clock_date),
    SETTING("docked_output", SET_DOCKED, docked_output),
    SETTING("fps_limit", SET_LIMIT, fps_limit, .chose = O2N_CHOSE_FPS_LIMIT,
            .low = O2N_FPS_LIMIT_MIN, .high = O2N_FPS_LIMIT_MAX),
    SETTING("diagnostics", SET_ONOFF, diagnostics),
    SETTING("draw_timing", SET_ONOFF, draw_timing),
    SETTING("draw_dump_sticks", SET_ONOFF, draw_dump_sticks),
    SETTING("gpu_timing", SET_TIMING, gpu_timing, .words = O2N_WORDS_GPU_TIMING),
};
#undef SETTING
enum { SETTING_COUNT = O2N_ARRAY_SIZE(k_settings) };

/* The number of a key in k_settings, or -1. */
static int setting_of(const char *key)
{
    for (int i = 0; i < SETTING_COUNT; i++) {
        if (!strcmp(key, k_settings[i].key))
            return i;
    }
    return -1;
}

static bool take_value(O2nConfig *cfg, const Setting *s, const char *val)
{
    void *const to = (char *)cfg + s->at;
    int word;
    uint32_t n;
    switch (s->kind) {
    case SET_ONOFF: return parse_onoff(val, to);
    case SET_WORDS:
        if (!take_word(val, s->words, &word))
            return false;
        memcpy(to, &word, sizeof word);
        return true;
    case SET_TIMING:
        if (!take_word(val, s->words, &word))
            return false;
        *(uint8_t *)to = (uint8_t)word;
        return true;
    case SET_LIMIT:
        if (strcmp(val, "off"))
            return parse_num_in(val, s->low, s->high, to);
        *(uint32_t *)to = 0;
        return true;
    case SET_SIZE: return take_size(val, to);
    case SET_TEXTURE: return take_texture_size(val, to);
    case SET_UPSCALING: return take_upscaling(cfg, val);
    case SET_DATE:
        if (strcmp(val, "real"))
            return o2n_parse_date(val, to);
        *(uint32_t *)to = 0;
        return true;
    case SET_DOCKED:
        if (strcmp(val, "720") && strcmp(val, "1080"))
            return false;
        return parse_num(val, to);
    case SET_HOST:
        if (strlen(val) >= sizeof cfg->cloud_host)
            return false;
        o2n_strlcpy(cfg->cloud_host, val, sizeof cfg->cloud_host);
        return true;
    case SET_PORT:
        if (!parse_num_in(val, 1, 65535, &n))
            return false;
        cfg->cloud_time_port = (uint16_t)n;
        return true;
    }
    return false;
}

/* False: the line says nothing that counts, and changes nothing. */
static bool take_setting(O2nConfig *cfg, int i, const char *val)
{
    if (!take_value(cfg, &k_settings[i], val))
        return false;
    cfg->chosen |= k_settings[i].chose;
    return true;
}

/* An option line's name and state; false when it has not just these two. */
static bool split_option(char *val, char **name, bool *on)
{
    *name = next_word(&val);
    const char *const state = next_word(&val);
    return *name && state && !*val && parse_onoff(state, on);
}

static bool settings_file_line(void *cfg, char *line)
{
    char *key, *val, *name;
    bool on;
    if (!split_line(line, &key, &val))
        return true;
    const int i = setting_of(key);
    if (i >= 0)
        take_setting(cfg, i, val);
    else if (!strcmp(key, "option") && split_option(val, &name, &on))
        o2n_config_set_option(cfg, name, on);
    return true;
}

bool o2n_config_load(O2nConfig *cfg, const char *path)
{
    o2n_config_defaults(cfg);
    return each_line(path, LINE_BUF, settings_file_line, cfg);
}

/* A growing text buffer for what a save writes (a settings file is well under
   a few KiB; the cap only guards the arithmetic). */
typedef struct {
    char *p;
    size_t len, cap;
    bool bad;
} Out;

static void out_put(Out *o, const char *text)
{
    const size_t n = strlen(text);
    if (o->bad)
        return;
    if (o->len + n + 1 > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 2048;
        while (cap < o->len + n + 1)
            cap *= 2;
        char *p = realloc(o->p, cap);
        if (!p) {
            o->bad = true;
            return;
        }
        o->p = p;
        o->cap = cap;
    }
    memcpy(o->p + o->len, text, n + 1);
    o->len += n;
}

/* A line of its own, whatever the text ends with. */
static void out_line(Out *o, const char *key, const char *val)
{
    if (o->len && o->p[o->len - 1] != '\n')
        out_put(o, "\n");
    out_put(o, key);
    out_put(o, " = ");
    out_put(o, val);
    out_put(o, "\n");
}

static const char *onoff(bool v)
{
    return v ? "on" : "off";
}

typedef char SettingText[96];

/* The value of a key as a save writes it. */
static void tell_setting(const O2nConfig *cfg, int i, SettingText text)
{
    const Setting *const s = &k_settings[i];
    const void *const from = (const char *)cfg + s->at;
    const char *word = NULL;
    O2nSize size;
    int value = 0;
    uint32_t n = 0;
    if (s->kind == SET_WORDS)
        memcpy(&value, from, sizeof value);
    if (s->kind == SET_LIMIT || s->kind == SET_TEXTURE || s->kind == SET_DATE || s->kind == SET_DOCKED)
        memcpy(&n, from, sizeof n);
    switch (s->kind) {
    case SET_ONOFF: word = onoff(*(const bool *)from); break;
    case SET_WORDS: word = o2n_setting_word(s->words, value); break;
    case SET_TIMING: word = o2n_setting_word(s->words, cfg->gpu_timing); break;
    case SET_LIMIT: word = n ? NULL : "off"; break;
    case SET_TEXTURE: word = n ? NULL : "full"; break;
    case SET_UPSCALING: word = cfg->upscaling[0] ? cfg->upscaling : "none"; break;
    case SET_HOST: word = cfg->cloud_host; break;
    case SET_PORT: n = cfg->cloud_time_port; break;
    case SET_DOCKED: break;
    case SET_SIZE:
        memcpy(&size, from, sizeof size);
        o2n_snprintf(text, sizeof(SettingText), "%ux%u", (unsigned)size.w, (unsigned)size.h);
        return;
    case SET_DATE:
        word = "real";
        if (!n)
            break;
        o2n_snprintf(text, sizeof(SettingText), "%04u-%02u-%02u", (unsigned)(n / 10000),
                     (unsigned)(n / 100 % 100), (unsigned)(n % 100));
        return;
    }
    if (word)
        o2n_strlcpy(text, word, sizeof(SettingText));
    else
        o2n_snprintf(text, sizeof(SettingText), "%u", (unsigned)n);
}

static void option_line(Out *o, const O2nConfig *cfg, int k)
{
    char text[O2N_OPTION_NAME_MAX + 8];
    o2n_snprintf(text, sizeof text, "%s %s", cfg->option_name[k], onoff(cfg->option_on[k]));
    out_line(o, "option", text);
}

/* A save goes through the file there is and puts the new values into its lines. */
typedef struct {
    const O2nConfig *cfg;
    O2nConfig usual; /* the defaults */
    Out out;
    bool written[SETTING_COUNT];
    bool option_written[O2N_OPTION_MAX];
} Saver;

/* Whether a setting that has no line gets one. */
static bool wants_line(const Saver *s, int i)
{
    SettingText now, usual;
    if (k_settings[i].chose)
        return s->cfg->chosen & k_settings[i].chose;
    tell_setting(s->cfg, i, now);
    tell_setting(&s->usual, i, usual);
    return strcmp(now, usual) != 0;
}

/* One line of the old file. What this version does not know stays as it is: a comment, a key or
   a value of a later version, an option the game no longer has. */
static bool save_over_line(void *ctx, char *line)
{
    Saver *const s = ctx;
    char text[LINE_BUF], *key, *val, *name;
    bool on;
    o2n_strlcpy(text, line, sizeof text);
    if (!split_line(line, &key, &val)) {
        out_put(&s->out, text);
        return true;
    }
    const int i = setting_of(key);
    if (i >= 0) {
        O2nConfig said = s->usual;
        const bool good = take_setting(&said, i, val);
        if (!good && !wants_line(s, i)) {
            out_put(&s->out, text);
        } else if (!s->written[i]) {
            SettingText now, before;
            tell_setting(s->cfg, i, now);
            tell_setting(&said, i, before);
            s->written[i] = true;
            if (good && !strcmp(now, before))
                out_put(&s->out, text);
            else
                out_line(&s->out, key, now);
        }
        return true;
    }
    if (!strcmp(key, "option") && split_option(val, &name, &on)) {
        const int k = cfg_option_index(s->cfg, name);
        if (k >= 0) {
            if (!s->option_written[k] && on == s->cfg->option_on[k])
                out_put(&s->out, text);
            else if (!s->option_written[k])
                option_line(&s->out, s->cfg, k);
            s->option_written[k] = true;
            return true;
        }
    }
    out_put(&s->out, text);
    return true;
}

bool o2n_config_save(const O2nConfig *cfg, const char *path)
{
    Saver s = {.cfg = cfg};
    o2n_config_defaults(&s.usual);
    bool ok = each_line(path, LINE_BUF, save_over_line, &s);
    if (!s.out.len) {
        out_put(&s.out, "# PKP2NX game settings. Written by the settings app: what is not here "
                        "is at its default.\n");
        out_line(&s.out, "version", SAVED_VERSION);
    }
    for (int i = 0; i < SETTING_COUNT; i++) {
        SettingText now;
        if (s.written[i] || !wants_line(&s, i))
            continue;
        tell_setting(cfg, i, now);
        out_line(&s.out, k_settings[i].key, now);
    }
    for (uint32_t k = 0; k < cfg->option_count && k < O2N_OPTION_MAX; k++) {
        if (!s.option_written[k])
            option_line(&s.out, cfg, (int)k);
    }
    ok = ok && !s.out.bad && o2n_file_replace(path, s.out.p, s.out.len);
    free(s.out.p);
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
    return o2n_file_replace(path, text, (size_t)n);
}

/* ---------------------------------------------------------------------- */
/* The receipt of a title                                                   */
/* ---------------------------------------------------------------------- */

/* Exactly `count` bytes, two digits each. */
static bool parse_bytes(const char *s, uint8_t *out, size_t count)
{
    if (strlen(s) != 2 * count)
        return false;
    for (size_t i = 0; i < count; i++) {
        const unsigned high = o2n_hex_digit(s[2 * i]), low = o2n_hex_digit(s[2 * i + 1]);
        if (high > 15 || low > 15)
            return false;
        out[i] = (uint8_t)(high << 4 | low);
    }
    return true;
}

typedef struct {
    O2nReceipt *to;
    bool file, size, sha256, title_id;
} ReceiptReader;

static bool receipt_line(void *ctx, char *line)
{
    ReceiptReader *r = ctx;
    O2nReceipt *to = r->to;
    char *key, *val;
    if (!split_line(line, &key, &val))
        return true;
    if (!strcmp(key, "file")) {
        r->file = *val && o2n_strlcpy(to->file, val, sizeof to->file) < sizeof to->file;
    } else if (!strcmp(key, "size")) {
        char *end;
        errno = 0;
        to->size = strtoull(val, &end, 10);
        r->size = is_digit(*val) && !*end && !errno;
    } else if (!strcmp(key, "sha256")) {
        r->sha256 = parse_bytes(val, to->sha256, sizeof to->sha256);
    } else if (!strcmp(key, "title_id")) {
        uint8_t id[8];
        r->title_id = parse_bytes(val, id, sizeof id);
        to->title_id = r->title_id ? __builtin_bswap64(o2n_rd64(id)) : 0;
    } else if (!strcmp(key, "version")) {
        o2n_strlcpy(to->version, val, sizeof to->version);
    }
    return true;
}

bool o2n_receipt_load(O2nReceipt *out, const char *path)
{
    memset(out, 0, sizeof *out);
    ReceiptReader r = {.to = out};
    each_line(path, LINE_BUF, receipt_line, &r);
    return r.file && r.size && r.sha256 && r.title_id;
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

/* Only the first line with a fault is worth telling. */
static void refuse(Reader *r, O2nProfileFault fault)
{
    uint32_t *const first = &r->gi->bad_line[fault];
    *first = *first ? *first : r->line;
}

/* The keys that are one value out of a short list of words, or a number in a
   range, are described by a row of this table. */
enum { KIND_WORDS, KIND_RANGE, KIND_EVEN, KIND_POW2, KIND_ONOFF, KIND_ONOFF_OR_OFF };

typedef struct {
    const char *key;
    uint8_t kind;
    uint8_t size;      /* bytes of the field: 1, 4 */
    uint32_t off;      /* where the field is in O2nGameInfo */
    O2nProfileFault fault;
    uint32_t lo, hi;   /* KIND_RANGE, KIND_POW2: the numbers allowed */
    const char *words; /* KIND_WORDS: the words, '|' between; the value is
                          the index unless `vals` is set */
    const uint8_t *vals;
} Plain;

#define F(f) (uint32_t)offsetof(O2nGameInfo, f)

static const uint8_t v_l2wait[] = {0, 1, 3};

static const Plain k_plain[] = {
    /* memory */
    {"memory", KIND_WORDS, 4, F(memory), O2N_BAD_MEMORY, 0, 0, "lazy|real", NULL},
    {"lazy_heap_mib", KIND_EVEN, 4, F(lazy_heap_mib), O2N_BAD_MEMORY, O2N_LAZY_HEAP_MIB_MIN,
     O2N_LAZY_HEAP_MIB_MAX, NULL, NULL},
    {"lazy_chunk_kib", KIND_POW2, 4, F(lazy_chunk_kib), O2N_BAD_MEMORY, 4, 2048, NULL, NULL},
    {"lazy_alias", KIND_ONOFF, 1, F(lazy_alias), O2N_BAD_MEMORY, 0, 0, NULL, NULL},
    {"zram_pools", KIND_ONOFF, 1, F(zram_pools), O2N_BAD_MEMORY, 0, 0, NULL, NULL},
    {"gpu_map_headroom_mib", KIND_RANGE, 4, F(map_headroom_mib), O2N_BAD_MEMORY, 0, 1024, NULL,
     NULL},
    {"gpu_map_quick", KIND_ONOFF_OR_OFF, 1, F(map_quick), O2N_BAD_MEMORY, 0, 0, NULL, NULL},
    {"zram_hot_backoff", KIND_ONOFF_OR_OFF, 1, F(zram_hot_backoff), O2N_BAD_MEMORY, 0, 0, NULL, NULL},
    {"shader_prefetch_mib", KIND_RANGE, 4, F(shader_prefetch_mib), O2N_BAD_MEMORY, 0, 64, NULL,
     NULL},
    {"reclaim_urgent_below_mib", KIND_RANGE, 4, F(reclaim_urgent_below_mib), O2N_BAD_MEMORY, 0,
     1024, NULL, NULL},
    {"memory_wait_wake", KIND_ONOFF_OR_OFF, 1, F(memory_wait_wake), O2N_BAD_MEMORY, 0, 0, NULL, NULL},
    {"ram_compression", KIND_ONOFF_OR_OFF, 1, F(ram_compression), O2N_BAD_MEMORY, 0, 0, NULL, NULL},
    /* the rest, each with a fault of its own */
    {"handheld_clocks", KIND_WORDS, 4, F(handheld_clocks), O2N_BAD_CLOCKS, 0, 0,
     "retail|memory_1600|system", NULL},
    {"gpu_barrier_l2", KIND_WORDS, 4, F(barrier_l2), O2N_BAD_BARRIER_L2, 0, 0,
     "off|on|alternate", NULL},
    {"gpu_bind_cache", KIND_WORDS, 4, F(bind_cache), O2N_BAD_BIND_CACHE, 0, 0,
     "off|on|alternate", NULL},
    {"gpu_gs_fold", KIND_WORDS, 4, F(gs_fold), O2N_BAD_GS_FOLD, 0, 0, "off|on|alternate",
     NULL},
    {"lock_spin", KIND_WORDS, 4, F(lock_spin), O2N_BAD_LOCK_SPIN, 0, 0, "off|on|alternate",
     NULL},
    {"nvn_command_ask", KIND_WORDS, 4, F(nvn_command_ask), O2N_BAD_NVN_COMMAND_ASK, 0, 0,
     "driver|remember|spill|alternate", NULL},
    {"present_pacing", KIND_ONOFF, 1, F(present_pacing), O2N_BAD_PRESENT_PACING, 0, 0, NULL,
     NULL},
    {"gpu_clear_skip", KIND_WORDS, 4, F(clear_skip), O2N_BAD_CLEAR_SKIP, 0, 0,
     "on|off|alternate", NULL},
    {"gpu_sync_ahead", KIND_WORDS, 4, F(sync_ahead), O2N_BAD_SYNC_AHEAD, 0, 0,
     "off|on|alternate", NULL},
    {"gpu_frame_ahead", KIND_WORDS, 4, F(frame_ahead), O2N_BAD_FRAME_AHEAD, 0, 0,
     "off|on|alternate", NULL},
    {"gpu_render_condition", KIND_WORDS, 4, F(render_cond), O2N_BAD_RENDER_COND, 0, 0,
     "on|off|alternate", NULL},
    {"gpu_tiled_cache", KIND_WORDS, 4, F(tiled_cache), O2N_BAD_TILED_CACHE, 0, 0,
     "off|on|alternate", NULL},
    {"gpu_cached_pools", KIND_WORDS, 4, F(cached_pools), O2N_BAD_CACHED_POOLS, 0, 0,
     "uncached|cached", NULL},
    {"gpu_uncached_pools", KIND_WORDS, 4, F(uncached_pools), O2N_BAD_UNCACHED_POOLS, 0, 0,
     "uncached|cached", NULL},
    {"gpu_ordered_dither", KIND_WORDS, 4, F(dither), O2N_BAD_DITHER, 0, 0, "keep|flat",
     NULL},
    {"gpu_timestamps", KIND_WORDS, 4, F(timestamps), O2N_BAD_TIMESTAMPS, 0, 0, "ns|raw",
     NULL},
    {"gpu_marks", KIND_WORDS, 4, F(marks), O2N_BAD_MARKS, 0, 0, "off|on", NULL},
    {"frame_gen_turns", KIND_WORDS, 4, F(fg_turns), O2N_BAD_FG_TURNS, 0, 0,
     "patient|hold|off|alternate", NULL},
    {"picture_timing", KIND_WORDS, 4, F(picture_timing), O2N_BAD_PIC_TIMING, 0, 0, "off|on",
     NULL},
    {"fourth_core", KIND_WORDS, 4, F(fourth_core), O2N_BAD_FOURTH_CORE, 0, 0,
     "off|on|service|shared|shared_alternate", NULL},
    {"online_events", KIND_ONOFF_OR_OFF, 1, F(online_events), O2N_BAD_EVENTS, 0, 0, NULL, NULL},
    {"gpu_readback", KIND_WORDS, 4, F(readback), O2N_BAD_READBACK, 0, 0, "off|on", NULL},
    {"gpu_passthrough_test", KIND_WORDS, 4, F(passthrough_test), O2N_BAD_PASSTHROUGH_TEST,
     0, 0, "off|on", NULL},
    {"zalias_probe", KIND_WORDS, 4, F(zalias_probe), O2N_BAD_ZALIAS_PROBE, 0, 0, "off|on",
     NULL},
    {"gpu_present_wait", KIND_WORDS, 4, F(present_wait), O2N_BAD_PRESENT_WAIT, 0, 0,
     "service|game", NULL},
    {"gpu_serialize", KIND_WORDS, 4, F(serialize), O2N_BAD_SERIALIZE, 0, 0,
     "off|lists|calls|queues|kick|own", NULL},
    {"gpu_zcull", KIND_WORDS, 4, F(zcull), O2N_BAD_ZCULL, 0, 0, "all|main|off", NULL},
    {"gpu_target_barrier", KIND_WORDS, 4, F(target_barrier), O2N_BAD_TARGET_BARRIER, 0, 0,
     "on|off|alternate", NULL},
    {"gpu_l2_wait", KIND_WORDS, 4, F(l2_wait), O2N_BAD_L2_WAIT, 0, 0, "off|barriers|lists",
     v_l2wait},
    {"gpu_list_split", KIND_WORDS, 4, F(list_split_off), O2N_BAD_LIST_SPLIT, 0, 0,
     "on|off", NULL},
    {"gpu_kick_split", KIND_WORDS, 4, F(kick_split_on), O2N_BAD_KICK_SPLIT, 0, 0,
     "off|on", NULL},
    {"gpu_dry_fence", KIND_WORDS, 4, F(dry_fence_off), O2N_BAD_DRY_FENCE, 0, 0, "on|off",
     NULL},
    {"gpu_replay_rare", KIND_WORDS, 4, F(replay_rare_off), O2N_BAD_REPLAY_RARE, 0, 0,
     "on|off", NULL},
    {"gpu_async_submit", KIND_WORDS, 4, F(async_submit_off), O2N_BAD_ASYNC_SUBMIT, 0, 0,
     "on|off", NULL},
    {"caller_priority", KIND_WORDS, 4, F(caller_prio_own), O2N_BAD_CALLER_PRIO, 0, 0,
     "current|own", NULL},
    {"dynamic", KIND_WORDS, 1, F(dynamic_off), O2N_BAD_DYNAMIC, 0, 0, "on|off", NULL},
    {"vibration_gain", KIND_RANGE, 4, F(vibration_gain), O2N_BAD_PASSED_OVER, 10, 1000, NULL, NULL},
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
            refuse(r, p->fault);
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
            if (gi->option[i].default_on && same_group(gi->option[i].name, name))
                ok = false;
        }
    }
    if (!ok) {
        refuse(r, O2N_BAD_OPTION);
        return;
    }
    O2nOption *const o = &gi->option[gi->option_count++];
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
        refuse(r, O2N_BAD_OPTION);
        return;
    }
    o2n_strlcpy(gi->option[idx].note, rest, sizeof gi->option[idx].note);
}

static void patch_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    int opt = take_option(gi, &val);
    if (opt < 0)
        refuse(r, O2N_BAD_OPTION);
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
        refuse(r, O2N_BAD_PATCH);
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
    bool ok = what != NULL && gi->scene_word_count < O2N_SCENE_WORD_MAX;
    O2nSceneWord site;
    memset(&site, 0, sizeof site);
    if (ok) {
        char line[O2N_PATCH_MODULE_MAX + 128 + O2N_PATCH_NOTE_MAX + 16];
        o2n_snprintf(line, sizeof line, "%s %s %s %s", mo, old_w, new_w, rest);
        ok = o2n_patch_parse(line, &site.place);
    }
    if (ok) {
        const O2nPatch *p = &site.place;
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
                site.value = O2N_SCENE_FIXED;
            } else if (!strcmp(kind, "dyn")) {
                site.value = O2N_SCENE_DYN;
            } else if (!strncmp(kind, "handheld.", 9) || !strncmp(kind, "docked.", 7)) {
                /* handheld and docked play take the same sizes */
                const char *t = kind + (kind[0] == 'h' ? 9 : 7);
                if ((t[0] == 'w' || t[0] == 'h') && (!t[1] || (t[1] == 'f' && !t[2]))) {
                    site.value = t[0] == 'h' ? O2N_SCENE_HEIGHT : O2N_SCENE_WIDTH;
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
                site.value = O2N_SCENE_FPS;
                site.as_float = kind[3] == 'f';
                ok = zero || (is_movz(w) && plain && mov_shift(w, &hw) &&
                                    hw == (uint32_t)site.as_float);
            } else if (!strcmp(kind, "floor.lo") || !strcmp(kind, "floor.hi")) {
                const bool high = kind[6] == 'h';
                site.value = high ? O2N_SCENE_FLOOR_HI : O2N_SCENE_FLOOR_LO;
                ok = mov && hw == (uint32_t)high;
            } else if (!strcmp(kind, "live.lo") || !strcmp(kind, "live.hi")) {
                site.value = kind[5] == 'h' ? O2N_SCENE_LIVE_HI : O2N_SCENE_LIVE_LO;
                ok = zero;
            } else if (!strcmp(kind, "interval")) {
                site.value = O2N_SCENE_INTERVAL;
                ok = zero || (is_movz(w) && plain && mov_shift(w, &hw) && hw == 0);
            } else {
                ok = false;
            }
        }
        if (ok && dash && !sized)
            ok = false;
    }
    if (ok)
        gi->scene_word[gi->scene_word_count++] = site;
    else
        refuse(r, O2N_BAD_SCENE);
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
    O2nGameHook *hook = is_gate ? &gi->present_gate : &gi->frame_steps;
    char *rest = val;
    char *where = next_word(&rest);
    char *word = next_word(&rest);
    char tail[LINE_BUF];
    o2n_strlcpy(tail, rest, sizeof tail);
    char *tail_start = rest;
    char *regw = next_word(&rest);
    uint8_t rg = 0, km = 0;
    bool ok = regw && !hook->on && parse_reg(regw, is_gate, &rg);
    if (ok && !strncmp(rest, "max", 3)) {
        char *m = next_word(&rest);
        ok = parse_kmax(m, &km);
    }
    O2nPatch tmp;
    memset(&tmp, 0, sizeof tmp);
    ok = ok && parse_hook(&tmp, where, word, tail, (size_t)(rest - tail_start));
    if (!ok) {
        refuse(r, is_gate ? O2N_BAD_PRESENT_GATE : O2N_BAD_FRAME_STEPS);
        return;
    }
    *hook = (O2nGameHook){.on = true, .place = tmp, .reg = rg, .kmax = km};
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
    bool ok = regw && !gi->scene_gpu_time.on && parse_reg(regw, false, &rg);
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
        refuse(r, O2N_BAD_SCENE_GPU_TIME);
        return;
    }
    gi->scene_gpu_time = (O2nGameHook){.on = true, .place = tmp, .reg = rg};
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

/* shader_swap names two keys, after up to two options that must all be on;
   shader_depth_off one key and no shader twice. */
static void shader_line(Reader *r, char *val, bool swap)
{
    O2nGameInfo *gi = r->gi;
    O2nShaderRule *const list = swap ? gi->shader_swap : gi->shader_depth_off;
    uint32_t *const count = swap ? &gi->shader_swap_count : &gi->shader_depth_off_count;
    const uint32_t room = swap ? O2N_SHADER_SWAP_MAX : O2N_SHADER_DEPTH_OFF_MAX;
    const int opt = take_option(gi, &val);
    const int also = swap && opt > 0 ? take_option(gi, &val) : 0;
    O2nShaderRule rule = {.option = (uint8_t)opt, .also = (uint8_t)also};
    char *rest = val;
    bool ok = opt >= 0 && also >= 0 && *count < room && take_key(&rest, &rule.key);
    if (swap) {
        ok = ok && take_key(&rest, &rule.instead) && rule.instead != rule.key;
    } else {
        for (uint32_t i = 0; ok && i < *count; i++)
            ok = list[i].key != rule.key;
    }
    if (ok)
        list[(*count)++] = rule;
    else
        refuse(r, swap ? O2N_BAD_SHADER_SWAP : O2N_BAD_SHADER_DEPTH_OFF);
}

static void max_aniso_line(Reader *r, char *val)
{
    O2nGameInfo *gi = r->gi;
    int opt = take_option(gi, &val);
    uint32_t n;
    if (opt < 0 || !parse_dec(val, &n) || val[0] == '0' || (n != 1 && n != 2 && n != 4 && n != 8 && n != 16)) {
        refuse(r, O2N_BAD_MAX_ANISO);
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
        refuse(r, O2N_BAD_SCENE_FXAA);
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
        member = o2n_option_value(gi->option[i].name, group) != NULL;
    char full[O2N_OPTION_NAME_MAX];
    if (ok && !member)
        ok = false;
    if (ok && plain) {
        o2n_snprintf(full, sizeof full, "%s:%s", group, plain);
        ok = strlen(group) + 1 + strlen(plain) < O2N_OPTION_NAME_MAX && gi_option_index(gi, full) >= 0;
    }
    if (!ok) {
        refuse(r, O2N_BAD_OPTION);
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
        refuse(r, O2N_BAD_OPTION);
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
        refuse(r, O2N_BAD_EVENTS);
        return;
    }
    gi->event_start[gi->event_count] = da;
    gi->event_end[gi->event_count] = db;
    o2n_strlcpy(gi->event_label[gi->event_count], rest, sizeof gi->event_label[0]);
    gi->event_count++;
}

/* Keeps an entry that was read into the first free place of a list, if it was good. */
static void keep_entry(Reader *r, uint32_t *count, bool good, O2nProfileFault fault)
{
    if (good)
        ++*count;
    else
        refuse(r, fault);
}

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
            refuse(r, O2N_BAD_CODE);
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
        bool ok = x && x != val && (size_t)(x - val) < sizeof a && !gi->scene_step.w;
        if (ok) {
            memcpy(a, val, (size_t)(x - val));
            a[x - val] = 0;
            ok = parse_dec(a, &w) && parse_dec(x + 1, &h) && w >= 1 && w <= 512 && h >= 1 && h <= 512;
        }
        if (ok) {
            gi->scene_step = (O2nSize){(uint16_t)w, (uint16_t)h};
        } else {
            refuse(r, O2N_BAD_SCENE);
        }
    } else if (!strcmp(key, "scene_aim")) {
        if (!gi->scene_aim && parse_dec(val, &n) && n >= 50 && n <= 100)
            gi->scene_aim = (uint8_t)n;
        else
            refuse(r, O2N_BAD_SCENE);
    } else if (!strcmp(key, "size")) {
        refuse(r, O2N_BAD_SIZE_KEY);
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
            refuse(r, O2N_BAD_PRESENT_GATE_KEEP);
    } else if (!strcmp(key, "shader_swap")) {
        shader_line(r, val, true);
    } else if (!strcmp(key, "shader_depth_off")) {
        shader_line(r, val, false);
    } else if (!strcmp(key, "gpu_max_anisotropy")) {
        max_aniso_line(r, val);
    } else if (!strcmp(key, "texture_size")) {
        if (!take_texture_size(val, &gi->texture_size))
            refuse(r, O2N_BAD_TEXTURE_SIZE);
    } else if (!strcmp(key, "render")) {
        if (!take_size(val, &gi->render))
            refuse(r, O2N_BAD_RENDER);
    } else if (!strcmp(key, "dynamic_floor")) {
        if (!take_size(val, &gi->floor))
            refuse(r, O2N_BAD_FLOOR);
    } else if (!strcmp(key, "gpu_swapchain_images")) {
        static const char *const names[] = {"game", "2", "3", "4"};
        int i = find_choice(val, names, 4);
        if (i >= 0)
            gi->swapchain_images = i ? (uint32_t)(i + 1) : 0;
        else
            refuse(r, O2N_BAD_SWAPCHAIN_IMAGES);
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
            refuse(r, O2N_BAD_NVN_COMMAND_MIN);
    } else if (!strcmp(key, "nvn_discard_pool")) {
        if (val[0] != '0' && parse_dec(val, &n) && n >= 1 && n <= 7)
            gi->nvn_discard_pool = n;
        else
            refuse(r, O2N_BAD_NVN_DISCARD);
    } else if (!strcmp(key, "stall_samples")) {
        if (parse_two_numbers(val, 5, 3600, two)) {
            gi->stall_sample_s[0] = two[0];
            gi->stall_sample_s[1] = two[1];
        } else {
            refuse(r, O2N_BAD_STALL_SAMPLES);
        }
    } else if (!strcmp(key, "local_comm_id")) {
        u = strtoull(val, &end, 16);
        if (*val && !*end)
            gi->local_comm_id = u;
    } else if (!strcmp(key, "language")) {
        if (valid_language(val))
            o2n_strlcpy(gi->language, val, sizeof gi->language);
        else
            refuse(r, O2N_BAD_LANGUAGE);
    } else if (!strcmp(key, "romfs_hide")) {
        if (gi->romfs_hide_count < O2N_ROMFS_HIDE_MAX && valid_hide_path(val))
            o2n_strlcpy(gi->romfs_hide[gi->romfs_hide_count++], val, sizeof gi->romfs_hide[0]);
        else
            refuse(r, O2N_BAD_ROMFS_HIDE);
    } else if (!strcmp(key, "event")) {
        event_line(r, val);
    } else if (!strcmp(key, "stall_dump")) {
        keep_entry(r, &gi->stall_dump_count,
                   gi->stall_dump_count < O2N_PEEK_MAX &&
                       o2n_peek_parse(val, &gi->stall_dump[gi->stall_dump_count]),
                   O2N_BAD_STALL_DUMP);
    } else if (!strcmp(key, "game_log")) {
        keep_entry(r, &gi->game_log_count,
                   gi->game_log_count < O2N_GAME_LOG_MAX &&
                       o2n_patch_parse_entry(val, &gi->game_log[gi->game_log_count]),
                   O2N_BAD_GAME_LOG);
    } else if (!strcmp(key, "probe")) {
        keep_entry(r, &gi->probe_count,
                   gi->probe_count < O2N_PROBE_MAX &&
                       o2n_patch_parse_entry(val, &gi->probe[gi->probe_count]),
                   O2N_BAD_PROBE);
    } else if (!strcmp(key, "probe_if")) {
        keep_entry(r, &gi->probe_if_count,
                   gi->probe_if_count < O2N_PROBE_MAX &&
                       o2n_peek_parse_cond(val, &gi->probe_if[gi->probe_if_count]),
                   O2N_BAD_PROBE_IF);
    } else if (!strcmp(key, "probe_values")) {
        keep_entry(r, &gi->probe_values_count,
                   gi->probe_values_count < O2N_PROBE_MAX &&
                       o2n_peek_parse_value(val, &gi->probe_values[gi->probe_values_count]),
                   O2N_BAD_PROBE_VALUES);
    } else if (!strcmp(key, "gpu_bisect")) {
        if (!o2n_bisect_add_keys(val, gi->bisect, &gi->bisect_n, O2N_BISECT_MAX))
            refuse(r, O2N_BAD_BISECT);
    } else if (!strcmp(key, "gpu_bisect_ms")) {
        if (val[0] != '+' && parse_num_in(val, 100, 60000, &n) && parse_dec(val, &n))
            gi->bisect_ms = n;
        else
            refuse(r, O2N_BAD_BISECT);
    } else if (!strcmp(key, "gpu_skip")) {
        if (!o2n_bisect_add_keys(val, gi->skip, &gi->skip_n, 64))
            refuse(r, O2N_BAD_SKIP);
    } else if (!strcmp(key, "upscale")) {
        upscale_line(r, val);
    } else if (!strcmp(key, "scene_upscale")) {
        on_flag_line(r, val, &gi->scene_upscale);
    } else if (!strcmp(key, "upscale_always")) {
        on_flag_line(r, val, &gi->upscale_always);
    } else if (!strcmp(key, "scene_fxaa")) {
        fxaa_line(r, val);
    } else {
        for (uint32_t i = 0; i < O2N_ARRAY_SIZE(k_gone_keys); i++) {
            if (!strcmp(key, k_gone_keys[i].name) && !gi->bad_line[O2N_BAD_GONE_KEY]) {
                refuse(r, O2N_BAD_GONE_KEY);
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

uint64_t o2n_profile_load(O2nGameInfo *gi, const char *path)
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
    if (r.keep_line && !gi->present_gate.on) {
        r.line = r.keep_line;
        refuse(&r, O2N_BAD_PRESENT_GATE_KEEP);
    }
    return gi->title_id;
}

/* ---------------------------------------------------------------------- */
/* Settings and profile together                                            */
/* ---------------------------------------------------------------------- */

/* The index of the upscale group's member that upscaling names, or -1. */
static int upscale_member(const O2nGameInfo *gi, const O2nConfig *cfg)
{
    for (uint32_t i = 0; cfg && i < gi->option_count; i++) {
        const char *value = o2n_option_value(gi->option[i].name, gi->upscale_group);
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

/* What the player's line for this option says, or else otherwise. */
static O2nOptionState own_line(const O2nConfig *cfg, const char *name, bool otherwise)
{
    const int line = cfg ? cfg_option_index(cfg, name) : -1;
    if (line < 0)
        return (O2nOptionState){.on = otherwise};
    return (O2nOptionState){.on = cfg->option_on[line], .chosen = true};
}

bool o2n_option_same_choice(const O2nGameInfo *gi, uint32_t a, uint32_t b)
{
    return a == b || same_group(gi->option[a].name, gi->option[b].name);
}

/* Of a group one member is on: the first, in the profile's order, that a line turns on.
   Lines that turn members off leave none; only without any line the defaults count. */
static O2nOptionState in_group(const O2nGameInfo *gi, const O2nConfig *cfg, uint32_t k)
{
    O2nOptionState state = {.on = gi->option[k].default_on};
    for (uint32_t m = 0; m < gi->option_count; m++) {
        if (!o2n_option_same_choice(gi, m, k))
            continue;
        const O2nOptionState line = own_line(cfg, gi->option[m].name, false);
        if (line.on)
            return (O2nOptionState){.on = m == k, .chosen = true};
        if (line.chosen)
            state = line;
    }
    return state;
}

O2nOptionState o2n_option_state(const O2nGameInfo *gi, const O2nConfig *cfg, uint32_t k)
{
    if (k >= gi->option_count)
        return (O2nOptionState){0};
    const O2nOption *const opt = &gi->option[k];
    if (o2n_option_value(opt->name, gi->upscale_group)) {
        /* The upscaling setting decides, not an option line. */
        const int named = upscale_member(gi, cfg);
        const int member = named < 0 ? plain_member(gi) : named;
        return (O2nOptionState){.on = member == (int)k,
                                .chosen = cfg && (cfg->chosen & O2N_CHOSE_UPSCALING)};
    }
    if (strchr(opt->name, ':'))
        return in_group(gi, cfg, k);
    return own_line(cfg, opt->name, opt->default_on);
}

/* The sizes on offer are all 16 to 9: so many times 32 x 18. */
#define WIDE(n) {(n) * 32, (n) * 18}
static const O2nSize k_sizes[O2N_RENDER_SIZE_MAX] = {
    WIDE(40), WIDE(36), WIDE(32), WIDE(30), WIDE(27), WIDE(24),
    WIDE(22), WIDE(20), WIDE(18), WIDE(16), WIDE(14), WIDE(13),
};
#undef WIDE

/* A size the game's scene can be drawn at: the same whole number of its steps below the
   largest in width and height. A game without steps has the largest only. */
static bool on_scene_step(const O2nGameInfo *gi, const O2nSize *size)
{
    const uint32_t less_w = k_sizes[0].w - size->w, less_h = k_sizes[0].h - size->h;
    const uint32_t step_w = gi->scene_step.w, step_h = gi->scene_step.h;
    if (!step_w || !step_h)
        return !less_w && !less_h;
    if (less_w % step_w || less_h % step_h)
        return false;
    return less_w / step_w == less_h / step_h;
}

O2nSizeList o2n_sizes_offered(const O2nGameInfo *gi)
{
    O2nSizeList offered = {0};
    for (uint32_t i = 0; i < O2N_RENDER_SIZE_MAX; i++) {
        if (on_scene_step(gi, &k_sizes[i]))
            offered.size[offered.count++] = k_sizes[i];
    }
    return offered;
}

uint32_t o2n_size_within(const O2nSizeList *offered, O2nSize room)
{
    uint32_t at = 0;
    while (at + 1 < offered->count &&
           (offered->size[at].w > room.w || offered->size[at].h > room.h))
        at++;
    return at;
}

O2nSmoothing o2n_smoothing(const O2nGameInfo *gi, const O2nConfig *cfg)
{
    O2nSmoothing s = {
        .member = upscale_member(gi, cfg), .picture = O2N_UP_NONE, .scene = O2N_UP_NONE};
    /* A game with upscaling among its own options does it in its scene, not at present. */
    if (cfg && !gi->upscale_group[0])
        s.picture = o2n_up_from_name(cfg->upscaling);
    if (gi->scene_upscale && s.member >= 0)
        s.scene = o2n_up_from_name(cfg->upscaling);
    s.fxaa = gi->scene_fxaa &&
             (gi->scene_fxaa_opt == 0 || o2n_option_on(gi, cfg, gi->scene_fxaa_opt - 1));
    return s;
}

/* Whether the player left a setting open. */
static bool left_open(const O2nConfig *cfg, uint32_t setting)
{
    return !(cfg->chosen & setting);
}

void o2n_config_game_defaults(O2nConfig *cfg, const O2nGameInfo *gi)
{
    /* 0: the profile has no size either, and the general default stays. */
    if (left_open(cfg, O2N_CHOSE_RENDER) && gi->render.w)
        cfg->render = gi->render;
    if (left_open(cfg, O2N_CHOSE_FLOOR) && gi->floor.w)
        cfg->floor = gi->floor;
    if (left_open(cfg, O2N_CHOSE_DYNAMIC))
        cfg->dynamic = !gi->dynamic_off;
    if (left_open(cfg, O2N_CHOSE_TEXTURE_SIZE))
        cfg->texture_size = gi->texture_size;
    if (left_open(cfg, O2N_CHOSE_RAM_COMPRESSION))
        cfg->ram_compression = gi->ram_compression;
    if (left_open(cfg, O2N_CHOSE_FOURTH_CORE))
        cfg->fourth_core = gi->fourth_core;
    if (left_open(cfg, O2N_CHOSE_ONLINE_EVENTS))
        cfg->online_events = gi->online_events;
    if (left_open(cfg, O2N_CHOSE_UPSCALING)) {
        /* The first member of the upscale group that is on by default. */
        const char *upscaler = NULL;
        for (uint32_t i = 0; !upscaler && i < gi->option_count; i++) {
            if (gi->option[i].default_on)
                upscaler = o2n_option_value(gi->option[i].name, gi->upscale_group);
        }
        o2n_strlcpy(cfg->upscaling, upscaler ? upscaler : "", sizeof cfg->upscaling);
    }
}

bool o2n_config_reset(O2nConfig *cfg, const O2nGameInfo *gi, const char *path)
{
    if (!o2n_file_remove(path))
        return false;
    o2n_config_defaults(cfg);
    if (gi)
        o2n_config_game_defaults(cfg, gi);
    return true;
}

/* ---------------------------------------------------------------------- */
/* The scene size                                                           */
/* ---------------------------------------------------------------------- */

/* What the profile's scene_size lines write: a bit for each O2nSceneValue, and one for
   sizes that stand between the scene's and the floor. */
#define WRITES(value) (1u << (value))
#define WRITES_RANKS (1u << 31)
#define WRITES_LIVE (WRITES(O2N_SCENE_LIVE_LO) | WRITES(O2N_SCENE_LIVE_HI))

static uint32_t scene_writes(const O2nGameInfo *gi)
{
    uint32_t writes = 0;
    for (uint32_t i = 0; i < gi->scene_word_count; i++)
        writes |= WRITES(gi->scene_word[i].value) | (gi->scene_word[i].ranks ? WRITES_RANKS : 0);
    return writes;
}

/* How many size steps lie between two widths. */
static uint32_t steps_between(const O2nGameInfo *gi, uint32_t wide, uint32_t narrow)
{
    return gi->scene_step.w ? (wide - narrow) / gi->scene_step.w : 0;
}

O2nScene o2n_scene(const O2nGameInfo *gi, const O2nConfig *cfg)
{
    if (!gi->scene_word_count)
        return (O2nScene){0};
    O2nConfig as_profile;
    if (!cfg) {
        o2n_config_defaults(&as_profile);
        o2n_config_game_defaults(&as_profile, gi);
        cfg = &as_profile;
    }

    const uint32_t writes = scene_writes(gi);
    const bool can_change = gi->scene_gpu_time.on ||
                            (writes & (WRITES(O2N_SCENE_DYN) | WRITES_LIVE | WRITES_RANKS));
    const O2nSizeList offered = o2n_sizes_offered(gi);
    const uint32_t chosen = o2n_size_within(&offered, cfg->render);
    uint32_t lowest = o2n_size_within(&offered, cfg->floor);
    if (lowest == 0 && offered.count > 1)
        lowest = 1; /* the largest size is no floor */
    const uint16_t fps = (uint16_t)cfg->fps_limit;
    const bool dynamic = cfg->dynamic && fps && lowest > chosen && can_change;
    const bool upscaled = upscale_member(gi, cfg) >= 0;
    const O2nSize scene = offered.size[chosen];
    return (O2nScene){
        .on = true,
        .can_change = can_change,
        .live = (writes & WRITES_LIVE) != 0,
        .dynamic = dynamic,
        .upscaled = upscaled,
        .scene = scene,
        .picture = upscaled && !gi->upscale_always ? offered.size[0] : scene,
        .floor = dynamic ? offered.size[lowest] : scene,
        .fps = fps,
        .aim = gi->scene_aim ? gi->scene_aim : 100,
    };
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

/* A word of the profile with a number in it, a whole one or a float, as its line says. A
   word that is all number has room for any; an instruction has 16 bits of it. */
static bool number_word(const O2nSceneWord *s, uint32_t whole, float real, uint32_t *word,
                        char *err, size_t errsz)
{
    const O2nPatch *const at = &s->place;
    const uint32_t bits = s->as_float ? float_bits(real) : whole;
    if (!at->new_word) {
        *word = bits;
        return true;
    }
    if (!s->as_float) {
        if (whole > 0xffffu) {
            o2n_refuse(err, errsz, "scene_size %s+0x%x: %u does not fit an immediate",
                       at->module, (unsigned)at->offset, (unsigned)whole);
            return false;
        }
        *word = with_imm(at->new_word, whole);
        return true;
    }
    /* The immediate holds a float's high half. A frame budget (33.33 ms at 30 fps) rounds
       down to fit, a hair short of the full frame; a size has to fit exactly. */
    if (s->value != O2N_SCENE_FPS && bits << 16) {
        o2n_refuse(err, errsz,
                   "scene_size %s+0x%x: float bits 0x%08x exceed a single immediate",
                   at->module, (unsigned)at->offset, (unsigned)bits);
        return false;
    }
    *word = with_imm(at->new_word, bits >> 16);
    return true;
}

/* The width or height that a line asks for: the picture's, or with ranks the one that far
   on the way from the scene's size down to the floor, on the nearest step. */
static uint32_t side_for(const O2nGameInfo *gi, const O2nScene *scene, const O2nSceneWord *s)
{
    const bool height = s->value == O2N_SCENE_HEIGHT;
    if (!s->ranks)
        return height ? scene->picture.h : scene->picture.w;
    const uint32_t down =
        scene->dynamic ? steps_between(gi, scene->scene.w, scene->floor.w) : 0;
    const uint32_t steps = (down * s->rank * 2u + s->ranks) / (2u * s->ranks);
    return height ? scene->scene.h - steps * gi->scene_step.h
                  : scene->scene.w - steps * gi->scene_step.w;
}

/* The word to write for a scene_size line; false, with err, when it cannot hold it. */
static bool scene_word(const O2nGameInfo *gi, const O2nScene *scene, const O2nSceneWord *s,
                       uint64_t live_size, uint32_t *word, char *err, size_t errsz)
{
    const uint32_t fps = scene->fps;
    switch (s->value) {
    case O2N_SCENE_WIDTH:
    case O2N_SCENE_HEIGHT: {
        const uint32_t side = side_for(gi, scene, s);
        return number_word(s, side, (float)side, word, err, errsz);
    }
    case O2N_SCENE_FPS: /* as a float it is the frame's budget, the share to fill counted in */
        return number_word(s, fps, (float)fps * 100.0f / (float)scene->aim, word, err, errsz);
    case O2N_SCENE_INTERVAL: {
        /* how many refreshes of 60 a frame stays, rounded up */
        const uint32_t refreshes = fps ? (60u + fps - 1u) / fps : 1u;
        return number_word(s, refreshes, (float)refreshes, word, err, errsz);
    }
    case O2N_SCENE_FLOOR_LO:
    case O2N_SCENE_FLOOR_HI: {
        /* one of the two instructions that load the lowest scale */
        const uint32_t scale = float_bits((float)scene->floor.w / (float)scene->scene.w);
        *word = with_imm(s->place.new_word,
                         s->value == O2N_SCENE_FLOOR_HI ? scale >> 16 : scale & 0xffffu);
        return true;
    }
    case O2N_SCENE_LIVE_LO:
        *word = (uint32_t)live_size;
        return true;
    case O2N_SCENE_LIVE_HI:
        *word = (uint32_t)(live_size >> 32);
        return true;
    default: /* fixed, dyn: as written in the profile */
        *word = s->place.new_word;
        return true;
    }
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

bool o2n_patch_plan(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nScene *scene,
                    uint64_t live_size, O2nPatchPlan *plan, char *err, size_t errsz)
{
    if (err && errsz)
        *err = 0;
    plan->count = plan->scene_count = 0;
    for (const O2nPatch *p = gi->patch; p != gi->patch + gi->patch_count; p++) {
        if (p->option && !o2n_option_on(gi, cfg, p->option - 1u))
            continue;
        if (plan->count == plan->room) {
            o2n_refuse(err, errsz, "patch %s+0x%x: no room for it", p->module,
                       (unsigned)p->offset);
            return false;
        }
        plan->patch[plan->count++] = *p;
    }
    const uint32_t before = plan->count;
    /* Without dynamic resolution the lines that only serve it keep the game's words. */
    const uint32_t left_out = scene->dynamic
                                  ? 0
                                  : WRITES(O2N_SCENE_DYN) | WRITES(O2N_SCENE_FPS) |
                                        WRITES(O2N_SCENE_FLOOR_LO) | WRITES(O2N_SCENE_FLOOR_HI);
    for (uint32_t i = 0; i < gi->scene_word_count; i++) {
        const O2nSceneWord *const s = &gi->scene_word[i];
        if (left_out & WRITES(s->value))
            continue;
        if (plan->count == plan->room) {
            o2n_refuse(err, errsz, "scene patch table full at %s+0x%x (capacity %u)",
                       s->place.module, (unsigned)s->place.offset,
                       (unsigned)(plan->room - before));
            return false;
        }
        uint32_t word;
        if (!scene_word(gi, scene, s, live_size, &word, err, errsz))
            return false;
        plan->patch[plan->count] = s->place;
        plan->patch[plan->count++].new_word = word;
    }
    plan->scene_count = plan->count - before;
    const O2nPatch *twice = written_twice(plan->patch, plan->count);
    if (twice) {
        o2n_refuse(err, errsz, "%s+0x%x is patched twice", twice->module,
                   (unsigned)twice->offset);
        return false;
    }
    return true;
}
