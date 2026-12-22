/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/boot.h"

#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <sys/stat.h>
#include <unistd.h>

#include "o2n/arena.h"
#include "o2n/commit.h"
#include "o2n/commit_boot.h"
#include "o2n/diagfile.h"
#include "o2n/dump.h"
#include "o2n/fpsblock.h"
#include "o2n/gamelog.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/hook.h"
#include "o2n/ipc.h"
#include "o2n/layout.h"
#include "o2n/loader.h"
#include "o2n/lockspin.h"
#include "o2n/log.h"
#include "o2n/modhook.h"
#include "o2n/movie.h"
#include "o2n/npdm.h"
#include "o2n/nro.h"
#include "o2n/nso.h"
#include "o2n/nvn_cmd.h"
#include "o2n/nvn_fmt.h"
#include "o2n/pgate.h"
#include "o2n/pinfault.h"
#include "o2n/reclaim.h"
#include "o2n/rewrite.h"
#include "o2n/romfs_expect.h"
#include "o2n/romfs_io.h"
#include "o2n/s2only.h"
#include "o2n/stall.h"
#include "o2n/upscale.h"
#include "o2n/util.h"
#include "o2n/vdec.h"
#include "o2n/version.h"
#include "o2n/zalias_probe.h"
#include "o2n/zerofill.h"
#include "o2n/zram.h"

extern const u8 __relro_start[] __attribute__((visibility("hidden")));
extern u32 __nx_applet_exit_mode;

#define BUILD_ID_SHOWN      8u
#define STACK_GUARD         0x4000u
#define CODE_GUARD          0x10000u
#define SUPERVISOR_PRIORITY 24
#define STATUS_EVERY_NS     5000000000ull
#define PREWRITTEN_MAX      4u
#define WD_LOOK_NS          100000000ll
#define WD_LOOKS_A_TICK     5u
#define HB_LINES            64u
#define HB_LEN              512u
#define SUPERVISE_OOM_NS    2000000ull
#define HANDHELD_RETAIL_MAX 0x92220008u
#define HANDHELD_MEMORY_1600 0x92220007u

#define FAIL(...)                                       \
    do {                                                \
        snprintf(err, errsz, __VA_ARGS__);              \
        O2N_ERR("boot failed: %s", err);                \
        goto fail;                                      \
    } while (0)

typedef struct {
    uint64_t cave_addr;
    uint32_t cave_bytes;
} BootText;

typedef struct {
    O2nDump dump;
    O2nNpdm npdm;
    O2nArenaLayout lay;
    O2nRewriteOptions opt;
    uint64_t src, dst;
    uint64_t stack_src, stack_dst, stack_size;
    uint64_t extra, record;
    uint64_t cave, cave_size;
    BootText text;
    const O2nPatch *nro_patches;
    uint32_t nro_patch_count;
    bool heap, code_mapped, stack_mapped;
} Boot;

const char *volatile g_o2n_step = "starting";
const char *volatile g_o2n_reclaim_step = "none";

static Boot g_b;
static char g_mod_game_dir[O2N_PATH_MAX + 32];
static O2nPatch g_probes[O2N_PROBE_SLOTS];
static uint32_t g_probe_n;
static uint32_t g_gate_slot = O2N_PROBE_SLOTS;
static uint32_t g_load_slot = O2N_PROBE_SLOTS;
static uint32_t g_steps_slot = O2N_PROBE_SLOTS;
static uint64_t g_vib_flag;
static O2nGameBoot g_game_boot;
static O2nPatch g_prewritten[PREWRITTEN_MAX];
static uint32_t g_nprewritten;

static const char *volatile g_boot_step = "the self-tests";
static volatile bool g_boot_started;
static Thread g_boot_wd;
static bool g_boot_wd_on;

static volatile uint64_t g_sup_rounds;
static Thread g_run_wd;
static int g_hb_fd = -1;
static uint32_t g_hb_n;
static bool cfg_premap;

static _Alignas(0x1000) uint8_t g_bsd_mem[0x4A000];

static const char *const k_stop_names[] = {
    "none", "exit", "break", "crash", "bad svc", "returned",
    "retry loop", "unimplemented", "out of memory", "GPU driver out of memory"
};

static void own_build_id(char *hex, size_t hexsz) {
    if (hexsz) o2n_strlcpy(hex, "unknown", hexsz);
    static const uint8_t k_note[16] = {
        4, 0, 0, 0, 20, 0, 0, 0, 3, 0, 0, 0, 'G', 'N', 'U', 0
    };
    const uint8_t *end = __relro_start - 36;
    const uint8_t *start = __relro_start - 0x1000 - 36;
    for (const uint8_t *p = end; p >= start; p -= 4) {
        if (memcmp(p, k_note, sizeof(k_note)) == 0) {
            if (hexsz > 2u * BUILD_ID_SHOWN) {
                static const char k_hex[] = "0123456789abcdef";
                for (uint32_t i = 0; i < BUILD_ID_SHOWN; i++) {
                    uint8_t b = p[16u + i];
                    hex[i * 2u] = k_hex[b >> 4];
                    hex[i * 2u + 1u] = k_hex[b & 15u];
                }
                hex[2u * BUILD_ID_SHOWN] = '\0';
            }
            return;
        }
    }
}

static uint32_t o2n_vib_reads_to_one(uint8_t *img, uint64_t text, uint64_t g) {
    uint32_t count = 0;
    uint64_t page = g & ~0xFFFull;
    uint32_t off12 = (uint32_t)(g & 0xFFFu);
    for (uint64_t pos = 0; pos + 4u <= text; pos += 4u) {
        uint32_t a = o2n_rd32(img + pos);
        if ((a & 0x9F000000u) != 0x90000000u) continue;
        int64_t immlo = (int64_t)((a >> 29) & 3u);
        int64_t immhi = (int64_t)((a >> 5) & 0x7FFFFu);
        int64_t pages = (immhi << 2) | immlo;
        if (pages & (1LL << 20)) pages -= (1LL << 21);
        uint64_t pc = pos;
        if (((pc & ~0xFFFull) + (uint64_t)(pages << 12)) != page) continue;
        uint32_t rn = a & 31u;
        int ra = -1;
        for (uint64_t k = 1u; k <= 16u && pos + k * 4u + 4u <= text; k++) {
            uint32_t w = o2n_rd32(img + pos + k * 4u);
            if (w == 0xD65F03C0u || (w & 0xFC000000u) == 0x14000000u) break;
            if ((w & 0xFFC00000u) == 0x91000000u &&
                ((w >> 5) & 31u) == rn && ((w >> 10) & 0xFFFu) == off12) {
                ra = (int)(w & 31u);
            } else if ((w & 0xFFC00000u) == 0x39400000u &&
                       ((w >> 5) & 31u) == rn && ((w >> 10) & 0xFFFu) == off12) {
                o2n_wr32(img + pos + k * 4u, 0x52800020u | (w & 31u));
                count++;
            } else if (ra >= 0 && (w & 0xFFFFFC00u) == 0x39400000u &&
                       (int)((w >> 5) & 31u) == ra) {
                o2n_wr32(img + pos + k * 4u, 0x52800020u | (w & 31u));
                count++;
            }
        }
    }
    return count;
}

static uint8_t *read_file(const char *path, size_t *len, size_t limit) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    setvbuf(f, NULL, _IONBF, 0);
    struct stat sb;
    if (fstat(fileno(f), &sb) != 0 || sb.st_size <= 0) {
        fclose(f);
        return NULL;
    }
    size_t full = (size_t)sb.st_size;
    if (len) *len = full;
    size_t want = (limit && limit < full) ? limit : full;
    uint8_t *buf = (uint8_t *)malloc(want);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t got = fread(buf, 1u, want, f);
    fclose(f);
    if (got != want) {
        free(buf);
        return NULL;
    }
    return buf;
}

