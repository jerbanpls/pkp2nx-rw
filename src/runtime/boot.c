/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Starts the game: its modules are loaded into the heap, changed there
   (boot_code.c), mapped as code beside the launcher's, and entered on a new
   thread, as the kernel and rtld expect it. Until that thread runs, a failure
   undoes all of it and the launcher goes on. */

#include "boot_priv.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "o2n/commit.h"
#include "o2n/commit_boot.h"
#include "o2n/fpsblock.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/loader.h"
#include "o2n/modhook.h"
#include "o2n/movie.h"
#include "o2n/nso.h"
#include "o2n/pinfault.h"
#include "o2n/reclaim.h"
#include "o2n/romfs_expect.h"
#include "o2n/romfs_io.h"
#include "o2n/romfs_start.h"
#include "o2n/strip_file.h"
#include "o2n/stall.h"
#include "o2n/vdec.h"
#include "o2n/zram.h"

#define STACK_GUARD 0x4000
#define STACK_DEFAULT 0x100000

Boot g_boot;

bool boot_fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_boot.err, g_boot.errsz, fmt, ap);
    va_end(ap);
    O2N_ERR("boot failed: %s", g_boot.err);
    return false;
}

uint8_t *boot_read_file(const char *path, size_t *len, size_t limit)
{
    uint8_t *data = NULL;
    struct stat st;
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    /* No buffer, so that the read is one request to the card: newlib's holds
       1 KiB, and would ask for each on its own. */
    setvbuf(f, NULL, _IONBF, 0);
    if (fstat(fileno(f), &st) == 0 && st.st_size > 0) {
        const size_t size = (size_t)st.st_size;
        const size_t want = limit && limit < size ? limit : size;
        data = malloc(want);
        if (data && fread(data, 1, want, f) != want) {
            free(data);
            data = NULL;
        }
        *len = size;
    }
    fclose(f);
    return data;
}

/* --- undo ------------------------------------------------------------------ */

/* The heap has to stay as it is if any of it is still mapped elsewhere. */
static void undone(Result rc, const char *what)
{
    if (R_FAILED(rc)) {
        O2N_ERR("cleanup: unmap %s: 0x%x", what, rc);
        g_boot.heap = false;
    }
}

static void cleanup(void)
{
    const O2nArenaLayout *lay = &g_boot.lay;
    if (g_boot.stack_mapped) {
        undone(svcUnmapMemory((void *)(uintptr_t)g_boot.stack_dst,
                              (void *)(uintptr_t)g_boot.stack_src, g_boot.stack_size),
               "stack");
        g_boot.stack_mapped = false;
    }
    if (g_boot.code_mapped) {
        for (uint32_t m = 0; m < lay->count; m++) {
            const O2nModuleLayout *ml = &lay->mod[m];
            undone(o2n_loader_unmap_module(g_boot.dst + ml->offset, g_boot.src + ml->offset,
                                           &ml->hdr, ml->size),
                   ml->name);
        }
        undone(svcUnmapProcessCodeMemory(g_boot.self, g_boot.dst + lay->patch_offset,
                                         g_boot.src + lay->patch_offset, lay->patch_size),
               "patch area");
        g_boot.code_mapped = false;
    }
    if (g_boot.heap) {
        const Result rc = o2n_heap_set_extra(0, NULL);
        if (R_FAILED(rc)) {
            O2N_ERR("cleanup: shrink heap: 0x%x", rc);
        }
        g_boot.heap = false;
    }
    o2n_gate_reset();
}

/* --- the dump ---------------------------------------------------------------- */

/* A copy that stopped part way is told now (o2n/romfs_expect.h), before the
   game ends itself at a missing file. */
