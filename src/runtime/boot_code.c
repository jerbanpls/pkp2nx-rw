/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The game's code, changed while its modules are still data in the heap:
   first the instructions a Switch 1 lacks (o2n/rewrite.h), then the hooks that
   lead SDK functions into the runtime, then the profile's patches. The result
   is mapped as code. What is written later is checked against what the steps
   before left. */

#include "boot_priv.h"

#include <stdarg.h>
#include <stdio.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "o2n/gamelog.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/gift.h"
#include "o2n/hook.h"
#include "o2n/modhook.h"
#include "o2n/movie.h"
#include "o2n/s2only.h"
#include "o2n/upscale.h"
#include "o2n/vdec.h"
#include "o2n/zerofill.h"

#define CODE_GUARD 0x10000
#define WHY 160

static O2nRewriteTarget g_t; /* the patch area, and the text being rewritten */
static char g_why[WHY];      /* why a step failed */

static bool code_fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static bool code_fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    o2n_vsnprintf(g_why, sizeof(g_why), fmt, ap);
    va_end(ap);
    return false;
}

static bool module_fail(const O2nModuleLayout *ml, const char *why)
{
    char text[WHY];
    o2n_strlcpy(text, why, sizeof(text));
    return code_fail("%s: %s", ml->name, text);
}

/* --- places in the modules ------------------------------------------------- */

static const O2nModuleLayout *module_named(const char *name)
{
    for (uint32_t m = 0; m < g_boot.lay.count; m++) {
        if (strcmp(g_boot.lay.mod[m].name, name) == 0) {
            return &g_boot.lay.mod[m];
        }
    }
    return NULL;
}

static uint64_t module_addr(const O2nModuleLayout *ml)
{
    return g_boot.dst + ml->offset;
}

static uint64_t text_size(const O2nModuleLayout *ml)
{
    return ml->hdr.seg[0].size;
}

uint64_t boot_text(void *ctx, const char *name, uint32_t *size)
{
    uint64_t addr = 0;
    uint32_t bytes = 0;
    if (strcmp(name, O2N_PATCH_CAVE) == 0) {
        addr = g_boot.cave;
        bytes = addr ? g_boot.cave_bytes : 0;
    } else {
        const O2nModuleLayout *ml = module_named(name);
        if (!ml) {
            return 0;
        }
        addr = module_addr(ml);
        bytes = (uint32_t)text_size(ml);
    }
    if (size) {
        *size = bytes;
    }
    return addr;
}

/* The runtime address of a symbol that any module defines; 0: none. Once the
   code is mapped, the heap copy cannot be read, so its image is. */
static uint64_t symbol(const char *name, bool object)
{
    const uint64_t images = g_boot.code_mapped ? g_boot.dst : g_boot.src;
    for (uint32_t m = 0; m < g_boot.lay.count; m++) {
        const O2nModuleLayout *ml = &g_boot.lay.mod[m];
        const uint8_t *img = (const uint8_t *)(uintptr_t)(images + ml->offset);
        const uint64_t off = object ? o2n_hook_find_object(img, ml->size, &ml->hdr, name)
                                    : o2n_hook_find(img, ml->size, &ml->hdr, name);
        if (off) {
            return module_addr(ml) + off;
        }
    }
    return 0;
}

/* For the mods (O2nModHost.sdk_symbol): any thread, any time after boot. */
uint64_t o2n_boot_sdk_symbol(const char *name)
{
    return name ? symbol(name, false) : 0;
}

/* --- hook tables ----------------------------------------------------------- */

/* Leads each function of the table that a module defines to its target.
   done[]: which ones are; those set on entry are left alone. Returns how many
   were installed, or -1. */
static int install_table(const char *what, const O2nHookDef *defs, uint32_t n, bool *done)
{
    int total = 0;
    for (uint32_t m = 0; m < g_boot.lay.count; m++) {
        const O2nModuleLayout *ml = &g_boot.lay.mod[m];
        char why[WHY];
        const int k = o2n_hook_install(boot_image(ml), ml->size, &ml->hdr, module_addr(ml), &g_t,
                                       defs, n, done, why, sizeof(why));
        if (k < 0) {
            module_fail(ml, why);
            return -1;
        }
        if (k > 0) {
            O2N_INFO("%-8s %d %s hook(s) installed", ml->name, k, what);
        }
        total += k;
    }
    return total;
}

/* A video decoder of the SDK that the runtime replaces whole: the game must
   never mix the SDK's part with the runtime's. So every function of it, and
   every SDK function that the runtime's calls, has to be there. */