static void cleanup(void) {
    uint32_t rc = 0;
    Handle self = o2n_loader_self(&rc);
    if (g_b.stack_mapped && self) {
        Result urc = svcUnmapMemory((void *)(uintptr_t)g_b.stack_dst,
                                    (void *)(uintptr_t)g_b.stack_src, g_b.stack_size);
        if (R_FAILED(urc)) {
            O2N_ERR("cleanup: unmap stack: 0x%x", urc);
            g_b.heap = false;
        }
        g_b.stack_mapped = false;
    }
    if (g_b.code_mapped && self) {
        for (uint32_t i = 0; i < g_b.lay.count; i++) {
            const O2nModuleLayout *ml = &g_b.lay.mod[i];
            Result urc = o2n_loader_unmap_module(g_b.dst + ml->offset, g_b.src + ml->offset,
                                                 &ml->hdr, ml->size);
            if (R_FAILED(urc)) {
                O2N_ERR("cleanup: unmap %s: 0x%x", ml->name, urc);
                g_b.heap = false;
            }
        }
        if (g_b.lay.patch_size) {
            Result urc = svcUnmapProcessCodeMemory(self, g_b.dst + g_b.lay.patch_offset,
                                                   g_b.src + g_b.lay.patch_offset,
                                                   g_b.lay.patch_size);
            if (R_FAILED(urc)) {
                O2N_ERR("cleanup: unmap patch area: 0x%x", urc);
                g_b.heap = false;
            }
        }
        g_b.code_mapped = false;
    }
    if (g_b.heap) {
        Result hrc = o2n_heap_set_extra(0, NULL);
        if (R_FAILED(hrc)) O2N_ERR("cleanup: shrink heap: 0x%x", hrc);
        g_b.heap = false;
    }
    o2n_gate_reset();
}

static uint64_t module_text(const char *name, uint64_t cave_addr,
                            uint32_t cave_bytes, uint32_t *size) {
    if (o2n_strcmp(name, O2N_PATCH_CAVE) == 0) {
        if (size) *size = cave_addr ? cave_bytes : 0u;
        return cave_addr;
    }
    for (uint32_t i = 0; i < g_b.lay.count; i++) {
        const O2nModuleLayout *ml = &g_b.lay.mod[i];
        if (o2n_strcmp(ml->name, name) == 0) {
            if (size) *size = ml->hdr.seg[0].size;
            return g_b.dst + ml->offset;
        }
    }
    if (size) *size = 0u;
    return 0ull;
}

static uint64_t boot_text(void *ctx, const char *name, uint32_t *size) {
    const BootText *bt = (const BootText *)ctx;
    return module_text(name, bt->cave_addr, bt->cave_bytes, size);
}

static const O2nPatch *patch_under(const O2nGameInfo *gi, const O2nPatch *g, uint32_t have) {
    for (uint32_t i = 0; i < gi->patch_count; i++) {
        const O2nPatch *p = &gi->patch[i];
        if (p->option || p->branch) continue;
        if (o2n_strcmp(p->module, g->module) == 0 && p->offset == g->offset &&
            p->old_word == have && p->new_word == g->old_word)
            return p;
    }
    return NULL;
}

static uint32_t drop_prewritten(O2nPatch *use, uint32_t n) {
    uint32_t out = 0;
    for (uint32_t i = 0; i < n; i++) {
        bool drop = false;
        for (uint32_t k = 0; k < g_nprewritten; k++) {
            if (o2n_strcmp(use[i].module, g_prewritten[k].module) == 0 &&
                use[i].offset == g_prewritten[k].offset &&
                use[i].new_word == g_prewritten[k].new_word) {
                drop = true;
                break;
            }
        }
        if (!drop) use[out++] = use[i];
    }
    return out;
}

static int install_at_entry(const char *what, const O2nPatch *g, uint32_t index,
                            uint64_t target, bool probe, const O2nGameInfo *gi,
                            O2nRewriteTarget *t, char *err, size_t errsz) {
    const O2nModuleLayout *ml = NULL;
    for (uint32_t i = 0; i < g_b.lay.count; i++) {
        if (o2n_strcmp(g_b.lay.mod[i].name, g->module) == 0) {
            ml = &g_b.lay.mod[i];
            break;
        }
    }
    if (!ml) {
        snprintf(err, errsz, "%s: module %s not loaded", what, g->module);
        return -1;
    }
    if (g->offset >= ml->hdr.seg[0].size || (g->offset & 3u)) {
        snprintf(err, errsz, "%s: %s+0x%x outside text", what, g->module, g->offset);
        return -1;
    }
    uint8_t *img = (uint8_t *)(uintptr_t)(g_b.src + ml->offset);
    uint32_t have = o2n_rd32(img + g->offset);
    if (have != g->old_word) {
        const O2nPatch *p = probe ? patch_under(gi, g, have) : NULL;
        if (p && g_nprewritten < PREWRITTEN_MAX) {
            o2n_wr32(img + g->offset, p->new_word);
            g_prewritten[g_nprewritten++] = *p;
            O2N_INFO("%s %s+0x%x: on the word of the profile's patch (0x%08x -> 0x%08x), written first",
                     what, g->module, g->offset, have, p->new_word);
        } else {
            snprintf(err, errsz, "%s %s+0x%x: expected 0x%08x, found 0x%08x",
                     what, g->module, g->offset, g->old_word, have);
            return -1;
        }
    }
    uint64_t addr = g_b.dst + ml->offset;
    bool ok = probe
        ? o2n_hook_install_probe_at(img, ml->hdr.seg[0].size, addr, t, g->offset, index, target, err, errsz)
        : o2n_hook_install_at(img, ml->hdr.seg[0].size, addr, t, g->offset, index, target, err, errsz);
    return ok ? 0 : -1;
}

static uint64_t find_sym(const char *name, bool object) {
    if (!name || !g_b.src) return 0ull;
    for (uint32_t i = 0; i < g_b.lay.count; i++) {
        const O2nModuleLayout *ml = &g_b.lay.mod[i];
        const uint8_t *img = (const uint8_t *)(uintptr_t)(g_b.src + ml->offset);
        uint64_t off = object ? o2n_hook_find_object(img, ml->size, &ml->hdr, name)
                              : o2n_hook_find(img, ml->size, &ml->hdr, name);
        if (off) return g_b.dst + ml->offset + off;
    }
    return 0ull;
}

uint64_t o2n_boot_sdk_symbol(const char *name) {
    if (!name) return 0ull;
    uint64_t base = g_b.code_mapped ? g_b.dst : g_b.src;
    if (!base) return 0ull;
    for (uint32_t i = 0; i < g_b.lay.count; i++) {
        const O2nModuleLayout *ml = &g_b.lay.mod[i];
        const uint8_t *img = (const uint8_t *)(uintptr_t)(base + ml->offset);
        uint64_t off = o2n_hook_find(img, ml->size, &ml->hdr, name);
        if (off) return g_b.dst + ml->offset + off;
    }
    return 0ull;
}

static int install_movie(O2nRewriteTarget *t, char *err, size_t errsz) {
    uint32_t found = 0;
    for (uint32_t k = 0; k < g_o2n_movie_hook_count; k++) {
        if (find_sym(g_o2n_movie_hooks[k].name, false)) found++;
    }
    if (!found) {
        O2N_INFO("movie: the game has no movie::Decoder");
        return 0;
    }
    if (found < g_o2n_movie_hook_count) {
        O2N_ERR("movie: only %u of %u decoder hooks found; left uninstalled",
                found, g_o2n_movie_hook_count);
        return 0;
    }
    O2nMovieSdk sdk;
    memset(&sdk, 0, sizeof(sdk));
    for (uint32_t k = 0; k < g_o2n_movie_sym_count; k++) {
        const O2nHookSym *s = &g_o2n_movie_syms[k];
        uint64_t addr = find_sym(s->name, s->object);
        if (!addr && !s->optional) {
            O2N_ERR("movie: missing SDK symbol %s; left uninstalled", s->name);
            return 0;
        }
        *(uint64_t *)((uint8_t *)&sdk + s->off) = addr;
    }
    o2n_movie_set_sdk(&sdk);

    int total = 0;
    for (uint32_t i = 0; i < g_b.lay.count; i++) {
        const O2nModuleLayout *ml = &g_b.lay.mod[i];
        uint8_t *img = (uint8_t *)(uintptr_t)(g_b.src + ml->offset);
        bool hooked[32];
        memset(hooked, 0, sizeof(hooked));
        int n = o2n_hook_install(img, ml->size, &ml->hdr, g_b.dst + ml->offset,
                                 t, g_o2n_movie_hooks, g_o2n_movie_hook_count,
                                 hooked, err, errsz);
        if (n > 0) {
            O2N_INFO("%-8s %d movie decoder hook(s) installed", ml->name, n);
            total += n;
        }
    }
    return total;
}