static bool check_romfs(void)
{
    const O2nDump *dump = &g_boot.dump;
    char dir[O2N_PATH_MAX], why[200];
    o2n_strlcpy(dir, dump->romfs, sizeof(dir));
    if (!dir[0]) {
        /* No folder, or it would have been found: beside exefs. */
        const char *name = strrchr(dump->exefs, '/');
        if (name) {
            snprintf(dir, sizeof(dir), "%.*s/romfs", (int)(name - dump->exefs), dump->exefs);
        }
    }
    return o2n_romfs_expect_check(dir, why, sizeof(why)) || boot_fail("%s", why);
}

static bool read_npdm(void)
{
    O2nNpdm *np = &g_boot.npdm;
    char path[O2N_PATH_MAX + 32], why[128];
    size_t len;
    snprintf(path, sizeof(path), "%s/main.npdm", g_boot.dump.exefs);
    uint8_t *data = boot_read_file(path, &len, 0);
    if (!data) {
        return boot_fail("cannot read %s", path);
    }
    const bool good = o2n_npdm_parse(data, len, np, why, sizeof(why)) == 0;
    free(data);
    if (!good) {
        return boot_fail("main.npdm: %s", why);
    }
    O2N_INFO("npdm \"%s\" program %016lx: %s, %s-bit, address space %u, main thread prio %u core "
             "%u stack 0x%x, threads prio %u..%u cores %u..%u, system resource 0x%x",
             np->name, LU(np->program_id), np->switch2 ? "Switch 2" : "Switch 1",
             np->is_64bit ? "64" : "32", np->address_space, np->main_priority, np->main_core,
             np->main_stack_size, np->highest_priority, np->lowest_priority, np->min_core,
             np->max_core, np->system_resource);
    return np->is_64bit || boot_fail("32-bit programs are not supported");
}

static bool find_game(void)
{
    const O2nDump *dump = &g_boot.dump;
    snprintf(g_boot.dir, sizeof(g_boot.dir), "%s/%s", O2N_GAMES_DIR, g_boot.game);
    o2n_nvn_set_game_dir(g_boot.dir); /* where the shader pack is */
    if (o2n_dump_discover(g_boot.dir, &g_boot.dump, g_boot.err, g_boot.errsz) != 0) {
        O2N_ERR("boot failed: %s", g_boot.err);
        return false;
    }
    O2N_INFO("exefs %s (version %u), romfs %s", dump->exefs, dump->exefs_version,
             dump->romfs[0] ? dump->romfs : "(none)");
    return check_romfs() && read_npdm();
}

/* --- the modules, in the heap ------------------------------------------------- */

static uint8_t *read_module(const char *name, size_t *len, size_t limit)
{
    char path[O2N_PATH_MAX + 32];
    snprintf(path, sizeof(path), "%s/%s", g_boot.dump.exefs, name);
    uint8_t *data = boot_read_file(path, len, limit);
    if (!data) {
        boot_fail("cannot read %s", path);
    }
    return data;
}

static bool lay_out_modules(void)
{
    for (uint32_t k = 0; k < g_boot.dump.module_count; k++) {
        const char *name = g_boot.dump.modules[k];
        O2nNsoHeader header;
        char why[128];
        size_t len;
        uint8_t *head = read_module(name, &len, O2N_NSO_HEADER_SIZE);
        if (!head) {
            return false;
        }
        const bool good =
            o2n_nso_parse(head, O2N_NSO_HEADER_SIZE, len, &header, why, sizeof(why)) == 0;
        free(head);
        if (!good) {
            return boot_fail("%s: %s", name, why);
        }
        o2n_layout_add(&g_boot.lay, name, &header);
    }
    return true;
}