typedef struct {
    const char *tag, *whole, *functions, *hooks; /* for the log */
    const char *no_function, *no_symbol;         /* what follows if one lacks */
    const O2nHookDef *defs;
    const uint32_t *def_count;
    const bool *optional; /* per function; NULL: none is */
    const O2nHookSym *syms;
    const uint32_t *sym_count;
    bool tell_optional;
} Decoder;

typedef struct {
    uint32_t found, required;
    const char *function, *symbol; /* the first one missing */
    bool whole;
} Decided;

static const Decoder k_movie = {
    .tag = "movie",
    .whole = "movie::Decoder",
    .functions = "movie::Decoder functions",
    .hooks = "movie decoder",
    .no_function = "the SDK's decoder stays, and it needs the Switch 2's video decoder",
    .no_symbol = "the SDK's decoder stays, and it needs the Switch 2's video decoder",
    .defs = g_o2n_movie_hooks,
    .def_count = &g_o2n_movie_hook_count,
    .syms = g_o2n_movie_syms,
    .sym_count = &g_o2n_movie_sym_count,
    .tell_optional = true,
};

static const Decoder k_vdec = {
    .tag = "vdec",
    .whole = "nn::codec video decoder",
    .functions = "nn::codec decoder functions",
    .hooks = "nn::codec decoder",
    .no_function = "the SDK's decoder stays, and it needs the Switch 2's decoder service",
    .no_symbol = "the SDK's decoder stays",
    .defs = g_o2n_vdec_hooks,
    .def_count = &g_o2n_vdec_hook_count,
    .optional = g_o2n_vdec_hook_optional,
    .syms = g_o2n_vdec_syms,
    .sym_count = &g_o2n_vdec_sym_count,
};

/* Looks for all of it; the symbols' addresses go into sdk, the decoder's
   struct of them. */
static Decided decoder_look(const Decoder *d, void *sdk)
{
    Decided is = {0};
    for (uint32_t k = 0; k < *d->def_count; k++) {
        if (d->optional && d->optional[k]) {
            continue;
        }
        is.required++;
        if (symbol(d->defs[k].name, false)) {
            is.found++;
        } else if (!is.function) {
            is.function = d->defs[k].name;
        }
    }
    if (!is.found || is.function) {
        return is;
    }
    for (uint32_t k = 0; k < *d->sym_count; k++) {
        const O2nHookSym *y = &d->syms[k];
        const uint64_t addr = symbol(y->name, y->object);
        if (!addr && !y->optional) {
            is.symbol = y->name;
            return is;
        }
        if (!addr && d->tell_optional) {
            O2N_INFO("%s: optional SDK function %s not found", d->tag, y->name);
        }
        memcpy((char *)sdk + y->off, &addr, sizeof(addr));
    }
    is.whole = true;
    return is;
}

/* Returns the hooks installed: 0 when the SDK's decoder stays, -1 on failure. */
static int decoder_install(const Decoder *d, const Decided *is)
{
    if (!is->found) {
        O2N_INFO("%s: the game has no %s", d->tag, d->whole);
        return 0;
    }
    if (is->function) {
        O2N_ERR("%s: %u of %u %s found (no %s); %s", d->tag, is->found, is->required,
                d->functions, is->function, d->no_function);
        return 0;
    }
    if (is->symbol) {
        O2N_ERR("%s: the game does not define %s, which the runtime's decoder calls; %s", d->tag,
                is->symbol, d->no_symbol);
        return 0;
    }
    bool done[O2N_HOOK_TABLE_MAX] = {false};
    if (*d->def_count > O2N_ARRAY_SIZE(done)) {
        code_fail("%s: %u hooks, flags for %u", d->tag, *d->def_count,
                  (unsigned)O2N_ARRAY_SIZE(done));
        return -1;
    }
    return install_table(d->hooks, d->defs, *d->def_count, done);
}

/* The hooks for the profile's events and for the clock replace their SDK
   functions, so each needs its setting; the clock's are always in once the
   runtime knows the game's clock (o2n_s2_clock_live). */