static bool vdec_complete(bool log) {
    uint32_t missing_h = 0, missing_s = 0;
    for (uint32_t k = 0; k < g_o2n_vdec_hook_count; k++) {
        if (g_o2n_vdec_hook_optional[k]) continue;
        if (!find_sym(g_o2n_vdec_hooks[k].name, false)) {
            if (log) O2N_ERR("vdec: missing hook %s", g_o2n_vdec_hooks[k].name);
            missing_h++;
        }
    }
    for (uint32_t k = 0; k < g_o2n_vdec_sym_count; k++) {
        const O2nHookSym *s = &g_o2n_vdec_syms[k];
        if (!s->optional && !find_sym(s->name, s->object)) {
            if (log) O2N_ERR("vdec: missing SDK symbol %s", s->name);
            missing_s++;
        }
    }
    return !missing_h && !missing_s;
}

static int install_vdec(O2nRewriteTarget *t, char *err, size_t errsz) {
    uint32_t found = 0;
    for (uint32_t k = 0; k < g_o2n_vdec_hook_count; k++) {
        if (find_sym(g_o2n_vdec_hooks[k].name, false)) found++;
    }
    if (!found) {
        O2N_INFO("vdec: the game has no nn::codec video decoder");
        return 0;
    }
    if (!vdec_complete(true)) return 0;

    O2nVdecSdk sdk;
    memset(&sdk, 0, sizeof(sdk));
    for (uint32_t k = 0; k < g_o2n_vdec_sym_count; k++) {
        const O2nHookSym *s = &g_o2n_vdec_syms[k];
        *(uint64_t *)((uint8_t *)&sdk + s->off) = find_sym(s->name, s->object);
    }
    o2n_vdec_set_sdk(&sdk);

    int total = 0;
    for (uint32_t i = 0; i < g_b.lay.count; i++) {
        const O2nModuleLayout *ml = &g_b.lay.mod[i];
        uint8_t *img = (uint8_t *)(uintptr_t)(g_b.src + ml->offset);
        bool hooked[128];
        memset(hooked, 0, sizeof(hooked));
        int n = o2n_hook_install(img, ml->size, &ml->hdr, g_b.dst + ml->offset,
                                 t, g_o2n_vdec_hooks, g_o2n_vdec_hook_count,
                                 hooked, err, errsz);
        if (n > 0) {
            O2N_INFO("%-8s %d nn::codec decoder hook(s) installed", ml->name, n);
            total += n;
        }
    }
    return total;
}

static void log_memory(const char *when) {
    u64 total = 0, used = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    O2N_INFO("memory %s: total %lu MiB, used %lu MiB, free %lu MiB",
             when, (unsigned long)(total >> 20), (unsigned long)(used >> 20),
             (unsigned long)((total > used ? total - used : 0) >> 20));
}

static void log_limits(const char *when) {
    u64 rl = 0;
    if (R_FAILED(svcGetInfo(&rl, InfoType_ResourceLimit, INVALID_HANDLE, 0)) || !rl) {
        O2N_INFO("limits %s: unavailable", when);
        return;
    }
    static const char *const k_res[] = {
        "mem", "threads", "events", "transfer", "sessions"
    };
    char buf[200];
    buf[0] = '\0';
    size_t pos = 0;
    for (int r = 0; r < 5; r++) {
        s64 cur = 0, lim = 0;
        svcGetResourceLimitCurrentValue(&cur, (Handle)rl, (LimitableResource)r);
        svcGetResourceLimitLimitValue(&lim, (Handle)rl, (LimitableResource)r);
        pos += (size_t)snprintf(buf + pos, sizeof(buf) - pos,
                                " %s %ld/%ld", k_res[r], (long)cur, (long)lim);
    }
    svcCloseHandle((Handle)rl);
    O2N_INFO("limits %s (used/max):%s", when, buf);
}

static Result send_exit(Service *self, const char *via) {
    O2N_INFO("sending ISelfController Exit (%s)", via);
    o2n_logfile_pump();
    Result rc = serviceDispatch(self, 0);
    O2N_INFO("ISelfController Exit -> 0x%x; waiting for am to end the process", rc);
    o2n_logfile_pump();
    if (R_SUCCEEDED(rc)) {
        for (int i = 0; i < 50; i++) svcSleepThread(100000000ll);
        O2N_INFO("am did not end the process within 5 s of Exit");
    }
    return rc;
}

static Result exit_through_new_session(void) {
    Service ao, proxy, self;
    Result rc = 0;
    for (int i = 0; i < 40; i++) {
        rc = smGetService(&ao, "appletOE");
        if (R_SUCCEEDED(rc)) break;
        svcSleepThread(25000000ll);
    }
    if (R_FAILED(rc)) return rc;

    u64 reserved = 0;
    for (int i = 0; i < 40; i++) {
        rc = serviceDispatchIn(&ao, 0, reserved,
                               .in_send_pid = true,
                               .in_num_handles = 1,
                               .in_handles = { CUR_PROCESS_HANDLE },
                               .out_num_objects = 1,
                               .out_objects = &proxy);
        if (R_SUCCEEDED(rc) || (rc & 0x3FFFFFu) != 0x19280u) break;
        svcSleepThread(25000000ll);
    }
    serviceClose(&ao);
    if (R_FAILED(rc)) return rc;

    rc = serviceDispatch(&proxy, 1, .out_num_objects = 1, .out_objects = &self);
    serviceClose(&proxy);
    if (R_FAILED(rc)) return rc;

    rc = send_exit(&self, "new appletOE session");
    serviceClose(&self);
    return rc;
}

static void NX_NORETURN leave(void) {
    uint32_t h = 0, id = 0;
    if (o2n_ipc_find_object(O2N_IF_AM_SELF, &h, &id)) {
        Service self;
        memset(&self, 0, sizeof(self));
        self.session = h;
        self.own_handle = 0;
        self.object_id = id;
        send_exit(&self, "game's session");
    }
    uint32_t handles[512];
    uint32_t n = o2n_ipc_take_all(handles, 512u);
    for (uint32_t i = 0; i < n; i++) svcCloseHandle(handles[i]);
    O2N_INFO("closed %u game session handle(s) for exit", n);
    smInitialize();
    Result rc = exit_through_new_session();
    O2N_ERR("exit through am failed (0x%x); exiting directly", rc);
    o2n_logfile_close();
    svcExitProcess();
    __builtin_unreachable();
}

static void boot_step(const char *what) {
    g_boot_step = what;
    o2n_logfile_pump();
}