/* Unpacks a module and counts what the rewriter will need for it. */
static bool load_module(const O2nModuleLayout *ml, uint64_t *patch_words)
{
    const u64 from = armGetSystemTick();
    O2nRewriteStats st;
    char why[128], id[33];
    size_t len;
    uint8_t *file = read_module(ml->name, &len, 0);
    if (!file) {
        return false;
    }
    const bool good = o2n_nso_load(&ml->hdr, file, len, boot_image(ml), ml->size, why,
                                   sizeof(why)) == 0;
    free(file);
    if (!good) {
        return boot_fail("%s: %s", ml->name, why);
    }
    o2n_rewrite_scan((const uint32_t *)(const void *)boot_image(ml), ml->hdr.seg[0].size / 4,
                     &g_boot.opt, &st);
    o2n_build_id_hex(ml->hdr.module_id, id);
    O2N_INFO("%-8s build %s at +0x%08lx size 0x%08lx: ret_pac %u nop %u rcpc %u lse %u svc "
             "%u tick %u (read+load+scan %lu ms)",
             ml->name, id, LU(ml->offset), LU(ml->size), st.sites[O2N_SITE_RET_PAC],
             st.sites[O2N_SITE_NOP], st.sites[O2N_SITE_RCPC], st.sites[O2N_SITE_LSE],
             st.sites[O2N_SITE_SVC], st.sites[O2N_SITE_TICK],
             LU(armTicksToNs(armGetSystemTick() - from) / 1000000));
    if (st.unsupported) {
        return boot_fail("%s: %u instruction(s) the rewriter cannot translate; first %08x at "
                         "text+0x%x",
                         ml->name, st.unsupported, st.first_unsupported_insn,
                         st.first_unsupported_off);
    }
    *patch_words += st.patch_words;
    o2n_logfile_pump();
    return true;
}

/* The recording buffer ends the runtime's part of the heap, so the game's
   starts after it. The graphics service gives it to am once the game runs
   (gfx_service.c), when no cleanup can shrink the heap any more. */
static void reserve_recording(void)
{
    const uint64_t with = g_boot.extra + O2N_VIDEO_CAPTURE_BYTES;
    const Result rc = o2n_heap_set_extra(with, NULL);
    if (R_FAILED(rc)) {
        O2N_ERR("video_capture: no 0x%lx bytes for the recording buffer (0x%x); recording is "
                "off",
                LU(O2N_VIDEO_CAPTURE_BYTES), rc);
        return;
    }
    g_boot.record = g_boot.src + g_boot.extra;
    g_boot.extra = with;
    O2N_INFO("video_capture: 0x%lx bytes set aside for the recording buffer",
             LU(O2N_VIDEO_CAPTURE_BYTES));
}

/* Heap for the modules first; only their code tells how much the patch area
   takes, which follows them, before the main thread's stack. */
static bool load_modules(void)
{
    O2nArenaLayout *lay = &g_boot.lay;
    const uint32_t stack = g_boot.npdm.main_stack_size;
    if (!lay_out_modules()) {
        return false;
    }
    const O2nModuleLayout *last = &lay->mod[lay->count - 1];
    const uint64_t end = last->offset + last->size;
    boot_log_memory("before load");
    o2n_logfile_pump();

    g_boot.extra = O2N_ALIGN_UP(end, O2N_HEAP_ALIGN);
    Result rc = o2n_heap_set_extra(g_boot.extra, &g_boot.src);
    if (R_FAILED(rc)) {
        return boot_fail("heap for 0x%lx bytes of modules: 0x%x", LU(g_boot.extra), rc);
    }
    g_boot.heap = true;
    memset((void *)(uintptr_t)g_boot.src, 0, end);
    g_boot.opt.scale_ticks = g_boot.npdm.switch2;
    g_boot.opt.gate_entry = (uint64_t)(uintptr_t)&o2n_svc_trampoline;
    uint64_t patch_words = 0;
    for (uint32_t m = 0; m < lay->count; m++) {
        if (!load_module(&lay->mod[m], &patch_words)) {
            return false;
        }
    }
    if (!boot_patch_words(&patch_words)) {
        return false;
    }
    o2n_layout_finish(lay, patch_words);

    g_boot.stack_size = O2N_ALIGN_UP(stack ? stack : STACK_DEFAULT, 0x1000);
    g_boot.stack_src = g_boot.src + lay->total_size;
    const uint64_t need = O2N_ALIGN_UP(lay->total_size + g_boot.stack_size, O2N_HEAP_ALIGN);
    if (need > g_boot.extra) {
        rc = o2n_heap_set_extra(need, NULL);
        if (R_FAILED(rc)) {
            return boot_fail("heap for patch area and stack (0x%lx bytes): 0x%x", LU(need), rc);
        }
        g_boot.extra = need;
    }
    memset((void *)(uintptr_t)(g_boot.src + end), 0, need - end);
    if (g_boot.cfg->video_capture) {
        reserve_recording();
    }
    O2N_INFO("arena 0x%lx bytes (patch area 0x%lx at +0x%lx), stack 0x%lx", LU(lay->total_size),
             LU(lay->patch_size), LU(lay->patch_offset), LU(g_boot.stack_size));
    return true;
}