static bool hook_wanted(const char *name)
{
    static const struct {
        const char *name;
        bool online, clock; /* either one of these settings */
    } k_needs[] = {{O2N_S2_EV_NIFM_AVAILABLE, true, false},
                   {O2N_S2_EV_NIFM_ADDRESS, true, false},
                   {O2N_S2_EV_NTC_RESULT, true, false},
                   {O2N_S2_EV_BCAT_RESULT, true, false},
                   {O2N_S2_EV_USER_TIME, false, true},
                   {O2N_S2_EV_NET_TIME, true, true},
                   {O2N_S2_EV_NET_NOW, true, true}};
    const O2nConfig *cfg = g_boot.cfg;
    if (strncmp(name, "_ZN2nn4bcat", 11) == 0) { /* Mystery Gift (o2n/gift.h) */
        return cfg->online_events && o2n_gift_cache()->files > 0;
    }
    for (size_t k = 0; k < O2N_ARRAY_SIZE(k_needs); k++) {
        if (strcmp(name, k_needs[k].name) == 0) {
            return (k_needs[k].online && cfg->online_events) ||
                   (k_needs[k].clock && (cfg->clock_date || o2n_s2_clock_live()));
        }
    }
    return true;
}

static bool install_graphics(bool runtime_vdec)
{
    bool done[O2N_HOOK_TABLE_MAX] = {false};
    const uint32_t n = g_o2n_gfx_hook_count;
    if (n > O2N_ARRAY_SIZE(done)) {
        return code_fail("graphics: %u hooks, flags for %u", n, (unsigned)O2N_ARRAY_SIZE(done));
    }
    for (uint32_t k = 0; k < n; k++) {
        const char *name = g_o2n_gfx_hooks[k].name;
        done[k] = !hook_wanted(name);
        /* The table stops the game at nn::codec calls; not where the runtime's
           decoder answers them. */
        for (uint32_t v = 0; runtime_vdec && !done[k] && v < g_o2n_vdec_hook_count; v++) {
            done[k] = strcmp(name, g_o2n_vdec_hooks[v].name) == 0;
        }
    }
    if (install_table("graphics", g_o2n_gfx_hooks, n, done) < 0) {
        return false;
    }
    for (uint32_t k = 0; k < n; k++) {
        if (!done[k]) {
            O2N_INFO("graphics hook %s: no module defines it", g_o2n_gfx_hooks[k].name);
        }
    }
    return true;
}

/* Mystery Gift (o2n/gift.h): the user's own gift files,
   <game folder>/gifts/<directory>/<file>, read once here so that the game's
   delivery cache calls never touch the SD card. Names that fail the delivery
   cache's rule (and hidden files such as .DS_Store), folders inside a
   directory, and files over the size limits are skipped and counted. */
static void load_gifts(void)
{
    char root[O2N_PATH_MAX + 48];
    snprintf(root, sizeof(root), "%s/gifts", g_boot.dir);
    DIR *top = opendir(root);
    if (!top) {
        return;
    }
    O2nGiftCache *c = o2n_gift_cache();
    int skipped = 0;
    struct dirent *de;
    while ((de = readdir(top)) != NULL) {
        if (de->d_name[0] == '.') {
            continue;
        }
        char sub[sizeof(root) + O2N_GIFT_NAME + 2];
        DIR *d = NULL;
        if (o2n_gift_name_ok(de->d_name)) {
            snprintf(sub, sizeof(sub), "%s/%.31s", root, de->d_name);
            d = opendir(sub);
        }
        if (!d) {
            skipped++;
            continue;
        }
        struct dirent *fe;
        while ((fe = readdir(d)) != NULL) {
            if (fe->d_name[0] == '.') {
                continue;
            }
            char path[sizeof(sub) + O2N_GIFT_NAME + 2];
            struct stat st;
            if (!o2n_gift_name_ok(fe->d_name) ||
                snprintf(path, sizeof(path), "%s/%s", sub, fe->d_name) >= (int)sizeof(path) ||
                stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
                (uint64_t)st.st_size > O2N_GIFT_MAX_FILE) {
                skipped++;
                continue;
            }
            size_t n = (size_t)st.st_size;
            uint8_t *buf = NULL;
            if (n) {
                buf = malloc(n);
                FILE *f = buf ? fopen(path, "rb") : NULL;
                bool ok = f && fread(buf, 1, n, f) == n;
                if (f) {
                    fclose(f);
                }
                if (!ok) {
                    free(buf);
                    skipped++;
                    continue;
                }
            }
            if (o2n_gift_add(c, de->d_name, fe->d_name, buf, n) != 0) {
                free(buf);
                skipped++;
            }
        }
        closedir(d);
    }
    closedir(top);
    O2N_INFO("gifts: %s: %d directories, %d files, %llu bytes, %d skipped", root, c->dirs,
             c->files, (unsigned long long)c->bytes, skipped);
}