static void boot_wd_main(void *arg) {
    Handle main_th = (Handle)(uintptr_t)arg;
    for (int i = 0; i < 50; i++) {
        if (g_boot_started) return;
        svcSleepThread(100000000ll);
    }
    if (g_boot_started) return;
    O2N_ERR("boot watchdog: still in \"%s\" after 5 s", g_boot_step);
    if (main_th && R_SUCCEEDED(svcSetThreadActivity(main_th, ThreadActivity_Paused))) {
        ThreadContext ctx;
        memset(&ctx, 0, sizeof(ctx));
        if (R_SUCCEEDED(svcGetThreadContext3(&ctx, main_th))) {
            char pcs[64], lrs[64];
            o2n_gate_describe(ctx.pc.x, pcs, sizeof(pcs));
            o2n_gate_describe(ctx.lr, lrs, sizeof(lrs));
            O2N_ERR("boot watchdog: pc %s lr %s", pcs, lrs);
            o2n_gate_log_backtrace(O2N_LOG_ERROR, ctx.fp);
        }
        svcSetThreadActivity(main_th, ThreadActivity_Runnable);
    }
    o2n_logfile_pump();
}

static void boot_wd_start(Handle main_th) {
    g_boot_started = false;
    Result rc = threadCreate(&g_boot_wd, boot_wd_main, (void *)(uintptr_t)main_th,
                             NULL, 0x4000u, 0x2C, -2);
    if (R_SUCCEEDED(rc)) {
        rc = threadStart(&g_boot_wd);
        g_boot_wd_on = R_SUCCEEDED(rc);
    }
}

static void boot_wd_stop(void) {
    g_boot_started = true;
    if (g_boot_wd_on) {
        threadWaitForExit(&g_boot_wd);
        threadClose(&g_boot_wd);
        g_boot_wd_on = false;
    }
}

static void probe_applet_free(void) {
    Service s;
    Result rc = 0;
    int tries = 0;
    for (; tries < 40; tries++) {
        rc = smGetService(&s, "appletOE");
        if (R_SUCCEEDED(rc)) {
            serviceClose(&s);
            break;
        }
        svcSleepThread(25000000ll);
    }
    O2N_INFO("appletOE after closing the launcher's applet: 0x%x (try %d)", rc, tries + 1);
    svcSleepThread(50000000ll);
}

static void log_block(const char *what, uint64_t addr) {
    MemoryInfo mi;
    u32 pi = 0;
    memset(&mi, 0, sizeof(mi));
    if (R_SUCCEEDED(svcQueryMemory(&mi, &pi, addr))) {
        O2N_INFO("layout %-16s: 0x%lx..0x%lx (type 0x%x perm %u)",
                 what, (unsigned long)mi.addr,
                 (unsigned long)(mi.addr + mi.size), mi.type, mi.perm);
    }
}

static void log_heap_layout(uint64_t reserve) {
    log_block("heap base", g_b.src);
    log_block("reserve end-1", reserve ? (g_b.src + reserve - 1u) : g_b.src);
    log_block("reserve end", g_b.src + reserve);
}

static void log_header(const O2nConfig *cfg, const char *game) {
    o2n_ipc_set_hos(hosversionGet());
    Handle tm = 0;
    Result trc = svcCreateTransferMemory(&tm, g_bsd_mem, sizeof(g_bsd_mem), Perm_None);
    if (R_SUCCEEDED(trc)) o2n_ipc_set_bsd_tmem(tm, sizeof(g_bsd_mem));
    else O2N_ERR("bsd transfer memory failed: 0x%x", trc);

    size_t ca_len = 0;
    uint8_t *ca = read_file(O2N_CLOUD_CA_PATH, &ca_len, 8192u);
    if (ca && ca_len > 0 && ca_len <= 8192u) o2n_ipc_set_cloud_ca(ca, ca_len);

    char build[32], attempt[24];
    own_build_id(build, sizeof(build));
    snprintf(attempt, sizeof(attempt), "%016lx", (unsigned long)armGetSystemTick());
    o2n_summary_attempt(build, attempt);

    O2N_INFO("PKP2NX %s runtime, based on Ounce2NX (build %s) attempt %s",
             O2N_VERSION, build, attempt);
    O2N_INFO("game %s, HOS 0x%x, root %s", game ? game : "?", hosversionGet(), O2N_SD_ROOT);
    O2N_INFO("settings: level=%s svc=%s ipc=%s stop=%s fps=%u diag=%d",
             o2n_level_name(cfg->log_level), o2n_trace_name(cfg->svc_trace),
             o2n_trace_name(cfg->ipc_trace), o2n_stop_name(cfg->boot_stop),
             cfg->fps_limit, (int)cfg->diagnostics);
    log_memory("at start");
    log_limits("at start");
}

static void hb_line(const char *fmt, ...) {
    if (g_hb_fd < 0) return;
    char line[HB_LEN];
    memset(line, ' ', HB_LEN - 1u);
    line[HB_LEN - 1u] = '\n';
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, HB_LEN - 2u, fmt, ap);
    va_end(ap);
    if (n > 0 && (size_t)n < HB_LEN - 1u) line[n] = ' ';
    off_t off = (off_t)((g_hb_n++ % HB_LINES) * HB_LEN);
    lseek(g_hb_fd, off, SEEK_SET);
    write(g_hb_fd, line, HB_LEN);
    fsync(g_hb_fd);
}

static void hb_open(void) {
    char path[O2N_PATH_MAX];
    snprintf(path, sizeof(path), "%s/heartbeat.txt", o2n_log_dir());
    g_hb_fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (g_hb_fd < 0) return;
    char blank[HB_LEN];
    memset(blank, ' ', HB_LEN - 1u);
    blank[HB_LEN - 1u] = '\n';
    for (uint32_t i = 0; i < HB_LINES; i++)
        write(g_hb_fd, blank, HB_LEN);
    hb_line("heartbeat.txt: the newest line has the largest uptime");
}

static void wd_chain(const char *who, Handle h, char *brief, size_t bsz) {
    if (!h) return;
    if (R_FAILED(svcSetThreadActivity(h, ThreadActivity_Paused))) return;
    ThreadContext ctx;
    memset(&ctx, 0, sizeof(ctx));
    if (R_SUCCEEDED(svcGetThreadContext3(&ctx, h))) {
        char pcs[64], lrs[64];
        o2n_gate_describe(ctx.pc.x, pcs, sizeof(pcs));
        o2n_gate_describe(ctx.lr, lrs, sizeof(lrs));
        O2N_ERR("watchdog %s: pc %s lr %s", who, pcs, lrs);
        if (brief && bsz) snprintf(brief, bsz, "%s", pcs);
        o2n_gate_log_backtrace(ctx.fp, 12);
    }
    svcSetThreadActivity(h, ThreadActivity_Runnable);
}

static void stall_probe_main(void *arg) {
    (void)arg;
    o2n_nvn_stall_probe();
    o2n_logfile_pump();
}

static void run_wd_main(void *arg) {
    Handle main_th = (Handle)(uintptr_t)arg;
    uint64_t last_rounds = 0;
    uint32_t last_frames = 0;
    uint32_t look = 0, still = 0;
    bool told = false;
    u64 prev_cpu = 0;
    int low_cpu = 0;

    while (__atomic_load_n(&g_o2n_stop.reason, __ATOMIC_ACQUIRE) == O2N_STOP_NONE) {
        svcSleepThread(WD_LOOK_NS);
        u64 cpu = 0;
        if (main_th && R_SUCCEEDED(svcGetInfo(&cpu, InfoType_ThreadTickCount, main_th, UINT64_MAX))) {
            if (prev_cpu && armTicksToNs(cpu - prev_cpu) < 200000ull) {
                if (++low_cpu >= 2 && __atomic_load_n(&g_o2n_reclaim_low, __ATOMIC_RELAXED) == 1u) {
                    uint32_t exp = 1u;
                    if (__atomic_compare_exchange_n(&g_o2n_reclaim_low, &exp, 2u, false,
                                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                        svcSetThreadPriority(CUR_THREAD_HANDLE, SUPERVISOR_PRIORITY);
                        O2N_ERR("watchdog: restored supervisor priority after low main CPU");
                    }
                }
            } else {
                low_cpu = 0;
            }
            prev_cpu = cpu;
        }
        if (++look < WD_LOOKS_A_TICK) continue;
        look = 0;

        uint64_t r = g_sup_rounds;
        uint32_t f = __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED);
        uint32_t gpu = o2n_nvn_gpu_stall_ticks();
        if (r == last_rounds) still++;
        else { last_rounds = r; still = 0; }

        if (g_o2n_gfx.diagnostics) {
            hb_line("up %lu ms rounds %lu frames %u still %u gpu %u step %s",
                    (unsigned long)(armTicksToNs(armGetSystemTick()) / 1000000ull),
                    (unsigned long)r, f, still, gpu, g_o2n_step);
            if (!told && (still >= 10u || gpu >= 10u)) {
                told = true;
                char brief[64] = "";
                wd_chain("main", main_th, brief, sizeof(brief));
                o2n_nvn_hang_report();
                o2n_logfile_pump();
                Thread pt;
                if (R_SUCCEEDED(threadCreate(&pt, stall_probe_main, NULL, NULL, 0x8000u,
                                             SUPERVISOR_PRIORITY, -2))) {
                    svcSetThreadCoreMask(pt.handle, -3, 0x7);
                    threadStart(&pt);
                }
            } else if (told && (gpu >= 30u || (still >= 30u && f == last_frames))) {
                O2N_ERR("watchdog: stuck for 15 s (still=%u gpu=%u); exiting", still, gpu);
                o2n_logfile_pump();
                svcSleepThread(1000000000ll);
                svcExitProcess();
            }
        }
        last_frames = f;
    }
}