/* --- mapped -------------------------------------------------------------------- */

static bool protect_code(void)
{
    const O2nArenaLayout *lay = &g_boot.lay;
    Result rc;
    for (uint32_t m = 0; m < lay->count; m++) {
        const O2nModuleLayout *ml = &lay->mod[m];
        rc = o2n_loader_protect_module(g_boot.dst + ml->offset, &ml->hdr, ml->size);
        if (R_FAILED(rc)) {
            return boot_fail("permissions for %s: 0x%x", ml->name, rc);
        }
        O2N_INFO("mapped %-8s at 0x%lx", ml->name, LU(g_boot.dst + ml->offset));
    }
    o2n_logfile_pump();
    rc = svcSetProcessMemoryPermission(g_boot.self, g_boot.dst + lay->patch_offset,
                                       lay->patch_size, Perm_Rx);
    return R_SUCCEEDED(rc) || boot_fail("permissions for the patch area: 0x%x", rc);
}

static bool map_stack(void)
{
    Result rc = MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    virtmemLock();
    void *at = virtmemFindStack(g_boot.stack_size, STACK_GUARD);
    if (at) {
        rc = svcMapMemory(at, (void *)(uintptr_t)g_boot.stack_src, g_boot.stack_size);
    }
    virtmemUnlock();
    if (R_FAILED(rc)) {
        return boot_fail("map game stack: 0x%x", rc);
    }
    g_boot.stack_dst = (uint64_t)(uintptr_t)at;
    g_boot.stack_mapped = true;
    return true;
}

static bool map_game(void)
{
    uint32_t rc;
    g_boot.self = o2n_loader_self(&rc);
    if (!g_boot.self) {
        return boot_fail("own process handle: 0x%x", rc);
    }
    if (!boot_make_code()) {
        return false;
    }
    /* threadCreate takes the lock that boot_make_code held. */
    if (g_boot.movie_hooks > 0) {
        o2n_movie_start();
    }
    if (g_boot.vdec_hooks > 0) {
        o2n_vdec_start();
    }
    o2n_mods_start();
    if (!protect_code() || !map_stack()) {
        return false;
    }
    o2n_gate_reset();
    boot_apply_ipc();
    boot_apply_profile();
    boot_apply_gate();
    boot_log_memory("after map");
    boot_log_heap(g_o2n_gate.heap_reserve);
    o2n_logfile_pump();
    return true;
}

/* --- the game's files and heap --------------------------------------------------- */