/* What the runtime's stand-ins for SDK functions need to know of the SDK. */
static void sdk_functions(void)
{
    const O2nS2Nifm nifm = {symbol(O2N_S2_NIFM_GENERAL_SERVICE, false),
                            symbol(O2N_S2_NIFM_CONVERT_V1, false)};
    o2n_s2_nifm_set_sdk(&nifm);
    O2nS2Events ev = {.user_time = symbol(O2N_S2_EV_USER_TIME, false)};
    if (ev.user_time) {
        ev.user_time_code =
            (const uint32_t *)(uintptr_t)(g_boot.src + (ev.user_time - g_boot.dst));
    }
    o2n_s2_events_set(&ev, g_boot.cfg->online_events, g_boot.cfg->clock_date);
    if (g_boot.cfg->online_events) {
        load_gifts();
    }
    if (R_SUCCEEDED(nifmInitialize(NifmServiceType_User))) {
        u32 ip = 0;
        if (R_SUCCEEDED(nifmGetCurrentIpAddress(&ip)) && ip) {
            o2n_s2_nifm_set_ip(ip);
        }
        nifmExit();
    }
    o2n_mods_set_cloud(g_boot.cfg->cloud_host, g_boot.cfg->cloud_time_port);
    o2n_gfx_set_attach_event(symbol(O2N_SDK_ATTACH_EVENT, false));
}

/* The SDK's memset, for zero fills of lazy memory (o2n/zerofill.h): the sdk
   module's, or else the first there is. The hook takes over its first
   instruction, which has to be the cbz it knows. */
static bool install_memset(void)
{
    const O2nModuleLayout *ml = module_named("sdk");
    uint64_t off = ml ? o2n_hook_find(boot_image(ml), ml->size, &ml->hdr, "memset") : 0;
    for (uint32_t m = 0; !off && m < g_boot.lay.count; m++) {
        ml = &g_boot.lay.mod[m];
        off = o2n_hook_find(boot_image(ml), ml->size, &ml->hdr, "memset");
    }
    if (!off) {
        return true;
    }
    const uint32_t first = o2n_rd32(boot_image(ml) + off);
    if (!o2n_zero_fill_entry_ok(first)) {
        O2N_INFO("%-8s memset begins with 0x%08x, not cbz x2: zero fills are not "
                 "hooked",
                 ml->name, first);
        return true;
    }
    char why[96];
    if (!o2n_hook_install_at(boot_image(ml), text_size(ml), module_addr(ml), &g_t, off, 0,
                             (uint64_t)(uintptr_t)o2n_memset_entry, why, sizeof(why))) {
        return code_fail("%s memset: %s", ml->name, why);
    }
    g_o2n_zero_fill.body = module_addr(ml) + off + 4;
    O2N_INFO("%-8s memset hooked for zero fills of lazy memory", ml->name);
    return true;
}

/* --- the profile's places: game_log, probes -------------------------------- */

/* A probe may sit on a word that a patch of the profile changes. The patch is
   then written before the probe, whose veneer runs the patched instruction,
   and is left out when the patches are. */
#define PREWRITTEN_MAX 4
static const O2nPatch *g_prewritten[PREWRITTEN_MAX];
static uint32_t g_prewritten_n;

static bool same_word(const O2nPatch *a, const O2nPatch *b)
{
    return a->offset == b->offset && a->old_word == b->old_word && a->new_word == b->new_word &&
           strcmp(a->module, b->module) == 0;
}

/* The patch, always on and no branch, from `have` to the word the probe g
   names. */
static const O2nPatch *patch_under(const O2nPatch *g, uint32_t have)
{
    O2nPatch want = *g;
    want.old_word = have;
    want.new_word = g->old_word;
    for (uint32_t k = 0; k < g_boot.gi->patch_count; k++) {
        const O2nPatch *p = &g_boot.gi->patch[k];
        if (!p->option && !p->branch && same_word(p, &want)) {
            return p;
        }
    }
    return NULL;
}

static uint32_t drop_prewritten(O2nPatch *use, uint32_t n)
{
    uint32_t kept = 0;
    for (uint32_t i = 0; i < n; i++) {
        bool written = false;
        for (uint32_t j = 0; j < g_prewritten_n && !written; j++) {
            written = same_word(&use[i], g_prewritten[j]);
        }
        if (!written) {
            if (kept != i) {
                use[kept] = use[i];
            }
            kept++;
        }
    }
    return kept;
}