static void run_wd_start(Handle main_th) {
    Result rc = threadCreate(&g_run_wd, run_wd_main, (void *)(uintptr_t)main_th,
                             NULL, 0x4000u, SUPERVISOR_PRIORITY - 4, -2);
    if (R_FAILED(rc))
        rc = threadCreate(&g_run_wd, run_wd_main, (void *)(uintptr_t)main_th,
                          NULL, 0x4000u, SUPERVISOR_PRIORITY, -2);
    if (R_SUCCEEDED(rc)) {
        svcSetThreadCoreMask(g_run_wd.handle, -3, 0x7);
        threadStart(&g_run_wd);
        o2n_gate_note_own_thread("watchdog", g_run_wd.handle);
    }
}

static void supervise(Handle game_thread) {
    svcSetThreadPriority(CUR_THREAD_HANDLE, SUPERVISOR_PRIORITY);
    o2n_gate_note_own_thread("supervisor", CUR_THREAD_HANDLE);
    run_wd_start(game_thread);
    o2n_stall_relief_start(SUPERVISOR_PRIORITY - 2);

    uint64_t last_status = armGetSystemTick();
    while (__atomic_load_n(&g_o2n_stop.reason, __ATOMIC_ACQUIRE) == O2N_STOP_NONE) {
        s32 idx = -1;
        uint64_t wait_ns = o2n_stall_wait_ns();
        svcWaitSynchronization(&idx, &game_thread, 1, (s64)wait_ns);
        g_sup_rounds++;
        if (o2n_commit_oom_wake() && __atomic_load_n(&g_o2n_commit.oom_want, __ATOMIC_ACQUIRE)) {
            svcSleepThread(SUPERVISE_OOM_NS);
        }
        g_o2n_step = "reclaim";
        o2n_reclaim_tick();
        g_o2n_step = "stall gap";
        o2n_stall_gap_tick();
        g_o2n_step = "diagfile";
        o2n_diagfile_tick();

        uint64_t now = armGetSystemTick();
        if (armTicksToNs(now - last_status) >= STATUS_EVERY_NS) {
            last_status = now;
            g_o2n_step = "status";
            uint32_t keys = 0;
            uint64_t calls = 0, fails = 0;
            o2n_ipc_stats(&keys, &calls, &fails);
            O2N_INFO("status: frames %u, IPC %lu calls (%lu fail, %u keys)",
                     __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED),
                     (unsigned long)calls, (unsigned long)fails, keys);
            o2n_ipc_log_busiest();
            o2n_romfs_io_report();
            if (cfg_premap) {
                uint64_t m = 0, u = 0, d = 0;
                o2n_nvn_premap_stats(&m, &u, &d);
                O2N_INFO("premap: made %lu used %lu dropped %lu",
                         (unsigned long)m, (unsigned long)u, (unsigned long)d);
            }
            o2n_commit_log_status(false);
            o2n_reclaim_log_status(false);
            o2n_zram_log_status(false);
            o2n_nvn_mem_status(false);
            o2n_nvn_pkg_status(false, o2n_safe_copy);
            o2n_stall_tick();
            if (g_vib_flag && *(volatile uint8_t *)(uintptr_t)g_vib_flag == 0u)
                *(volatile uint8_t *)(uintptr_t)g_vib_flag = 1u;
        }
        g_o2n_step = "idle";
        o2n_logfile_pump();
    }

    svcSleepThread(50000000ll);
    o2n_diagfile_finish(3000000000ull);
    uint32_t reason = __atomic_load_n(&g_o2n_stop.reason, __ATOMIC_ACQUIRE);
    const char *rname = (reason < sizeof(k_stop_names) / sizeof(k_stop_names[0]))
                        ? k_stop_names[reason] : "unknown";
    char at[64];
    o2n_gate_describe(g_o2n_stop.site, at, sizeof(at));
    O2N_INFO("game stopped: %s (code 0x%lx, 0x%lx, 0x%lx) at %s on thread %lu",
             rname, (unsigned long)g_o2n_stop.code,
             (unsigned long)g_o2n_stop.arg0, (unsigned long)g_o2n_stop.arg1,
             at, (unsigned long)g_o2n_stop.thread_id);
    o2n_stall_final();
    o2n_commit_log_status(true);
    o2n_reclaim_log_status(true);
    o2n_zram_log_status(true);
    o2n_nvn_mem_status(true);
    o2n_nvn_pkg_status(true, o2n_safe_copy);
    o2n_logfile_pump();

    char summary[400];
    snprintf(summary, sizeof(summary), "Game stopped: %s at %s (%u frames).",
             rname, at, __atomic_load_n(&g_o2n_gfx.frames, __ATOMIC_RELAXED));
    o2n_summary_write(summary);
    O2N_INFO("report written");
    leave();
}

static void handheld_clocks(const O2nGameInfo *gi) {
    if (gi->clocks_bad_line)
        O2N_ERR("game.ini line %u: invalid handheld_clocks", gi->clocks_bad_line);
    apmInitialize();
    if (gi->handheld_clocks == O2N_CLOCKS_SYSTEM) {
        O2N_INFO("handheld clocks: system default");
        return;
    }
    u32 want = (gi->handheld_clocks == O2N_CLOCKS_MEMORY_1600)
               ? HANDHELD_MEMORY_1600 : HANDHELD_RETAIL_MAX;
    Result rc = appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
    (void)rc;
    rc = apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, want);
    if (R_FAILED(rc) && want == HANDHELD_MEMORY_1600) {
        want = HANDHELD_RETAIL_MAX;
        rc = apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, want);
    }
    O2N_INFO("handheld clocks: requested 0x%x -> 0x%x", want, rc);
}

static void ipc_scratch_free(void *p) {
    o2n_gpu_arena_free(p);
    o2n_gpu_arena_trim();
}

static uint64_t uptime_ms(void) {
    return armTicksToNs(armGetSystemTick()) / 1000000ull;
}

static void focus_changed(int focus) {
    if (focus == 3 && o2n_gfx_service_handle()) {
        uint32_t op = 0;
        if (!o2n_gfx_busy(&op)) o2n_gfx_run(o2n_nvn_window_flush, NULL, 20000u);
    }
}

static uint32_t local_event(bool signaled) {
    Handle r = 0, w = 0;
    if (R_FAILED(svcCreateEvent(&w, &r))) return 0u;
    if (signaled) svcSignalEvent(w);
    svcCloseHandle(w);
    return (uint32_t)r;
}