static void start_files(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    const char *hide[O2N_ROMFS_HIDE_MAX];
    char path[O2N_PATH_MAX];
    for (uint32_t k = 0; k < gi->romfs_hide_count; k++) {
        hide[k] = gi->romfs_hide[k];
    }
    /* A language pack there replaces whole files (docs/language-packs.md). */
    if (snprintf(path, sizeof(path), "%s/%s", g_boot.dir, O2N_LANGPACK_DIR) >= (int)sizeof(path)) {
        path[0] = 0;
    }
    if (o2n_romfs_start(g_boot.dump.romfs, hide, gi->romfs_hide_count, path)) {
        /* Parts of files that come from movies.pack (o2n/romfs.h). */
        if (snprintf(path, sizeof(path), "%s/%s", g_boot.dir, O2N_ROVL_NAME) <
            (int)sizeof(path)) {
            o2n_romfs_overlay_start(path);
        }
        if (g_boot.cfg->romfs_read_ahead) {
            o2n_romfs_io_set_read_ahead(true);
            O2N_INFO("romfs: read ahead on (small sequential reads served from a 256 KiB window)");
        }
    }
    uint64_t image_size, image_key;
    if (o2n_romfs_io_image(&image_size, &image_key)) {
        o2n_start_reads_begin(g_boot.dir, image_size, image_key);
    }
    if (g_boot.cfg->loading_screen == O2N_LOADING_DITTO) {
        o2n_strip_begin(g_boot.dir);
    }
    /* Add-on content: aoc/<16 hex digits>/romfs/ */
    if (snprintf(path, sizeof(path), "%s/aoc", g_boot.dir) < (int)sizeof(path)) {
        o2n_aoc_start(path, g_boot.npdm.program_id);
    }
    o2n_logfile_pump();
}

static void start_heap(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    uint32_t chunk = 10; /* log2 of its bytes */
    if (gi->mem_bad_line) {
        O2N_ERR("game.ini line %u: invalid memory setting; the default is used",
                gi->mem_bad_line);
    }
    if (gi->memory != O2N_MEMORY_LAZY) {
        O2N_INFO("memory = real: the game gets the real heap");
        return;
    }
    while ((1u << (chunk - 10)) < gi->lazy_chunk_kib) {
        chunk++;
    }
    if (!o2n_commit_start((uint64_t)gi->lazy_heap_mib << 20, chunk, gi->lazy_alias)) {
        O2N_ERR("lazy memory is not available; the game gets the real heap");
        return;
    }
    o2n_reclaim_own();
    o2n_pin_start();
    /* Needs the heap as aliases: there every chunk taken passes zram.c's look
       at the GPU's blocks. */
    o2n_nvn_gpu_pools_on(gi->zram_pools && gi->lazy_alias);
    o2n_zram_set_hot_backoff(gi->zram_hot_backoff);
    if (!g_boot.cfg->ram_compression || !o2n_zram_start()) {
        return;
    }
    if (o2n_zram_hot_backoff()) {
        O2N_INFO("memory: RAM compression keeps chunks the game brings back again "
                 "out for 4 to 64 laps, longer each time, at most 8 while a game "
                 "thread waits for memory (zram_hot_backoff)");
    }
    if (g_boot.cfg->diagnostics) {
        o2n_zram_self_test();
    }
}

/* --- entry ------------------------------------------------------------------------ */

static bool make_thread(Handle *thread)
{
    static O2nGameBoot entry; /* o2n_game_entry reads it */
    const int prio = g_boot.npdm.main_priority, core = g_o2n_gate.main_core;
    u64 id = 0;
    entry.entry = g_boot.dst + g_boot.lay.mod[0].offset;
    const Result rc = svcCreateThread(thread, (void *)(uintptr_t)&o2n_game_entry, &entry,
                                      (void *)(uintptr_t)(g_boot.stack_dst + g_boot.stack_size),
                                      prio, core);
    if (R_FAILED(rc)) {
        return boot_fail("create game main thread (prio %d core %d): 0x%x", prio, core, rc);
    }
    entry.thread_handle = *thread;
    svcGetThreadId(&id, *thread);
    o2n_stall_set_main(id);
    O2N_INFO("entering %s at 0x%lx (thread handle 0x%x, id %lu, prio %d, core %d), uptime %lu "
             "ms",
             g_boot.lay.mod[0].name, LU(entry.entry), *thread, LU(id), prio, core,
             LU(armTicksToNs(armGetSystemTick()) / 1000000));
    return true;
}