/* Leads the instruction at g's place, which must be the word g names, to
   target through veneer `index`. */
static bool install_place(const char *what, const O2nPatch *g, uint32_t index, bool probe)
{
    const O2nModuleLayout *ml = module_named(g->module);
    if (!ml) {
        return code_fail("%s %s+0x%x: the game has no module %s", what, g->module, g->offset,
                         g->module);
    }
    if (g->offset >= text_size(ml)) {
        return code_fail("%s %s+0x%x: not in its text", what, g->module, g->offset);
    }
    uint8_t *img = boot_image(ml);
    const uint32_t have = o2n_rd32(img + g->offset);
    if (have != g->old_word) {
        const O2nPatch *p = probe ? patch_under(g, have) : NULL;
        if (!p || g_prewritten_n == PREWRITTEN_MAX) {
            return code_fail("%s %s+0x%x: the word there is 0x%08x, not 0x%08x", what, g->module,
                             g->offset, have, g->old_word);
        }
        o2n_wr32(img + g->offset, p->new_word);
        g_prewritten[g_prewritten_n++] = p;
        O2N_INFO("%s %s+0x%x: on the word of the profile's patch (0x%08x -> 0x%08x), written "
                 "first",
                 what, g->module, g->offset, p->old_word, p->new_word);
    }
    char why[112];
    const bool in = probe ? o2n_hook_install_probe_at(img, text_size(ml), module_addr(ml), &g_t,
                                                      g->offset, index,
                                                      (uint64_t)(uintptr_t)o2n_probe_entry, why,
                                                      sizeof(why))
                          : o2n_hook_install_at(img, text_size(ml), module_addr(ml), &g_t,
                                                g->offset, index,
                                                (uint64_t)(uintptr_t)o2n_game_log_entry, why,
                                                sizeof(why));
    return in || code_fail("%s %s+0x%x: %s", what, g->module, g->offset, why);
}

static const char *note_of(const O2nPatch *g)
{
    return g->note[0] ? g->note : "no note";
}

/* Those of modules loaded later are ldr:ro's (o2n_ro_set_entries). */
static bool install_places(void)
{
    for (uint32_t k = 0; k < g_boot.gi->game_log_count; k++) {
        const O2nPatch *g = &g_boot.gi->game_log[k];
        if (o2n_patch_is_nro(g->module)) {
            continue;
        }
        if (!install_place("game_log", g, k, false)) {
            return false;
        }
        O2N_INFO("game_log %s+0x%x: the game's debug print goes to the log (%s)", g->module,
                 g->offset, note_of(g));
    }
    for (uint32_t k = 0; k < g_boot.probe_n; k++) {
        const O2nPatch *g = &g_boot.probes[k];
        const char *what = k == g_boot.gate_slot    ? "present_gate"
                           : k == g_boot.load_slot  ? "scene_gpu_time"
                           : k == g_boot.steps_slot ? "frame_steps"
                                                    : "probe";
        if (o2n_patch_is_nro(g->module)) {
            continue;
        }
        if (!install_place(what, g, k, true)) {
            return false;
        }
        O2N_INFO("%s %s+0x%x: installed (%s)", what, g->module, g->offset, note_of(g));
    }
    return true;
}

/* --- vibration ------------------------------------------------------------- */

/* The Switch 2 SDK sends Joy-Con 2 vibration commands (hid 213 and 214) unless
   its "Nx compatible" mode is on; a Switch 1's hid has only the Nx ones (201
   and 206). The mode is one byte that a setter in nn::hid::detail writes. It
   is set in the image: a call of the setter would need the PLT, which the
   game's rtld fills only at entry. */
#define VIB_SETTER "_ZN2nn3hid6detail28SetVibrationNxCompatibleModeEb"

static uint64_t g_vib_flag; /* the byte's runtime address; 0: none */

/* The byte is in BSS, which the module's start-up clears, and the SDK sets its
   vibration up before anything sets the byte again. So each read of it in the
   text gives 1 instead: adrp xN, <page>, then within 16 words, before a ret or
   b, ldrb wT, [xN, #<low 12 bits>], or add xA, xN, #<low 12 bits> and ldrb wT,
   [xA], where the ldrb becomes movz wT, #1. Returns how many. */
