/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Starts the game: its modules are loaded into the heap (boot_load.c), changed
   there (boot_code.c), mapped as code beside the launcher's, and entered on a new
   thread, as the kernel and rtld expect it. Until that thread runs, a failure
   undoes all of it and the launcher goes on. */

#include "boot_priv.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "o2n/commit.h"
#include "o2n/commit_boot.h"
#include "o2n/fpsblock.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/loader.h"
#include "o2n/modhook.h"
#include "o2n/movie.h"
#include "o2n/pinfault.h"
#include "o2n/reclaim.h"
#include "o2n/romfs_io.h"
#include "o2n/romfs_start.h"
#include "o2n/strip_file.h"
#include "o2n/stall.h"
#include "o2n/vdec.h"
#include "o2n/zram.h"

#define STACK_GUARD 0x4000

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

/* --- undo ------------------------------------------------------------------ */

/* Says so if a part is still mapped; for the ones below. */
static bool gone(Result rc, const char *what)
{
    if (R_SUCCEEDED(rc)) {
        return true;
    }
    O2N_ERR("cleanup: unmap %s: 0x%x", what, rc);
    return false;
}

static bool unmap_stack(void)
{
    return gone(svcUnmapMemory((void *)g_boot.stack_dst, (void *)g_boot.stack_src,
                               g_boot.stack_size),
                "stack");
}

/* All of it is tried, whatever fails. */
static bool unmap_code(void)
{
    const O2nArenaLayout *lay = &g_boot.lay;
    bool all = true;
    for (const O2nModuleLayout *ml = lay->mod; ml < lay->mod + lay->count; ml++) {
        all &= gone(o2n_loader_unmap_module(g_boot.dst + ml->offset, g_boot.src + ml->offset,
                                            &ml->hdr, ml->size),
                    ml->name);
    }
    all &= gone(svcUnmapProcessCodeMemory(g_boot.self, g_boot.dst + lay->patch_offset,
                                          g_boot.src + lay->patch_offset, lay->patch_size),
                "patch area");
    return all;
}

/* Undoes what the boot has done so far, the last first. The heap gets smaller
   only if nothing of it is mapped elsewhere any more. */
static void cleanup(void)
{
    bool heap_free = true;
    if (g_boot.stack_mapped) {
        heap_free &= unmap_stack();
    }
    if (g_boot.code_mapped) {
        heap_free &= unmap_code();
    }
    if (g_boot.heap && heap_free) {
        const Result rc = o2n_heap_set_extra(0, NULL);
        if (R_FAILED(rc)) {
            O2N_ERR("cleanup: shrink heap: 0x%x", rc);
        }
    }
    g_boot.stack_mapped = g_boot.code_mapped = g_boot.heap = false;
    o2n_gate_reset();
}

/* --- mapped -------------------------------------------------------------------- */