static const char *system_language_code(void) {
    static char s_code[8];
    s_code[0] = '\0';
    if (R_FAILED(setInitialize())) return s_code;
    u64 lang = 0;
    Result rc = setGetSystemLanguage(&lang);
    setExit();
    if (R_FAILED(rc)) return s_code;
    memcpy(s_code, &lang, 7u);
    s_code[7] = '\0';
    for (int i = 0; s_code[i]; i++) {
        char c = s_code[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-')) {
            s_code[0] = '\0';
            break;
        }
    }
    return s_code;
}

static bool o2n_boot_readable(uint64_t addr, uint64_t size) {
    return o2n_gate_readable(addr, size);
}

int o2n_boot(const O2nConfig *cfg, const O2nGameInfo *gi, const char *game,
             const O2nBootHooks *hooks, char *err, size_t errsz) {
    if (!envIsNso()) {
        if (err && errsz) snprintf(err, errsz, "must run as an NSO");
        return -1;
    }

    mkdir(O2N_SD_ROOT, 0777);
    mkdir(O2N_LOG_DIR, 0777);
    o2n_log_set_dir(game);
    o2n_log_set_level(cfg->log_level);
    if (cfg->log_level != O2N_LOG_OFF) {
        char lpath[O2N_PATH_MAX];
        snprintf(lpath, sizeof(lpath), "%s/last.log", o2n_log_dir());
        o2n_logfile_open(lpath);
    }
    if (hooks && hooks->print) o2n_logfile_set_mirror(hooks->print);
    log_header(cfg, game);
    o2n_logfile_pump();

    if (o2n_selftest(err, errsz) != 0) goto fail;
    if (cfg->boot_stop == O2N_STOP_SELFTEST) {
        o2n_summary_write("Self-test passed.");
        o2n_logfile_close();
        return 0;
    }

    if (gi->gone_line) FAIL("game.ini line %u is no longer supported", gi->gone_line);
    if (gi->patch_bad_line) FAIL("game.ini line %u: bad patch", gi->patch_bad_line);
    if (gi->code_bad_line) FAIL("game.ini line %u: bad code line", gi->code_bad_line);
    if (gi->scene_bad_line) FAIL("game.ini line %u: bad scene line", gi->scene_bad_line);
    if (gi->mem_bad_line) FAIL("game.ini line %u: bad memory line", gi->mem_bad_line);

    memset(&g_b, 0, sizeof(g_b));
    snprintf(g_mod_game_dir, sizeof(g_mod_game_dir), "%s/%s", O2N_GAMES_DIR, game ? game : "");
    char dmsg[200] = "";
    if (!o2n_dump_discover(g_mod_game_dir, &g_b.dump, dmsg, sizeof(dmsg)))
        FAIL("%s", dmsg[0] ? dmsg : "dump discover failed");
    if (!o2n_romfs_expect_check(g_b.dump.romfs, dmsg, sizeof(dmsg)))
        FAIL("%s", dmsg);

    char npdm_path[O2N_PATH_MAX];
    snprintf(npdm_path, sizeof(npdm_path), "%s/main.npdm", g_b.dump.exefs);
    size_t npdm_len = 0;
    uint8_t *npdm_buf = read_file(npdm_path, &npdm_len, 0);
    if (!npdm_buf) FAIL("could not read main.npdm");
    int nr = o2n_npdm_parse(npdm_buf, npdm_len, &g_b.npdm, err, errsz);
    free(npdm_buf);
    if (nr != 0) goto fail;
    if (!g_b.npdm.is_64bit) FAIL("32-bit programs are not supported");

    memset(&g_b.lay, 0, sizeof(g_b.lay));
    for (uint32_t i = 0; i < g_b.dump.module_count; i++) {
        char mpath[O2N_PATH_MAX];
        snprintf(mpath, sizeof(mpath), "%s/%s", g_b.dump.exefs, g_b.dump.modules[i]);
        size_t hlen = 0;
        uint8_t *hb = read_file(mpath, &hlen, O2N_NSO_HEADER_SIZE);
        if (!hb) FAIL("could not read header of %s", g_b.dump.modules[i]);
        O2nNsoHeader hdr;
        int pr = o2n_nso_parse(hb, O2N_NSO_HEADER_SIZE, hlen, &hdr, err, errsz);
        free(hb);
        if (pr != 0) goto fail;
        o2n_layout_add(&g_b.lay, g_b.dump.modules[i], &hdr);
    }

    log_memory("before load");
    uint64_t mod_end = g_b.lay.count
        ? (g_b.lay.mod[g_b.lay.count - 1u].offset + g_b.lay.mod[g_b.lay.count - 1u].size)
        : 0ull;
    g_b.extra = O2N_ALIGN_UP(mod_end, O2N_HEAP_ALIGN);
    Result hrc = o2n_heap_set_extra(g_b.extra, &g_b.src);
    if (R_FAILED(hrc)) FAIL("cannot reserve heap for modules (0x%x)", hrc);
    g_b.heap = true;

    O2nRewriteStats st;
    memset(&st, 0, sizeof(st));
    for (uint32_t i = 0; i < g_b.dump.module_count; i++) {
        O2nModuleLayout *ml = &g_b.lay.mod[i];
        char mpath[O2N_PATH_MAX];
        snprintf(mpath, sizeof(mpath), "%s/%s", g_b.dump.exefs, g_b.dump.modules[i]);
        size_t mlen = 0;
        uint8_t *mb = read_file(mpath, &mlen, 0);
        if (!mb) FAIL("could not read %s", ml->name);
        int lr = o2n_nso_load(&ml->hdr, mb, mlen,
                              (uint8_t *)(uintptr_t)(g_b.src + ml->offset),
                              ml->size, err, errsz);
        free(mb);
        if (lr != 0) goto fail;
        O2nRewriteStats mst;
        memset(&mst, 0, sizeof(mst));
        o2n_rewrite_scan((const uint32_t *)(uintptr_t)(g_b.src + ml->offset),
                         ml->hdr.seg[0].size / 4u, &g_b.opt, &mst);
        if (mst.unsupported) FAIL("%s has %u unsupported instruction(s)", ml->name, mst.unsupported);
    }

    uint64_t reserve_words = 0;
    reserve_words += o2n_mod_reserve_words();
    reserve_words += (uint64_t)g_o2n_gfx_hook_count * 16u;
    reserve_words += (uint64_t)g_o2n_movie_hook_count * 16u;
    reserve_words += (uint64_t)g_o2n_vdec_hook_count * 16u;
    reserve_words += (uint64_t)O2N_PROBE_SLOTS * 16u;
    reserve_words += 4096u;
    o2n_layout_finish(&g_b.lay, reserve_words * 4u);

    g_b.stack_size = g_b.npdm.main_stack_size ? O2N_ALIGN_UP(g_b.npdm.main_stack_size, 0x1000u) : 0x100000u;
    uint64_t need = O2N_ALIGN_UP(g_b.lay.total_size + g_b.stack_size, O2N_HEAP_ALIGN);
    if (need > g_b.extra) {
        hrc = o2n_heap_set_extra(need, &g_b.src);
        if (R_FAILED(hrc)) FAIL("cannot expand heap (0x%x)", hrc);
        g_b.extra = need;
    }

    virtmemLock();
    g_b.dst = (uint64_t)(uintptr_t)virtmemFindCodeMemory((size_t)g_b.lay.total_size, CODE_GUARD);
    if (!g_b.dst) {
        virtmemUnlock();
        FAIL("no code address space");
    }

    O2nRewriteTarget rt;
    memset(&rt, 0, sizeof(rt));
    rt.patch = (uint32_t *)(uintptr_t)(g_b.src + g_b.lay.patch_offset);
    rt.patch_addr = g_b.dst + g_b.lay.patch_offset;
    rt.patch_cap = (uint32_t)(g_b.lay.patch_size / 4u);

    for (uint32_t i = 0; i < g_b.lay.count; i++) {
        O2nModuleLayout *ml = &g_b.lay.mod[i];
        rt.text = (uint32_t *)(uintptr_t)(g_b.src + ml->offset);
        rt.text_words = ml->hdr.seg[0].size / 4u;
        rt.text_addr = g_b.dst + ml->offset;
        if (o2n_rewrite_apply(&rt, &g_b.opt, &st, err, errsz) != 0) {
            virtmemUnlock();
            goto fail;
        }
    }

    o2n_mods_set_cloud(cfg->cloud_host, cfg->cloud_time_port);
    o2n_gfx_set_attach_event(find_sym(O2N_SDK_ATTACH_EVENT, false));

    for (uint32_t i = 0; i < g_b.lay.count; i++) {
        O2nModuleLayout *ml = &g_b.lay.mod[i];
        bool hooked[256];
        memset(hooked, 0, sizeof(hooked));
        o2n_hook_install((uint8_t *)(uintptr_t)(g_b.src + ml->offset),
                         ml->size, &ml->hdr, g_b.dst + ml->offset,
                         &rt, g_o2n_gfx_hooks, g_o2n_gfx_hook_count,
                         hooked, err, errsz);
    }
    install_movie(&rt, err, errsz);
    install_vdec(&rt, err, errsz);

    /* Probes & game log */
    g_probe_n = 0;
    for (uint32_t i = 0; i < gi->probe_count && g_probe_n < O2N_PROBE_MAX; i++)
        g_probes[g_probe_n++] = gi->probe[i];
    if (gi->has_present_gate && g_probe_n < O2N_PROBE_SLOTS) {
        g_gate_slot = g_probe_n;
        g_probes[g_probe_n++] = gi->present_gate;
    }
    if (gi->has_scene_gpu_time && g_probe_n < O2N_PROBE_SLOTS) {
        g_load_slot = g_probe_n;
        g_probes[g_probe_n++] = gi->scene_gpu_time;
    }
    if (gi->has_frame_steps && g_probe_n < O2N_PROBE_SLOTS) {
        g_steps_slot = g_probe_n;
        g_probes[g_probe_n++] = gi->frame_steps;
    }
    o2n_probe_set(g_probes, g_probe_n, gi->probe_if, gi->probe_if_count);
    o2n_probe_set_values(gi->probe_values, gi->probe_values_count);
    if (g_gate_slot < O2N_PROBE_SLOTS) o2n_probe_set_gate(g_gate_slot, gi->present_gate_reg);
    if (g_load_slot < O2N_PROBE_SLOTS) o2n_probe_set_load(g_load_slot, gi->scene_gpu_time_reg);
    if (g_steps_slot < O2N_PROBE_SLOTS) o2n_probe_set_steps(g_steps_slot, gi->frame_steps_reg);

    for (uint32_t i = 0; i < gi->game_log_count; i++) {
        install_at_entry("game_log", &gi->game_log[i], i,
                         (uint64_t)(uintptr_t)o2n_game_log_entry, false, gi, &rt, err, errsz);
    }
    for (uint32_t i = 0; i < g_probe_n; i++) {
        install_at_entry("probe", &g_probes[i], i,
                         (uint64_t)(uintptr_t)o2n_probe_entry, true, gi, &rt, err, errsz);
    }

    if (g_b.lay.count > 0) {
        const O2nModuleLayout *main_ml = &g_b.lay.mod[0];
        o2n_mods_boot((uint8_t *)(uintptr_t)(g_b.src + main_ml->offset),
                      main_ml->hdr.seg[0].size, g_b.dst + main_ml->offset,
                      main_ml->hdr.module_id, g_mod_game_dir, &rt);
    }

    /* Profile patches */
    O2nSceneChoice sc;
    memset(&sc, 0, sizeof(sc));
    O2nPatch use[O2N_PATCH_USE_MAX];
    uint32_t scene_words = 0;
    int np = o2n_patch_plan(gi, cfg, &sc, use, O2N_PATCH_USE_MAX, &scene_words, err, errsz);
    if (np < 0) {
        virtmemUnlock();
        goto fail;
    }
    np = (int)drop_prewritten(use, (uint32_t)np);
    g_b.text.cave_addr = g_b.cave;
    g_b.text.cave_bytes = (uint32_t)g_b.cave_size;
    for (uint32_t i = 0; i < g_b.lay.count; i++) {
        const O2nModuleLayout *ml = &g_b.lay.mod[i];
        bool applied[O2N_PATCH_USE_MAX];
        memset(applied, 0, sizeof(applied));
        o2n_patch_apply((uint8_t *)(uintptr_t)(g_b.src + ml->offset),
                        ml->hdr.seg[0].size, ml->hdr.seg[1].mem_off, ml->hdr.seg[1].size,
                        ml->name, use, (uint32_t)np, applied, err, errsz);
    }

    Handle self = o2n_loader_self(&hrc);
    if (!self) {
        virtmemUnlock();
        FAIL("no process handle (0x%x)", hrc);
    }
    for (uint32_t i = 0; i < g_b.lay.count; i++) {
        const O2nModuleLayout *ml = &g_b.lay.mod[i];
        Result mrc = svcMapProcessCodeMemory(self, g_b.dst + ml->offset,
                                             g_b.src + ml->offset, ml->size);
        if (R_FAILED(mrc)) {
            virtmemUnlock();
            FAIL("map module %s failed (0x%x)", ml->name, mrc);
        }
    }
    if (g_b.lay.patch_size) {
        Result mrc = svcMapProcessCodeMemory(self, g_b.dst + g_b.lay.patch_offset,
                                             g_b.src + g_b.lay.patch_offset,
                                             g_b.lay.patch_size);
        if (R_FAILED(mrc)) {
            virtmemUnlock();
            FAIL("map patch area failed (0x%x)", mrc);
        }
    }
    g_b.code_mapped = true;
    virtmemUnlock();

    o2n_movie_start();
    o2n_vdec_start();
    o2n_mods_start();

    for (uint32_t i = 0; i < g_b.lay.count; i++) {
        const O2nModuleLayout *ml = &g_b.lay.mod[i];
        o2n_loader_protect_module(g_b.dst + ml->offset, &ml->hdr, ml->size);
    }
    if (g_b.lay.patch_size)
        svcSetProcessMemoryPermission(self, g_b.dst + g_b.lay.patch_offset,
                                      g_b.lay.patch_size, Perm_Rx);

    g_b.stack_src = g_b.src + g_b.lay.total_size;
    virtmemLock();
    g_b.stack_dst = (uint64_t)(uintptr_t)virtmemFindStack((size_t)g_b.stack_size, STACK_GUARD);
    virtmemUnlock();
    if (!g_b.stack_dst) FAIL("no stack address space");
    if (R_FAILED(svcMapMemory((void *)(uintptr_t)g_b.stack_dst,
                              (void *)(uintptr_t)g_b.stack_src, g_b.stack_size)))
        FAIL("map game stack failed");
    g_b.stack_mapped = true;

    o2n_gate_reset();
    o2n_ipc_reset();
    o2n_ro_setup(&g_b.opt);
    o2n_ro_set_entries(gi->game_log, gi->game_log_count, g_probes, g_probe_n);
    o2n_ro_set_patches(g_b.nro_patches, g_b.nro_patch_count, boot_text, &g_b.text);
    o2n_ipc_set_language(gi->language);
    if (cfg->system_language) o2n_ipc_set_system_language(system_language_code());
    o2n_ipc_set_vibration_gain(gi->vibration_gain);
    o2n_ipc_set_local_comm_id(gi->local_comm_id);
    o2n_ipc_set_readable(o2n_boot_readable);
    o2n_ipc_set_writable(o2n_boot_readable);
    o2n_ipc_set_scratch(o2n_gpu_arena_alloc, ipc_scratch_free);
    o2n_ipc_set_clock(uptime_ms);
    o2n_ipc_set_focus_hook(focus_changed);
    o2n_ipc_set_event_maker(local_event);
    o2n_stall_set_dumps(gi->stall_dump, gi->stall_dump_count);
    o2n_stall_set_samples(gi->stall_sample_s[0], gi->stall_sample_s[1]);
    o2n_nvn_set_game_dir(g_mod_game_dir);
    o2n_nvn_set_premap(cfg->gpu_pool_premap);
    cfg_premap = cfg->gpu_pool_premap;
    o2n_nvn_set_frame_gen(cfg->frame_gen);
    o2n_nvn_set_texture_size(cfg->texture_size_set ? cfg->texture_size : gi->texture_size);
    o2n_nvn_set_max_anisotropy(gi->max_aniso);
    o2n_nvn_set_barrier_l2(gi->barrier_l2);
    o2n_nvn_set_bind_cache(gi->bind_cache);
    o2n_nvn_set_gs_fold(gi->gs_fold);
    o2n_nvn_set_async_submit(!gi->async_submit_off);
    o2n_nvn_set_render_cond(gi->render_cond);
    o2n_nvn_set_sync_ahead(gi->sync_ahead);
    o2n_nvn_set_frame_ahead(gi->frame_ahead);
    o2n_nvn_set_clear_skip(gi->clear_skip);
    o2n_nvn_set_tiled_cache(gi->tiled_cache);
    o2n_nvn_set_cached_pools(gi->cached_pools);
    o2n_nvn_set_uncached_pools(gi->uncached_pools);
    o2n_nvn_set_dither(gi->dither);
    o2n_nvn_set_timestamps(gi->timestamps);
    o2n_nvn_set_map_headroom(gi->map_headroom_mib);
    o2n_nvn_set_map_quick(gi->map_quick);
    o2n_nvn_set_shader_prefetch(gi->shader_prefetch_mib);
    o2n_nvn_set_present_pacing(gi->present_pacing);
    if (gi->swapchain_images) o2n_nvn_set_swapchain_images(gi->swapchain_images);
    o2n_commit_set_oom_wake(gi->memory_wait_wake);
    o2n_reclaim_set_urgent_below(gi->reclaim_urgent_below_mib);

    g_o2n_gate.module_count = g_b.lay.count;
    for (uint32_t i = 0; i < g_b.lay.count && i < O2N_GATE_MAX_MODULES; i++) {
        const O2nModuleLayout *ml = &g_b.lay.mod[i];
        o2n_strlcpy(g_o2n_gate.modules[i].name, ml->name, sizeof(g_o2n_gate.modules[i].name));
        g_o2n_gate.modules[i].start = g_b.dst + ml->offset;
        g_o2n_gate.modules[i].end = g_b.dst + ml->offset + ml->size;
    }
    g_o2n_gate.modules_start = g_b.dst;
    g_o2n_gate.modules_end = g_b.dst + g_b.lay.total_size;
    g_o2n_gate.svc_trace = cfg->svc_trace;
    g_o2n_gate.ipc_trace = cfg->ipc_trace;
    g_o2n_gate.retry_stop = cfg->retry_stop;
    g_o2n_gate.main_core = (int32_t)g_b.npdm.main_core;
    g_o2n_gate.main_prio = (int32_t)g_b.npdm.main_priority;
    log_heap_layout(g_b.extra);

    if (cfg->boot_stop == O2N_STOP_MAP) {
        cleanup();
        o2n_summary_write("Map test passed.");
        o2n_logfile_close();
        return 0;
    }

    const char *hide[O2N_ROMFS_HIDE_MAX];
    for (uint32_t i = 0; i < gi->romfs_hide_count; i++) hide[i] = gi->romfs_hide[i];
    o2n_romfs_start(g_b.dump.romfs, hide, gi->romfs_hide_count);
    if (cfg->romfs_read_ahead) o2n_romfs_io_set_read_ahead(true);
    if (gi->memory == O2N_MEMORY_LAZY) {
        uint64_t lbytes = (uint64_t)(gi->lazy_heap_mib ? gi->lazy_heap_mib : O2N_LAZY_HEAP_MIB_DEFAULT) << 20;
        uint32_t shift = 16u;
        uint32_t kib = gi->lazy_chunk_kib ? gi->lazy_chunk_kib : O2N_LAZY_CHUNK_KIB_DEFAULT;
        while ((1u << shift) < (kib << 10) && shift < 22u) shift++;
        o2n_commit_start(lbytes, shift, gi->lazy_alias);
        if (gi->zalias_probe) o2n_zalias_probe();
        o2n_reclaim_own();
        o2n_pin_start();
        o2n_nvn_gpu_pools_on(gi->zram_pools);
        o2n_zram_set_hot_backoff(gi->zram_hot_backoff);
        if (cfg->ram_compression_set ? cfg->ram_compression : gi->ram_compression) {
            o2n_zram_start();
            if (cfg->diagnostics) o2n_zram_self_test();
        }
    }

    memset(&g_game_boot, 0, sizeof(g_game_boot));
    g_game_boot.entry = g_b.dst;
    Handle th = 0;
    Result trc = svcCreateThread(&th, (void *)(uintptr_t)o2n_game_entry, &g_game_boot,
                                 (void *)(uintptr_t)(g_b.stack_dst + g_b.stack_size),
                                 (s32)g_b.npdm.main_priority, (s32)g_b.npdm.main_core);
    if (R_FAILED(trc)) FAIL("create game thread failed (0x%x)", trc);
    u64 main_tid = 0;
    svcGetThreadId(&main_tid, th);
    o2n_stall_set_main(main_tid);
    o2n_summary_write("Game thread created; entering game.");
    o2n_logfile_set_mirror(NULL);
    if (hooks && hooks->release_display) hooks->release_display();

    g_o2n_gfx.overlay = cfg->overlay;
    g_o2n_gfx.fps_limit = cfg->fps_limit;
    g_o2n_gfx.docked_output = cfg->docked_output;
    g_o2n_gfx.upscale = o2n_present_upscale(gi, cfg);
    g_o2n_gfx.scene_upscale = o2n_scene_upscale(gi, cfg);
    g_o2n_gfx.scene_fxaa = o2n_scene_fxaa(gi, cfg);
    g_o2n_gfx.diagnostics = cfg->diagnostics;
    g_o2n_gfx.draw_timing = cfg->draw_timing;
    g_o2n_gfx.frame_timestamps = (cfg->gpu_timing != 0);
    g_o2n_gfx.draw_dump_sticks = cfg->draw_dump_sticks;
    o2n_gfx_set_caller_priority(gi->caller_prio_own != 0u);

    if (cfg->diagnostics) hb_open();
    o2n_gfx_service_start();
    o2n_nvn_selftest();
    if (cfg->diagnostics) o2n_stall_relief_self_test();

    boot_wd_start(th);
    boot_step("saltynx");
    o2n_saltynx_find();
    boot_step("handheld clocks");
    handheld_clocks(gi);
    boot_step("nvn clocks");
    o2n_nvn_clocks_open();
    boot_step("appletExit");
    __nx_applet_exit_mode = 2;
    appletExit();
    probe_applet_free();
    smExit();
    log_limits("at game entry");
    o2n_gate_note_thread(th);
    o2n_stall_arm();
    trc = svcStartThread(th);
    boot_wd_stop();
    if (R_FAILED(trc)) {
        O2N_ERR("svcStartThread failed: 0x%x", trc);
        o2n_summary_write("Could not start game thread.");
        leave();
    }
    supervise(th);
    return 0;

fail:
    cleanup();
    {
        char msg[256];
        snprintf(msg, sizeof(msg), "Boot failed: %s", err ? err : "unknown error");
        o2n_summary_write(msg);
    }
    o2n_logfile_close();
    return -1;
}

void o2n_on_launcher_crash(void) {
    o2n_summary_write("The Ounce2NX runtime itself crashed; see last.log.");
    o2n_logfile_close();
}