static uint32_t vib_reads_to_one(uint8_t *img, uint64_t text, uint64_t flag)
{
    const uint32_t low = (uint32_t)(flag & 0xFFF);
    uint32_t reads = 0;
    for (uint64_t at = 0; at + 4 <= text; at += 4) {
        const uint32_t adrp = o2n_rd32(img + at);
        if ((adrp & 0x9F000000u) != 0x90000000u) {
            continue;
        }
        const uint32_t pages = ((adrp >> 29) & 3) | (((adrp >> 5) & 0x7FFFF) << 2);
        const int64_t by = (int64_t)((int32_t)(pages << 11) >> 11);
        if ((int64_t)(at >> 12) + by != (int64_t)(flag >> 12)) {
            continue;
        }
        const uint32_t page = adrp & 31;
        uint32_t whole = 32; /* the register with the byte's address; 32: none */
        for (uint64_t k = at + 4; k <= at + 64 && k + 4 <= text; k += 4) {
            const uint32_t w = o2n_rd32(img + k), base = (w >> 5) & 31, imm = (w >> 10) & 0xFFF;
            if (w == 0xD65F03C0u || (w & 0xFC000000u) == 0x14000000u) {
                break;
            }
            if ((w & 0xFFC00000u) == 0x91000000u && base == page && imm == low) {
                whole = w & 31;
            } else if ((w & 0xFFC00000u) == 0x39400000u &&
                       ((base == page && imm == low) || (base == whole && imm == 0))) {
                o2n_wr32(img + k, 0x52800020u | (w & 31));
                reads++;
            }
        }
    }
    return reads;
}

static void vibration_mode(void)
{
    for (uint32_t m = 0; m < g_boot.lay.count; m++) {
        const O2nModuleLayout *ml = &g_boot.lay.mod[m];
        uint8_t *img = boot_image(ml);
        if (!o2n_hook_find(img, ml->size, &ml->hdr, VIB_SETTER)) {
            continue;
        }
        const uint64_t flag =
            o2n_hook_setter_global(img, ml->size, ml->size, &ml->hdr, VIB_SETTER);
        if (!flag) {
            O2N_ERR("%-8s vibration: the Nx compatible mode setter has an unknown form; "
                    "vibration will send Switch 2 hid commands",
                    ml->name);
            continue;
        }
        img[flag] = 1;
        g_vib_flag = module_addr(ml) + flag;
        O2N_INFO("%-8s vibration: Nx compatible mode on (flag at +0x%lx), so vibration "
                 "uses the Switch 1 hid commands",
                 ml->name, LU(flag));
        O2N_INFO("%-8s vibration: %u read(s) of the flag now give 1", ml->name,
                 vib_reads_to_one(img, text_size(ml), flag));
    }
}

void boot_vib_flag_keep(void)
{
    static bool told;
    volatile uint8_t *flag = (volatile uint8_t *)(uintptr_t)g_vib_flag;
    if (!flag || *flag) {
        return;
    }
    *flag = 1;
    if (!told) {
        told = true;
        O2N_INFO("vibration: the Nx compatible flag was cleared after boot; set "
                 "again");
    }
}

/* --- the profile's patches ------------------------------------------------- */

/* The cave: fresh zero words, 16-byte aligned, after what the patch area holds
   so far. *words is NULL if the profile needs none. */
static bool make_cave(uint32_t **words)
{
    const O2nCode *code = &g_boot.gi->code;
    const uint32_t bytes = g_boot.cave_bytes;
    *words = NULL;
    if (!bytes) {
        return true;
    }
    g_t.patch_used = O2N_ALIGN_UP(g_t.patch_used, 4);
    if (g_t.patch_used + bytes / 4 > g_t.patch_cap) {
        return code_fail("no room in the patch area for the cave (0x%x "
                         "bytes)",
                         bytes);
    }
    const size_t at = g_t.patch_used;
    *words = g_t.patch + at;
    memset(*words, 0, bytes);
    g_boot.cave = g_t.patch_addr + at * 4;
    g_t.patch_used += bytes / 4;
    O2N_INFO("patch cave: 0x%x bytes at patch+0x%lx", bytes, LU(at * 4));
    if (code->count) {
        O2N_INFO("patch cave: %u word(s) from code lines, %u branch(es)", code->count,
                 code->branch_count);
    }
    return true;
}