/* The boot console shares the window with the graphics service, which needs the
   applet and sm: so it starts between the ends of the two. */
static void start_graphics(const O2nBootHooks *hooks)
{
    o2n_logfile_set_mirror(NULL);
    if (hooks && hooks->release_display) {
        hooks->release_display();
    }
    boot_apply_display();
    if (o2n_gfx_service_start()) {
        o2n_logfile_pump();
        o2n_nvn_selftest();
        o2n_logfile_pump();
    }
    if (g_boot.cfg->diagnostics) {
        o2n_stall_relief_self_test();
    }
}

/* libnx: 0 keeps an NSO's applet open until the process ends, 2 lets
   appletExit close it. */
extern u32 __nx_applet_exit_mode;

/* am lets one appletOE session be open. The log says whether it is free. */
static void look_for_applet(void)
{
    enum { TRIES = 40 };
    Result rc = 0;
    int k = 1;
    for (;; k++) {
        Service applet;
        rc = smGetService(&applet, "appletOE");
        if (R_SUCCEEDED(rc)) {
            serviceClose(&applet);
            break;
        }
        svcSleepThread(25000000);
        if (k == TRIES) {
            break;
        }
    }
    O2N_INFO("appletOE after closing the launcher's applet: 0x%x (try %d)", rc, k);
    svcSleepThread(50000000); /* am sees that one closed, too */
}

/* The game opens appletOE and sm itself, and an application gets one session
   of each: the launcher's are closed here. What needs one comes before. */
static void hand_over(void)
{
    u64 region = 0;
    boot_watch_start();
    boot_watch_step("SaltyNX and the clocks");
    o2n_saltynx_find();
    boot_handheld_clocks();
    o2n_nvn_clocks_open();
    boot_watch_step("closing the launcher's applet");
    __nx_applet_exit_mode = 2;
    appletExit();
    boot_watch_step("waiting for a free appletOE session");
    look_for_applet();
    boot_watch_step("closing sm");
    smExit();
    boot_watch_step("the limits at game entry");
    boot_log_limits("at game entry");
    svcGetInfo(&region, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0);
    O2N_INFO("heap region start at game entry: 0x%lx (launcher base 0x%lx)", LU(region),
             LU(o2n_heap_base()));
}

static void NX_NORETURN run_game(Handle thread)
{
    boot_watch_step("starting the game thread");
    o2n_gate_note_thread(thread);
    o2n_stall_arm();
    const Result rc = svcStartThread(thread);
    boot_watch_stop();
    if (R_FAILED(rc)) {
        O2N_ERR("start game main thread: 0x%x", rc);
        o2n_summary_write("Could not start the game thread; see last.log.");
        boot_leave();
    }
    boot_supervise(thread);
}

/* --- in order ----------------------------------------------------------------------- */

/* The probe veneers: game.ini's probes, then its other places that lead into
   the runtime. */
static uint32_t probe_slot(bool there, const O2nPatch *at)
{
    if (!there) {
        return O2N_PROBE_SLOTS;
    }
    g_boot.probes[g_boot.probe_n] = *at;
    return g_boot.probe_n++;
}

static void set_probes(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    memcpy(g_boot.probes, gi->probe, gi->probe_count * sizeof(gi->probe[0]));
    g_boot.probe_n = gi->probe_count;
    g_boot.gate_slot = probe_slot(gi->has_present_gate, &gi->present_gate);
    g_boot.load_slot = probe_slot(gi->has_scene_gpu_time, &gi->scene_gpu_time);
    g_boot.steps_slot = probe_slot(gi->has_frame_steps, &gi->frame_steps);
}

/* The mod folder can ask for a log at Normal for this run (Pokopia: its Testing
   features switch); absent, its address is NULL. */
extern bool o2n_mods_want_log(const char *game_dir) __attribute__((weak));