/* Each part of the code gets the permissions it runs with. */
static bool protect_code(void)
{
    const O2nArenaLayout *lay = &g_boot.lay;
    const char *part = "the patch area";
    Result rc = 0;
    for (uint32_t m = 0; m < lay->count && R_SUCCEEDED(rc); m++) {
        const O2nModuleLayout *ml = &lay->mod[m];
        const uint64_t at = g_boot.dst + ml->offset;
        rc = o2n_loader_protect_module(at, &ml->hdr, ml->size);
        if (R_FAILED(rc)) {
            part = ml->name;
        } else {
            O2N_INFO("mapped %-8s at 0x%lx", ml->name, LU(at));
        }
    }
    if (R_SUCCEEDED(rc)) {
        o2n_logfile_pump();
        rc = svcSetProcessMemoryPermission(g_boot.self, g_boot.dst + lay->patch_offset,
                                           lay->patch_size, Perm_Rx);
    }
    return R_SUCCEEDED(rc) || boot_fail("permissions for %s: 0x%x", part, rc);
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
        g_o2n_movie_player.start();
    }
    if (g_boot.vdec_hooks > 0) {
        g_o2n_vdec_player.start();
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

/* A path in the game's folder; false, and an empty one, if it is too long. */
static bool in_game_dir(char out[O2N_PATH_MAX], const char *name)
{
    if (snprintf(out, O2N_PATH_MAX, "%s/%s", g_boot.dir, name) < O2N_PATH_MAX) {
        return true;
    }
    out[0] = '\0';
    return false;
}

static void start_romfs(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    const char *hidden[O2N_ROMFS_HIDE_MAX];
    char path[O2N_PATH_MAX];
    for (uint32_t i = 0; i < gi->romfs_hide_count; i++) {
        hidden[i] = gi->romfs_hide[i];
    }
    (void)in_game_dir(path, O2N_LANGPACK_DIR); /* docs/language-packs.md */
    if (!o2n_romfs_start(g_boot.dump.romfs, hidden, gi->romfs_hide_count, path)) {
        return;
    }
    if (in_game_dir(path, O2N_ROVL_NAME)) {
        o2n_romfs_overlay_start(path); /* parts of files from movies.pack (o2n/romfs.h) */
    }
    if (g_boot.cfg->romfs_read_ahead) {
        o2n_romfs_io_set_read_ahead(true);
        O2N_INFO("romfs: read ahead on (small sequential reads served from a 256 KiB window)");
    }
}

static void start_files(void)
{
    char path[O2N_PATH_MAX];
    uint64_t size, key;
    start_romfs();
    if (o2n_romfs_io_image(&size, &key)) {
        o2n_start_reads_begin(g_boot.dir, size, key);
    }
    if (g_boot.cfg->loading_screen == O2N_LOADING_DITTO) {
        o2n_strip_begin(g_boot.dir);
    }
    if (in_game_dir(path, "aoc")) { /* add-ons: aoc/<16 hex digits>/romfs/ */
        o2n_aoc_start(path, g_boot.npdm.program_id);
    }
    o2n_logfile_pump();
}

/* Heap that takes memory only where the game writes. */
static bool start_lazy_memory(const O2nGameInfo *gi)
{
    uint32_t chunk_log2 = 10;
    if (gi->memory != O2N_MEMORY_LAZY) {
        O2N_INFO("memory = real: the game gets the real heap");
        return false;
    }
    for (uint32_t kib = gi->lazy_chunk_kib; kib > 1; kib = (kib + 1) / 2) {
        chunk_log2++;
    }
    if (!o2n_commit_start((uint64_t)gi->lazy_heap_mib << 20, chunk_log2, gi->lazy_alias)) {
        O2N_ERR("lazy memory is not available; the game gets the real heap");
        return false;
    }
    o2n_reclaim_own();
    o2n_pin_start();
    /* Needs the heap as aliases: there every chunk taken passes zram.c's look
       at the GPU's blocks. */
    o2n_nvn_gpu_pools_on(gi->zram_pools && gi->lazy_alias);
    return true;
}

static void start_heap(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    if (gi->mem_bad_line) {
        O2N_ERR("game.ini line %u: invalid memory setting; the default is used",
                gi->mem_bad_line);
    }
    if (!start_lazy_memory(gi)) {
        return;
    }
    o2n_zram_set_hot_backoff(gi->zram_hot_backoff); /* before zram.c starts */
    if (g_boot.cfg->ram_compression && o2n_zram_start()) {
        if (o2n_zram_hot_backoff()) {
            O2N_INFO("memory: RAM compression keeps chunks the game brings back again "
                     "out for 4 to 64 laps, longer each time, at most 8 while a game "
                     "thread waits for memory (zram_hot_backoff)");
        }
        if (g_boot.cfg->diagnostics) {
            o2n_zram_self_test();
        }
    }
}

/* --- entry ------------------------------------------------------------------------ */

/* The game's main thread, not yet running; 0 if there is none. */
static Handle make_thread(void)
{
    static O2nGameBoot boot; /* o2n_game_entry reads it */
    const O2nModuleLayout *first = &g_boot.lay.mod[0];
    const int prio = g_boot.npdm.main_priority, core = g_o2n_gate.main_core;
    void *const stack_top = (void *)(g_boot.stack_dst + g_boot.stack_size);
    Handle thread = 0;
    u64 id = 0;
    boot.entry = g_boot.dst + first->offset;
    const Result rc =
        svcCreateThread(&thread, (void *)&o2n_game_entry, &boot, stack_top, prio, core);
    if (R_FAILED(rc)) {
        boot_fail("create game main thread (prio %d core %d): 0x%x", prio, core, rc);
        return 0;
    }
    boot.thread_handle = thread;
    svcGetThreadId(&id, thread);
    o2n_stall_set_main(id);
    O2N_INFO("entering %s at 0x%lx (thread handle 0x%x, id %lu, prio %d, core %d), uptime %lu "
             "ms",
             first->name, LU(boot.entry), thread, LU(id), prio, core,
             LU(armTicksToNs(armGetSystemTick()) / 1000000));
    return thread;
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
    const bool running = o2n_gfx_service_start();
    if (running) {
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

/* am lets one appletOE session be open: waits, up to a second, until it is free
   for the game. The log says whether it is. */
static void wait_for_applet(void)
{
    enum { TRIES = 40, PAUSE_NS = 25000000 };
    Service applet;
    Result rc = smGetService(&applet, "appletOE");
    int tries = 1;
    while (R_FAILED(rc)) {
        svcSleepThread(PAUSE_NS);
        if (tries == TRIES) {
            break;
        }
        rc = smGetService(&applet, "appletOE");
        tries++;
    }
    if (R_SUCCEEDED(rc)) {
        serviceClose(&applet);
    }
    O2N_INFO("appletOE after closing the launcher's applet: 0x%x (try %d)", rc, tries);
    svcSleepThread(2 * PAUSE_NS); /* am sees that one closed, too */
}

/* What still needs the launcher's applet or sm. */
static void last_calls(void)
{
    o2n_saltynx_find();
    boot_handheld_clocks();
    o2n_nvn_clocks_open();
}

static void close_applet(void)
{
    __nx_applet_exit_mode = 2;
    appletExit();
}

static void log_entry_state(void)
{
    u64 region = 0;
    boot_log_limits("at game entry");
    svcGetInfo(&region, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0);
    O2N_INFO("heap region start at game entry: 0x%lx (launcher base 0x%lx)", LU(region),
             LU(o2n_heap_base()));
}

/* The game opens appletOE and sm itself, and an application gets one session
   of each: the launcher's are closed here. The watchdog names the step that
   does not come back. */
static void hand_over(void)
{
    static const struct {
        const char *name;
        void (*run)(void);
    } steps[] = {
        {"SaltyNX and the clocks", last_calls},
        {"closing the launcher's applet", close_applet},
        {"waiting for a free appletOE session", wait_for_applet},
        {"closing sm", smExit},
        {"the limits at game entry", log_entry_state},
    };
    boot_watch_start();
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        boot_watch_step(steps[i].name);
        steps[i].run();
    }
}

static void NX_NORETURN run_game(Handle thread)
{
    boot_watch_step("starting the game thread");
    o2n_gate_note_thread(thread);
    o2n_stall_arm(); /* before its first instruction */
    const Result rc = svcStartThread(thread);
    boot_watch_stop();
    if (R_SUCCEEDED(rc)) {
        boot_supervise(thread);
    }
    /* Too late to undo: the launcher has no applet any more. */
    O2N_ERR("start game main thread: 0x%x", rc);
    o2n_summary_write("Could not start the game thread; see last.log.");
    boot_leave();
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

/* Back to the launcher as it was, with the reason in g_boot.err. */
static int finish_failed(void)
{
    char summary[300];
    snprintf(summary, sizeof(summary), "Boot failed: %s", g_boot.err);
    cleanup();
    return finish(-1, summary);
}

/* Everything up to the mapped code. */
static bool prepare(void)
{
    if (!boot_check_profile()) {
        return false;
    }
    boot_log_options();
    set_probes();
    return boot_find_game() && boot_load_modules() && map_game();
}

/* Does not come back once the game's thread is there. */
static int enter_game(const O2nBootHooks *hooks)
{
    start_files();
    start_heap();
    o2n_logfile_pump();
    const Handle thread = make_thread();
    if (!thread) {
        return finish_failed();
    }
    /* What the user reads if the game never comes back here; the app knows the text. */
    o2n_summary_write("Game entered but the runtime did not write a final report "
                      "(hang, or the app was closed). See last.log.");
    o2n_logfile_pump();
    start_graphics(hooks);
    hand_over();
    run_game(thread);
}

int o2n_boot(const O2nConfig *cfg, const O2nGameInfo *gi, const char *game,
             const O2nBootHooks *hooks, char *err, size_t errsz)
{
    err[0] = '\0';
    memset(&g_boot, 0, sizeof(g_boot));
    g_boot.cfg = cfg;
    g_boot.gi = gi;
    g_boot.game = game;
    g_boot.err = err;
    g_boot.errsz = errsz;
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
    if (!prepare()) {
        return finish_failed();
    }
    if (cfg->boot_stop == O2N_STOP_MAP) {
        O2N_INFO("boot_stop = map: everything mapped; undoing");
        cleanup();
        boot_log_memory("after unmap");
        return finish(0, "Map test passed (boot_stop = map).");
    }
    return enter_game(hooks);
}

/* From libnx's exception handler, on the launcher's side. */
void o2n_on_launcher_crash(void)
{
    o2n_summary_write("The runtime itself crashed, not the game; see last.log.");
    o2n_logfile_close();
}