static void log_scene(const O2nSceneChoice *sc, uint32_t words)
{
    const O2nGameInfo *gi = g_boot.gi;
    O2N_INFO("scene size: rendered at %ux%u, picture %ux%u (%s; the game's buffers "
             "are made for the picture), %u site word(s)",
             sc->rw, sc->rh, sc->pw, sc->ph,
             gi->upscale_always ? "the game upscales its scene to it, the runtime "
                                  "stretches it"
             : sc->upscaler     ? "upscaled by the game"
                                : "stretched by the runtime",
             words);
    if (sc->dyn) {
        O2N_INFO("scene size: dynamic, aiming for %u fps, down to %ux%u; the game's "
                 "resolution controller may fill %u%% of each frame (scene_aim)",
                 sc->fps, sc->fw, sc->fh, (unsigned)sc->aim);
    } else if (!o2n_scene_dynamic(gi)) {
        O2N_INFO("scene size: fixed (the profile has no way to change it while the game "
                 "runs: no dyn site, no ranked size and no scene_gpu_time)");
    } else {
        O2N_INFO("scene size: fixed (dynamic resolution needs dynamic = on, an fps "
                 "limit and a floor below the render size)");
    }
}

/* The profile's code lines and patches, and the scene size's words: last, so
   that they are checked against the code as the game will run it. */
static bool apply_patches(uint32_t *cave)
{
    static O2nPatch use[O2N_PATCH_USE_MAX], later[O2N_PATCH_USE_MAX];
    const O2nGameInfo *gi = g_boot.gi;
    const uint32_t cave_bytes = g_boot.cave_bytes;
    O2nSceneChoice sc = {0};
    uint32_t scene_words = 0;
    o2n_scene_set_live_addr(o2n_nvn_live_addr());
    const int planned = o2n_patch_plan(gi, g_boot.cfg, &sc, use, O2N_PATCH_USE_MAX, &scene_words,
                                       g_why, sizeof(g_why));
    if (planned < 0) {
        return false;
    }
    uint32_t n = drop_prewritten(use, (uint32_t)planned);
    /* Those of modules loaded later are applied by ldr:ro. */
    const int waiting = o2n_patch_split_nro(use, &n, later, O2N_PATCH_USE_MAX);
    if (waiting > 0) {
        g_boot.nro_patches = later;
        g_boot.nro_patch_n = (uint32_t)waiting;
        O2N_INFO("profile: %d patch word(s) wait for modules loaded at run time", waiting);
    }
    const int clash = o2n_code_clash(&gi->code, use, n);
    if (clash >= 0) {
        return code_fail("cave+0x%x (%s): a code line sets that word too", use[clash].offset,
                         use[clash].note);
    }
    if (sc.on) {
        log_scene(&sc, scene_words);
    }
    if (o2n_patch_branches(use, n, boot_text, NULL, g_why, sizeof(g_why)) < 0) {
        return false;
    }
    bool applied[O2N_PATCH_USE_MAX] = {false};
    const O2nPatchImage own = {
        .name = O2N_PATCH_CAVE, .bytes = (uint8_t *)cave, .text_size = cave_bytes};
    if (cave && (o2n_code_place(&gi->code, cave, cave_bytes, boot_text, NULL, g_why,
                                sizeof(g_why)) < 0 ||
                 o2n_patch_apply(&own, use, n, applied, g_why, sizeof(g_why)) < 0)) {
        return false;
    }
    for (uint32_t m = 0; m < g_boot.lay.count; m++) {
        const O2nModuleLayout *ml = &g_boot.lay.mod[m];
        const O2nPatchImage module = {.name = ml->name,
                                      .bytes = boot_image(ml),
                                      .text_size = text_size(ml),
                                      .ro_off = ml->hdr.seg[1].mem_off,
                                      .ro_size = ml->hdr.seg[1].size};
        if (o2n_patch_apply(&module, use, n, applied, g_why, sizeof(g_why)) < 0) {
            return false;
        }
    }
    for (uint32_t k = 0; k < n; k++) {
        if (!applied[k]) {
            return code_fail("patch %s+0x%x: the game has no module %s", use[k].module,
                             use[k].offset, use[k].module);
        }
    }
    return true;
}

/* --- all of it ------------------------------------------------------------- */