static bool open_log(const O2nBootHooks *hooks)
{
    char path[O2N_PATH_MAX];
    int level = g_boot.cfg->log_level;
    if (level < O2N_LOG_INFO && o2n_mods_want_log) {
        snprintf(path, sizeof(path), "%s/%s", O2N_GAMES_DIR, g_boot.game);
        if (o2n_mods_want_log(path)) {
            level = O2N_LOG_INFO;
        }
    }
    mkdir(O2N_SD_ROOT, 0777);
    mkdir(O2N_LOG_DIR, 0777);
    o2n_log_set_dir(g_boot.game); /* its own folder, or the shared one */
    snprintf(path, sizeof(path), "%s/last.log", o2n_log_dir());
    /* log_level off: no last.log, and the older ones stay. The summary for the
       settings app is written all the same. */
    if (level != O2N_LOG_OFF && !o2n_logfile_open(path)) {
        snprintf(g_boot.err, g_boot.errsz, "cannot create %s", path);
        return false;
    }
    o2n_log_set_level(level);
    o2n_logfile_set_mirror(hooks ? hooks->print : NULL);
    boot_apply_network();
    boot_log_header();
    if (level != g_boot.cfg->log_level) {
        O2N_INFO("log: Normal for this run because Testing features is on in the game; Log "
                 "detail is %s and stays so in the settings",
                 o2n_level_name(g_boot.cfg->log_level));
    }
    o2n_logfile_pump();
    return true;
}

static int finish(int result, const char *summary)
{
    o2n_summary_write(summary);
    o2n_logfile_close();
    return result;
}

static int finish_failed(void)
{
    char summary[300];
    snprintf(summary, sizeof(summary), "Boot failed: %s", g_boot.err);
    cleanup();
    return finish(-1, summary);
}

int o2n_boot(const O2nConfig *cfg, const O2nGameInfo *gi, const char *game,
             const O2nBootHooks *hooks, char *err, size_t errsz)
{
    Handle thread;
    memset(&g_boot, 0, sizeof(g_boot));
    g_boot.cfg = cfg;
    g_boot.gi = gi;
    g_boot.game = game;
    g_boot.err = err;
    g_boot.errsz = errsz;
    err[0] = 0;
    if (!envIsNso()) {
        /* Under hbloader the heap and the NPDM are another process's. */
        snprintf(err, errsz, "the runtime needs the game's installed NSP (this is the NRO build)");
        return -1;
    }
    if (!open_log(hooks)) {
        return -1;
    }
    if (o2n_selftest(err, errsz) != 0) {
        return finish(-1, "Self-test failed; see last.log.");
    }
    if (cfg->boot_stop == O2N_STOP_SELFTEST) {
        return finish(0, "Self-test passed (boot_stop = selftest).");
    }
    if (!boot_check_profile()) {
        return finish_failed();
    }
    boot_log_options();
    set_probes();
    if (!find_game() || !load_modules() || !map_game()) {
        return finish_failed();
    }
    if (cfg->boot_stop == O2N_STOP_MAP) {
        O2N_INFO("boot_stop = map: everything mapped; undoing");
        cleanup();
        boot_log_memory("after unmap");
        return finish(0, "Map test passed (boot_stop = map).");
    }
    start_files();
    start_heap();
    o2n_logfile_pump();
    if (!make_thread(&thread)) {
        return finish_failed();
    }
    /* What the user reads if the game never comes back here; the app knows the text. */
    static const char k_unfinished[] = "Game entered but the runtime did not write a final report "
                                       "(hang, or the app was closed). See last.log.";
    o2n_summary_write(k_unfinished);
    o2n_logfile_pump();
    start_graphics(hooks);
    hand_over();
    run_game(thread);
}

/* From libnx's exception handler, on the launcher's side. */
void o2n_on_launcher_crash(void)
{
    o2n_summary_write("The runtime itself crashed, not the game; see last.log.");
    o2n_logfile_close();
}