bool boot_patch_words(uint64_t *words)
{
    const O2nGameInfo *gi = g_boot.gi;
    *words += o2n_hook_reserve_words(g_o2n_gfx_hook_count);
    *words += o2n_hook_reserve_words(g_o2n_movie_hook_count);
    *words += o2n_hook_reserve_words(g_o2n_vdec_hook_count);
    *words += o2n_hook_reserve_words(O2N_GAME_LOG_MAX);
    *words += o2n_hook_reserve_words(1); /* memset */
    *words += o2n_probe_reserve_words(O2N_PROBE_SLOTS);
    *words += o2n_mod_reserve_words();
    /* For every patch of the cave, its option on or not, and the alignment. */
    g_boot.cave_bytes = o2n_cave_need(&gi->code, gi->patch, gi->patch_count);
    if (g_boot.cave_bytes > O2N_PATCH_CAVE_MAX) {
        return boot_fail("%s: the patches and code lines of module cave need 0x%x bytes; at most "
                         "0x%x",
                         O2N_GAME_INFO_NAME, g_boot.cave_bytes, O2N_PATCH_CAVE_MAX);
    }
    *words += g_boot.cave_bytes ? g_boot.cave_bytes / 4 + 4 : 0;
    return true;
}

static bool rewrite_modules(void)
{
    for (uint32_t m = 0; m < g_boot.lay.count; m++) {
        const O2nModuleLayout *ml = &g_boot.lay.mod[m];
        O2nRewriteStats st;
        char why[WHY] = "";
        g_t.text = (uint32_t *)(void *)boot_image(ml);
        g_t.text_words = text_size(ml) / 4;
        g_t.text_addr = module_addr(ml);
        if (o2n_rewrite_apply(&g_t, &g_boot.opt, &st, why, sizeof(why)) != 0) {
            return module_fail(ml, why);
        }
    }
    return true;
}

static bool change_code(void)
{
    O2nMovieSdk movie_sdk = {0};
    O2nVdecSdk vdec_sdk = {0};
    uint32_t *cave;
    if (!rewrite_modules()) {
        return false;
    }
    sdk_functions();
    const Decided vdec = decoder_look(&k_vdec, &vdec_sdk);
    if (!install_graphics(vdec.whole) || !install_memset()) {
        return false;
    }
    const Decided movie = decoder_look(&k_movie, &movie_sdk);
    if (movie.whole) {
        o2n_movie_set_sdk(&movie_sdk);
    }
    g_boot.movie_hooks = decoder_install(&k_movie, &movie);
    if (g_boot.movie_hooks < 0) {
        return false;
    }
    if (vdec.whole) {
        o2n_vdec_set_sdk(&vdec_sdk);
    }
    g_boot.vdec_hooks = decoder_install(&k_vdec, &vdec);
    if (g_boot.vdec_hooks < 0 || !install_places()) {
        return false;
    }
    /* A mod folder's hooks (make app MODS=<dir>), after all other hooks. */
    const O2nModuleLayout *main_module = module_named("main");
    if (main_module) {
        o2n_mods_boot(boot_image(main_module), text_size(main_module), module_addr(main_module),
                      main_module->hdr.module_id, g_boot.dir, &g_t);
    }
    vibration_mode();
    if (!make_cave(&cave)) {
        return false;
    }
    o2n_logfile_pump();
    return apply_patches(cave);
}

bool boot_make_code(void)
{
    const O2nArenaLayout *lay = &g_boot.lay;
    const u64 from = armGetSystemTick();
    Result rc = 0;
    bool changed = false;
    /* The address is part of the code, and is free only until the lock is. */
    virtmemLock();
    g_boot.dst = (uint64_t)(uintptr_t)virtmemFindCodeMemory(lay->total_size, CODE_GUARD);
    if (g_boot.dst) {
        g_t = (O2nRewriteTarget){
            .patch = (uint32_t *)(uintptr_t)(g_boot.src + lay->patch_offset),
            .patch_cap = lay->patch_size / 4,
            .patch_addr = g_boot.dst + lay->patch_offset,
        };
        changed = change_code();
        if (changed) {
            rc = svcMapProcessCodeMemory(g_boot.self, g_boot.dst, g_boot.src, lay->total_size);
        }
    }
    virtmemUnlock();
    if (!g_boot.dst) {
        return boot_fail("no free code region for 0x%lx bytes", LU(lay->total_size));
    }
    if (!changed) {
        return boot_fail("rewrite: %s", g_why);
    }
    O2N_INFO("rewrite done: %zu patch words used of %zu (rewrite+map %lu ms)", g_t.patch_used,
             g_t.patch_cap, LU(armTicksToNs(armGetSystemTick() - from) / 1000000));
    o2n_logfile_pump();
    if (R_FAILED(rc)) {
        return boot_fail("MapProcessCodeMemory(0x%lx, 0x%lx bytes): 0x%x", LU(g_boot.dst),
                         LU(lay->total_size), rc);
    }
    g_boot.code_mapped = true;
    return true;
}
