/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The settings and the profile, handed to the parts of the runtime that act on
   them. What is not at its default is also said in the log. */

#include "boot_priv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ldn_control.h"
#include "o2n/arena.h"
#include "o2n/commit.h"
#include "o2n/gamelog.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/ipc.h"
#include "o2n/loader.h"
#include "o2n/lockspin.h"
#include "o2n/nro.h"
#include "o2n/nvn_cmd.h"
#include "o2n/nvn_fmt.h"
#include "o2n/pgate.h"
#include "o2n/reclaim.h"
#include "o2n/stall.h"
#include "o2n/upscale.h"

#define PROFILE(fmt, ...) O2N_INFO("%s: " fmt, O2N_GAME_INFO_NAME, ##__VA_ARGS__)

#define CA_MAX 8192u

/* --- services -------------------------------------------------------------- */

void boot_apply_network(void)
{
    /* The game's socket client gives bsd this memory (ipc_net.c): twice
       page_up(0x8000 + 0x10000 + 0x2400 + 0xA500) bytes. */
    static uint8_t sockets[0x4A000] __attribute__((aligned(0x1000)));
    Handle tmem = 0;
    const Result rc = svcCreateTransferMemory(&tmem, sockets, sizeof(sockets), Perm_None);
    if (R_SUCCEEDED(rc)) {
        o2n_ipc_set_bsd_tmem(tmem, sizeof(sockets));
    } else {
        O2N_ERR("socket client: transfer memory 0x%lx bytes: 0x%x; the client is not registered",
                LU(sizeof(sockets)), rc);
    }
    /* The home server's certificate for Cloud Islands, DER. ipc keeps it. */
    size_t n = 0;
    const uint8_t *ca = boot_read_file(O2N_CLOUD_CA_PATH, &n, CA_MAX);
    if (ca) {
        n = n < CA_MAX ? n : CA_MAX;
        o2n_ipc_set_cloud_ca(ca, n);
        O2N_INFO("Cloud Islands: %s, %lu bytes: the game trusts it in place of the console's "
                 "built-in certificates",
                 O2N_CLOUD_CA_PATH, LU(n));
    } else {
        O2N_INFO("Cloud Islands: no %s: the game keeps the console's certificates",
                 O2N_CLOUD_CA_PATH);
    }
}

/* The console's language, e.g. "ko" or "zh-Hans"; "": not known. */
static const char *console_language(void)
{
    static char code[9];
    u64 packed = 0;
    Result rc = setInitialize();
    if (R_SUCCEEDED(rc)) {
        rc = setGetSystemLanguage(&packed);
        setExit();
    }
    if (R_FAILED(rc)) {
        O2N_INFO("system_language: the console's language is unknown (0x%x); the console's "
                 "answer to the game stands",
                 rc);
        return "";
    }
    memcpy(code, &packed, 8);
    for (const char *c = code; *c; c++) {
        const char low = (char)(*c | 0x20);
        if (!(low >= 'a' && low <= 'z') && !(*c >= '0' && *c <= '9') && *c != '-') {
            return "";
        }
    }
    return code;
}

/* The title's local communication IDs, as ns has them in its cache, which ldn
   goes by, or in the installed title. */
static LdnControl title_ids(NsApplicationControlSource from, u64 title, uint64_t want,
                            NsApplicationControlData *data, Result *rc, u64 *bytes)
{
    *bytes = 0;
    *rc = nsGetApplicationControlData(from, title, data, sizeof(*data), bytes);
    return ldn_control(R_SUCCEEDED(*rc), *bytes, sizeof(NacpStruct),
                       data->nacp.local_communication_id, want);
}

/* The ID for local wireless in place of the game's default one: ldn refuses
   one that its cache does not list. The game's own if listed, or else the
   title's (ldn_pick); 0: none. */
static uint64_t wireless_id(uint64_t want)
{
    static const char *const k_state[] = {"unread", "match", "mismatch"};
    u64 title = 0;
    if (!want || R_FAILED(svcGetInfo(&title, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0))) {
        return 0;
    }
    NsApplicationControlData *data = malloc(sizeof(*data));
    if (!data) {
        return 0;
    }
    Result rc = nsInitialize();
    if (R_FAILED(rc)) {
        O2N_ERR("local wireless: ns not open (0x%x): control data not checked", rc);
        free(data);
        return 0;
    }
    Result rc_cache, rc_title;
    u64 n_cache, n_title;
    const LdnControl cache =
        title_ids(NsApplicationControlSource_CacheOnly, title, want, data, &rc_cache, &n_cache);
    const uint64_t id = ldn_pick(cache, data->nacp.local_communication_id, want);
    const LdnControl installed =
        title_ids(NsApplicationControlSource_StorageOnly, title, want, data, &rc_title, &n_title);
    nsExit();
    free(data);
    O2N_INFO("local wireless: cache %s (0x%x, %lu bytes), installed %s (0x%x, %lu bytes)",
             k_state[cache], rc_cache, LU(n_cache), k_state[installed], rc_title, LU(n_title));
    if (id && id != want) {
        O2N_INFO("local wireless: the title lists 0x%016lx, not the game's 0x%016lx: its own is "
                 "used, as on every console with this title",
                 LU(id), LU(want));
    }
    if (ldn_repair(cache, installed) == LDN_REFRESH) {
        O2N_ERR("local wireless: stale cache. Review the icon cache in Settings and restart "
                "after clearing.");
    }
    return id;
}

/* Scratch memory for album pictures, on the game thread that saves one. The
   arena's free end goes back to the system after it. */
static void scratch_free(void *p)
{
    o2n_gpu_arena_free(p);
    o2n_gpu_arena_trim();
}

static uint64_t uptime_ms(void)
{
    return armTicksToNs(armGetSystemTick()) / 1000000;
}

/* The game went to the background, from where it may be closed: the frames
   since the last summary are summed up now. That runs on the graphics service
   thread, if it is free. */
#define FOCUS_BACKGROUND 3

static void focus_changed(int focus)
{
    uint32_t op;
    if (focus != FOCUS_BACKGROUND || !o2n_gfx_service_handle() || o2n_gfx_busy(&op)) {
        return;
    }
    const uint32_t rc = o2n_nvn_left_foreground(20000);
    if (rc) {
        O2N_INFO("frame pacing: no summary of the last frames (0x%x)", rc);
    }
}

/* An event for the game in a reply of ours: its readable end, which the game
   closes, or 0. Without its writable end it stays as it is. */
static uint32_t still_event(bool signaled)
{
    Handle set = 0, wait = 0;
    if (R_FAILED(svcCreateEvent(&set, &wait))) {
        return 0;
    }
    if (signaled) {
        svcSignalEvent(set);
    }
    svcCloseHandle(set);
    return wait;
}

void boot_apply_ipc(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    o2n_ipc_reset();
    o2n_ro_setup(&(O2nRoPlan){
        .opt = &g_boot.opt,
        .patches = {g_boot.nro_patches, g_boot.nro_patch_n},
        .text = boot_text,
        .game_log = {gi->game_log, gi->game_log_count},
        .probes = {g_boot.probes, g_boot.probe_n},
    });
    o2n_ipc_set_language(gi->language);
    o2n_ipc_set_system_language(g_boot.cfg->system_language ? console_language() : NULL);
    o2n_ipc_set_vibration_gain(gi->vibration_gain ? gi->vibration_gain : 100);
    o2n_ipc_set_local_comm_id(wireless_id(gi->local_comm_id));
    o2n_ipc_set_readable(o2n_gate_readable);
    o2n_ipc_set_writable(o2n_gate_writable);
    o2n_ipc_set_scratch(o2n_gpu_arena_alloc, scratch_free);
    o2n_ipc_set_commit(o2n_gate_commit);
    o2n_ipc_set_clock(uptime_ms);
    o2n_ipc_set_focus_hook(focus_changed);
    o2n_ipc_set_event_maker(still_event);
    if (gi->language[0]) {
        PROFILE("the game is told its language is %s (language)", gi->language);
    }
}

/* --- the profile: what the game shows, and when ---------------------------- */

/* The rate frames can be shown at under the fps limit. With a present gate or
   frame steps a frame stays for whole refreshes, so it can be above the limit
   (20 with at most 2 refreshes: 30). */
static uint32_t shown_fps(uint32_t limit)
{
    const O2nGameInfo *gi = g_boot.gi;
    if (gi->present_gate.on) {
        return 60 / o2n_pgate_k_min(limit, gi->present_gate.kmax);
    }
    if (gi->frame_steps.on) {
        return 60 / o2n_pgate_k_min(limit, gi->frame_steps.kmax);
    }
    return limit;
}

static void apply_scene(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    const O2nScene sc = o2n_scene(gi, g_boot.cfg);
    const bool dynamic = sc.dynamic;
    if (gi->scene_gpu_time.on) {
        const O2nSceneGpuHold hold = {gi->scene_gpu_over, gi->scene_gpu_under, gi->scene_gpu_hold,
                                      gi->scene_gpu_over_n, gi->scene_gpu_under_n};
        o2n_nvn_scene_gpu_time_setup(dynamic ? shown_fps(sc.fps) : 0, sc.aim, &hold);
        PROFILE("scene GPU time at %s+0x%x (x%u): %s; hold: %s", gi->scene_gpu_time.place.module,
                gi->scene_gpu_time.place.offset, gi->scene_gpu_time.reg,
                dynamic ? "the game's resolution controller gets the GPU time of the shown frames"
                        : "left to the game (dynamic resolution is off)",
                hold.over_n ? "after the frames the controller acts on" : "none");
    }
    if (!sc.live) {
        return;
    }
    /* The runtime's own controller: it starts at the render size, and the GPU
       time moves it. */
    const O2nLiveRange range = {sc.scene.w, sc.scene.h, sc.floor.w, sc.floor.h,
                                gi->scene_step.w, gi->scene_step.h, dynamic};
    o2n_nvn_live_setup(&range);
    if (!dynamic) {
        PROFILE("live scene size: %ux%u, fixed (dynamic resolution is off)", sc.scene.w, sc.scene.h);
        return;
    }
    if (!gi->scene_gpu_time.on) {
        o2n_nvn_scene_gpu_time_setup(shown_fps(sc.fps), sc.aim, NULL);
    }
    PROFILE("live scene size: from %ux%u down to %ux%u in %ux%u steps, by the "
            "runtime from the GPU time of the shown frames (aiming for %u fps, %u%% of "
            "each frame)",
            sc.scene.w, sc.scene.h, sc.floor.w, sc.floor.h, gi->scene_step.w, gi->scene_step.h,
            sc.fps, sc.aim);
}

static void apply_frame_rate(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    const uint32_t limit = g_boot.cfg->fps_limit;
    if (gi->present_gate.on) {
        const uint32_t most = o2n_pgate_k_max(gi->present_gate.kmax);
        o2n_nvn_pgate_setup(limit, gi->present_gate.kmax, gi->present_gate_keep,
                            gi->present_gate_keep_n);
        PROFILE("present gate at %s+0x%x (w%u): the runtime picks the frames shown, 1 in "
                "%u to 1 in %u (fps_limit %u)",
                gi->present_gate.place.module, gi->present_gate.place.offset, gi->present_gate.reg,
                o2n_pgate_k_min(limit, most), most, limit);
        if (gi->present_gate_keep_n) {
            PROFILE("frames not shown run only copies, synchronisation, state and the %u "
                    "compute shader(s) of present_gate_keep",
                    gi->present_gate_keep_n);
        }
    }
    if (gi->frame_steps.on) {
        const uint32_t most = o2n_pgate_k_max(gi->frame_steps.kmax);
        const uint32_t least = o2n_pgate_k_min(limit, most);
        o2n_nvn_frame_steps_setup(limit, gi->frame_steps.kmax);
        PROFILE("frame steps at %s+0x%x (x%u): the runtime gives each such frame its steps "
                "of the game, %u to %u, and holds it for %u refresh(es) (fps_limit %u)",
                gi->frame_steps.place.module, gi->frame_steps.place.offset, gi->frame_steps.reg, least,
                most,
                least, limit);
    }
}

/* --- the profile: queues and commands --------------------------------------- */

static void apply_commands(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    const uint32_t ask = gi->nvn_command_ask;
    g_o2n_nvn_cmd_remember = ask == O2N_NVN_ASK_REMEMBER;
    if (g_o2n_nvn_cmd_remember) {
        PROFILE("when the game sets up a command buffer again, its first ask for command "
                "memory is for what the last round wrote, up to %u KiB (nvn_command_ask "
                "remember)",
                O2N_NVN_REMEMBER_MAX >> 10);
    }
    if (gi->swapchain_images) {
        o2n_nvn_set_swapchain_images(gi->swapchain_images);
        PROFILE("gpu_swapchain_images: %u (screen images, whatever number of textures "
                "the game's window has)",
                gi->swapchain_images);
    }
    o2n_nvn_set_present_pacing(gi->present_pacing);
    if (gi->present_pacing) {
        PROFILE("after each present the presenting thread sleeps while the present's wait "
                "for a swapchain image allows it, so the next frame begins later "
                "(present_pacing on)");
    }
    if (gi->nvn_command_min && gi->nvn_command_min != O2N_NVN_CMD_MIN_DEFAULT) {
        o2n_nvn_set_command_min(gi->nvn_command_min);
        g_o2n_nvn_cmd_min = gi->nvn_command_min;
        PROFILE("the device's least command memory is %u bytes, and the runtime asks the "
                "game's command memory callback for at least that (nvn_command_min; the "
                "Switch 2 driver's is %u)",
                gi->nvn_command_min, O2N_NVN_CMD_MIN_DEFAULT);
    }
    g_o2n_nvn_cmd_spill_alt = ask == O2N_NVN_ASK_ALTERNATE;
    g_o2n_nvn_cmd_spill = ask == O2N_NVN_ASK_SPILL || g_o2n_nvn_cmd_spill_alt;
    if (g_o2n_nvn_cmd_spill) {
        o2n_gpu_arena_spill_hooks();
        PROFILE("a command buffer the game finalized and set up again goes on in the "
                "runtime's own memory when its command or control memory runs out, instead of "
                "the game's memory callback%s (nvn_command_ask %s)",
                g_o2n_nvn_cmd_spill_alt ? ", in turns" : "",
                g_o2n_nvn_cmd_spill_alt ? "alternate" : "spill");
    }
}

static void apply_queues(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    o2n_nvn_set_async_submit(!gi->async_submit_off);
    if (gi->async_submit_off) {
        PROFILE("each submit, queue fence, queue wait and present waits for the service "
                "thread (gpu_async_submit off)");
    }
    o2n_nvn_set_render_cond(gi->render_cond);
    if (gi->render_cond != O2N_RENDER_COND_ON) {
        const bool off = gi->render_cond == O2N_RENDER_COND_OFF;
        PROFILE("the game's conditional rendering %s (gpu_render_condition %s)",
                off ? "is off: everything is drawn" : "is on and off in turns (alternate)",
                off ? "off" : "alternate");
    }
    o2n_nvn_set_ahead(gi->sync_ahead, gi->frame_ahead);
    if (gi->sync_ahead != O2N_SYNC_AHEAD_OFF) {
        const bool on = gi->sync_ahead == O2N_SYNC_AHEAD_ON;
        PROFILE("sync waits of frames that are not shown are answered before the GPU "
                "is done%s (gpu_sync_ahead %s)",
                on ? "" : ", in turns (alternate)", on ? "on" : "alternate");
    }
    if (gi->frame_ahead != O2N_FRAME_AHEAD_OFF) {
        const bool on = gi->frame_ahead == O2N_FRAME_AHEAD_ON;
        PROFILE("the game's frame fence wait is answered once the GPU has its frame and "
                "passed the one before%s (gpu_frame_ahead %s)",
                on ? "" : ", in turns (alternate)", on ? "on" : "alternate");
    }
    o2n_nvn_set_clear_skip(gi->clear_skip);
    if (gi->clear_skip != O2N_CLEAR_SKIP_ON) {
        const bool off = gi->clear_skip == O2N_CLEAR_SKIP_OFF;
        PROFILE("repeated clears are %s (gpu_clear_skip %s)",
                off ? "sent" : "left out in turns (alternate)", off ? "off" : "alternate");
    }
    if (gi->present_wait) {
        o2n_nvn_set_present_wait(true);
        PROFILE("gpu_present_wait game: a present without a free swapchain image waits "
                "while later work runs; the game waits for its window texture instead");
    }
    if (gi->barrier_l2 != O2N_BARRIER_L2_OFF) {
        const bool on = gi->barrier_l2 == O2N_BARRIER_L2_ON;
        PROFILE("game barriers that invalidate texture or shader caches also flush the "
                "GPU's L2 cache%s (gpu_barrier_l2 %s)",
                on ? "" : ", in turns (alternate)", on ? "on" : "alternate");
    }
    o2n_nvn_set_barrier_l2(gi->barrier_l2);
}

/* --- the profile: memory ---------------------------------------------------- */

static void apply_memory(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    const char *cached = gi->cached_pools == O2N_CACHED_POOLS_CACHED ? "cached" : "uncached";
    o2n_nvn_set_cached_pools(gi->cached_pools);
    PROFILE("the game's CPU-cached memory pools are %s for the CPU in their GPU memory "
            "blocks (gpu_cached_pools %s)",
            cached, cached);
    o2n_nvn_set_uncached_pools(gi->uncached_pools);
    if (gi->uncached_pools == O2N_CACHED_POOLS_CACHED) {
        PROFILE("the game's GPU-uncached memory pools are mapped through the GPU's L2 "
                "cache (gpu_uncached_pools cached)");
    }
    o2n_nvn_set_map_headroom(gi->map_headroom_mib);
    if (gi->map_headroom_mib != 128) {
        O2N_INFO("memory: %u MiB kept free for the game when lazy memory is mapped for the GPU "
                 "(gpu_map_headroom_mib)",
                 gi->map_headroom_mib);
    }
    o2n_nvn_set_map_quick(gi->map_quick);
    if (gi->map_quick) {
        O2N_INFO("memory: a small GPU map that fits above 4 MiB free is made at once instead of "
                 "waiting for the headroom (gpu_map_quick)");
    }
    o2n_nvn_set_shader_prefetch(gi->shader_prefetch_mib);
    if (gi->shader_prefetch_mib) {
        O2N_INFO("NVN: the shader prefetch keeps up to %u MiB read ahead (shader_prefetch_mib)",
                 gi->shader_prefetch_mib);
    }
    o2n_commit_set_oom_wake(gi->memory_wait_wake);
    if (gi->memory_wait_wake) {
        O2N_INFO("memory: a thread waiting for memory after a failed map is woken when memory "
                 "is given back and wakes the supervisor for its pass (memory_wait_wake)");
    }
    o2n_reclaim_set_urgent_below(gi->reclaim_urgent_below_mib);
    if (gi->reclaim_urgent_below_mib) {
        O2N_INFO("memory reclaim: under %u MiB free a pass no thread waits for runs in the "
                 "urgent form (reclaim_urgent_below_mib)",
                 gi->reclaim_urgent_below_mib);
    }
}

/* --- the profile: shaders and textures --------------------------------------- */

static bool option_active(uint32_t number)
{
    return !number || o2n_option_on(g_boot.gi, g_boot.cfg, number - 1);
}

static void apply_shaders(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    uint64_t from[O2N_SHADER_SWAP_MAX], to[O2N_SHADER_SWAP_MAX];
    uint32_t n = 0;
    for (uint32_t k = 0; k < gi->shader_swap_count; k++) {
        const O2nShaderRule *s = &gi->shader_swap[k];
        const bool on = option_active(s->option);
        PROFILE("shader %016lx %s %016lx%s%s%s", LU(s->key),
                on ? "is loaded as" : "stays; not swapped for", LU(s->instead),
                s->option ? " (option " : "", s->option ? gi->option[s->option - 1].name : "",
                s->option ? ")" : "");
        if (on) {
            from[n] = s->key;
            to[n++] = s->instead;
        }
    }
    o2n_nvn_set_shader_swaps(from, to, n);
    if (gi->shader_depth_off_count) {
        uint64_t keys[O2N_SHADER_DEPTH_OFF_MAX];
        n = 0;
        for (uint32_t k = 0; k < gi->shader_depth_off_count; k++) {
            if (option_active(gi->shader_depth_off[k].option)) {
                keys[n++] = gi->shader_depth_off[k].key;
            }
        }
        PROFILE("%u of %u pixel shaders (shader_depth_off) are loaded without their "
                "depth output",
                n, gi->shader_depth_off_count);
        o2n_nvn_set_shader_depth_off(keys, n);
    }
    o2n_nvn_set_dither(gi->dither);
    if (gi->dither == O2N_DITHER_FLAT) {
        PROFILE("ordered-dither tables in shader constants are flattened: screen-door "
                "fades switch at half opacity (gpu_ordered_dither flat)");
    }
}

static void apply_textures(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    /* The plain gpu_max_anisotropy line, or a lower one whose option is on. */
    uint32_t aniso = gi->max_aniso;
    const char *option = NULL;
    for (uint32_t k = 0; k < gi->option_count; k++) {
        const uint32_t v = gi->max_aniso_opt[k];
        if (v && (!aniso || v < aniso) && option_active(k + 1)) {
            aniso = v;
            option = gi->option[k].name;
        }
    }
    o2n_nvn_set_max_anisotropy(aniso);
    if (aniso) {
        PROFILE("samplers get at most %ux anisotropic filtering (gpu_max_anisotropy%s%s)", aniso,
                option ? ", option " : "", option ? option : "");
    }
    const uint32_t size = g_boot.cfg->texture_size;
    o2n_nvn_set_texture_size(size);
    if (size) {
        O2N_INFO("settings: textures with mip levels are drawn at most %u pixels on a side "
                 "(texture_size); the memory of their larger levels is given back",
                 size);
    }
}

/* --- the profile: aids to find a fault --------------------------------------- */

static void apply_probes(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    o2n_stall_set_dumps(gi->stall_dump, gi->stall_dump_count);
    o2n_stall_set_samples(gi->stall_sample_s[0], gi->stall_sample_s[1]);
    if (gi->stall_sample_s[0]) {
        PROFILE("stall samples %u s and %u s after the first frame (stall_samples)",
                gi->stall_sample_s[0], gi->stall_sample_s[1]);
    }
    o2n_game_log_set_peeks(gi->stall_dump, gi->stall_dump_count);
    o2n_probe_set(g_boot.probes, g_boot.probe_n, gi->probe_if, gi->probe_if_count);
    o2n_probe_set_values(gi->probe_values, gi->probe_values_count);
    o2n_probe_set_job(O2N_PROBE_GATE, g_boot.gate_slot, gi->present_gate.reg);
    o2n_probe_set_job(O2N_PROBE_LOAD, g_boot.load_slot, gi->scene_gpu_time.reg);
    o2n_probe_set_job(O2N_PROBE_STEPS, g_boot.steps_slot, gi->frame_steps.reg);
}

static void apply_gpu_aids(void)
{
    static const char *const k_serialize[] = {
        "after each list",
        "before calls other than queue work",
        "for the other queues before each list",
        "for the other busy queues before each list; an idle "
        "queue gets a fence but no wait",
        "for the queue's own earlier work before each list",
    };
    const O2nGameInfo *gi = g_boot.gi;
    o2n_nvn_set_discard_pool(gi->nvn_discard_pool);
    if (gi->nvn_discard_pool) {
        PROFILE("NVN pool %u discards textures that are not render targets (a diagnostic: "
                "they are not drawn; nvn_discard_pool)",
                gi->nvn_discard_pool);
    }
    o2n_nvn_set_timestamps(gi->timestamps);
    if (gi->timestamps == O2N_TS_RAW) {
        PROFILE("GPU counter report timestamps stay in Switch 1 ticks, 614.4 a "
                "microsecond (gpu_timestamps raw)");
    }
    if (gi->bisect_n) {
        o2n_nvn_set_bisect(gi->bisect, gi->bisect_n, gi->bisect_ms ? gi->bisect_ms : 2000);
    }
    if (gi->readback) {
        o2n_nvn_set_readback(true);
        PROFILE("gpu_readback: pass readback and periodic diagnostic frames (with "
                "diagnostics)");
    }
    /* Still read, so that a profile which has them starts. */
    if (gi->bind_cache || gi->tiled_cache || gi->passthrough_test || gi->zalias_probe) {
        PROFILE("gpu_bind_cache, gpu_tiled_cache, gpu_passthrough_test and zalias_probe no "
                "longer do anything");
    }
    if (gi->marks) {
        o2n_nvn_set_marks(true);
        PROFILE("gpu_marks: a GPU timestamp before each draw and dispatch");
    }
    if (gi->serialize) {
        const uint32_t last = O2N_ARRAY_SIZE(k_serialize);
        o2n_nvn_set_serialize(gi->serialize);
        PROFILE("gpu_serialize: the graphics service thread waits for the GPU %s",
                k_serialize[(gi->serialize < last ? gi->serialize : last) - 1]);
    }
    if (gi->target_barrier) {
        o2n_nvn_set_target_barrier(gi->target_barrier);
        PROFILE("gpu_target_barrier: %s",
                gi->target_barrier == O2N_TARGET_BARRIER_ALTERNATE
                    ? "alternate (the barrier at a change of render targets the game put none "
                      "before goes on and off at every frame pacing summary)"
                    : "off (no barrier at a change of render targets the game put none before)");
    }
    if (gi->zcull) {
        o2n_nvn_set_zcull(gi->zcull);
        PROFILE("gpu_zcull: %s", gi->zcull == 1 ? "only the game's first queue has zcull"
                                                : "no game queue has zcull");
    }
    if (gi->l2_wait) {
        o2n_nvn_set_l2_wait(gi->l2_wait);
        PROFILE("gpu_l2_wait: SetReference before L2 cache flushes in lists%s",
                gi->l2_wait & 2 ? " and at list ends" : "");
    }
    if (gi->list_split_off) {
        o2n_nvn_set_list_split(false);
        PROFILE("gpu_list_split off: each game submit goes to the GPU as one list");
    }
    if (gi->dry_fence_off) {
        o2n_nvn_set_dry_fence(false);
        PROFILE("gpu_dry_fence off: early lists go sooner on progress reports only");
    }
    if (gi->replay_rare_off) {
        o2n_nvn_set_replay_rare(false);
        PROFILE("gpu_replay_rare off: every record runs the rare checks");
    }
    if (gi->kick_split_on) {
        o2n_nvn_set_kick_split(true);
        PROFILE("gpu_kick_split on: the GPU driver gets command entries in parts of 512 "
                "(can hang a game)");
    }
    if (gi->skip_n) {
        o2n_nvn_set_skip(gi->skip, gi->skip_n);
        PROFILE("gpu_skip: the work of %u shader(s) is left out", gi->skip_n);
    }
}

void boot_apply_profile(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    apply_probes();
    apply_scene();
    apply_frame_rate();
    if (g_boot.cfg->gpu_pool_premap) {
        o2n_nvn_set_premap(true);
        O2N_INFO("NVN: gpu_pool_premap on");
    }
    if (g_boot.cfg->frame_gen) {
        O2N_INFO("frame_gen on");
        o2n_nvn_set_frame_gen(true);
    }
    const bool spin = gi->lock_spin == O2N_LOCK_SPIN_ON;
    g_o2n_lock_spin.mode = gi->lock_spin;
    g_o2n_lock_spin.on = spin;
    if (gi->lock_spin != O2N_LOCK_SPIN_OFF) {
        PROFILE("before the kernel's wait for a game lock, the call gate checks the lock "
                "for %u us in case its owner frees it%s (lock_spin %s)",
                O2N_LOCK_SPIN_NS / 1000u, spin ? "" : ", in turns (alternate)",
                spin ? "on" : "alternate");
    }
    apply_commands();
    apply_queues();
    apply_memory();
    apply_shaders();
    apply_textures();
    apply_gpu_aids();
}

/* --- the gate ---------------------------------------------------------------- */

static void place(O2nGateModule *at, const char *name, uint64_t start, uint64_t size)
{
    o2n_strlcpy(at->name, name, sizeof(at->name));
    at->start = start;
    at->end = start + size;
}

void boot_apply_gate(void)
{
    O2nGateConfig *g = &g_o2n_gate;
    const O2nConfig *cfg = g_boot.cfg;
    const O2nNpdm *np = &g_boot.npdm;
    const O2nArenaLayout *lay = &g_boot.lay;
    const uint64_t patch = g_boot.dst + lay->patch_offset, heap = o2n_heap_at(0);
    const uint64_t reserve = O2N_LAUNCHER_HEAP + g_boot.extra;
    memcpy(g->svc_allowed, np->syscalls, sizeof(np->syscalls));
    g->scale_ticks = np->switch2;
    g->main_core = np->main_core % 3;
    g->main_prio = np->main_priority;
    if (cfg->fourth_core) {
        /* A title packed without the core in its NPDM keeps to 0 to 2. */
        u64 cores = 0;
        svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
        g->service3 = (cores >> 3) & 1;
        g->core3 = g->service3 && cfg->fourth_core == 1;
        O2N_INFO("fourth_core %s: %s", cfg->fourth_core == 1 ? "on" : "service",
                 !g->service3 ? "nothing moves: this title's NPDM allows cores 0 to 2 only (pack "
                                "the game again)"
                 : g->core3 ? "the graphics service thread and the threads the game pins to its "
                              "core 3 run on the console's core 3, beside the system's services"
                            : "the graphics service thread runs on the console's core 3, beside "
                              "the system's services");
    }
    for (uint32_t m = 0; m < lay->count && g->module_count < O2N_GATE_MAX_MODULES; m++) {
        place(&g->modules[g->module_count++], lay->mod[m].name, g_boot.dst + lay->mod[m].offset,
              lay->mod[m].size);
    }
    g->modules_start = g_boot.dst;
    g->modules_end = patch;
    g->hidden[0] = g_o2n_self;
    place(&g->hidden[1], "patch", patch, lay->patch_size);
    place(&g->hidden[2], "o2n-heap", heap, reserve);
    g->hidden_count = 3;
    g->cave_start = g_boot.cave;
    g->cave_end = g_boot.cave ? g_boot.cave + g_boot.cave_bytes : 0;
    g->heap_base = heap;
    g->heap_reserve = reserve;
    g->own_bytes = g_boot.record ? O2N_VIDEO_CAPTURE_BYTES : 0;
    g->svc_trace = cfg->svc_trace;
    g->ipc_trace = cfg->ipc_trace;
    g->retry_stop = cfg->retry_stop;
    O2N_INFO("game stack at 0x%lx, game heap starts 0x%lx into the heap", LU(g_boot.stack_dst),
             LU(reserve));
}

/* --- the display ------------------------------------------------------------- */

void boot_apply_display(void)
{
    const O2nConfig *cfg = g_boot.cfg;
    const O2nGameInfo *gi = g_boot.gi;
    O2nGfxRuntime *gfx = &g_o2n_gfx;
    gfx->overlay = cfg->overlay;
    gfx->loading_screen = cfg->loading_screen;
    gfx->fps_limit = cfg->fps_limit;
    gfx->docked_output = cfg->docked_output;
    const O2nSmoothing smoothing = o2n_smoothing(gi, cfg);
    gfx->upscale = smoothing.picture;
    if (gfx->upscale) {
        O2N_INFO("present: %s for pictures smaller than the screen (the runtime's upscaler; "
                 "the 2D engine's stretch if its self-check fails)",
                 o2n_up_label(gfx->upscale));
    }
    gfx->scene_upscale = smoothing.scene;
    if (gfx->scene_upscale) {
        O2N_INFO("present: %s in place of the game's stretch of its scene to the picture "
                 "(the game's own stretch if the upscaler's self-check fails)",
                 o2n_up_label(gfx->scene_upscale));
    } else if (gi->scene_upscale && !gi->upscale_group[0]) {
        O2N_ERR("game.ini: scene_upscale without an upscale group: it does nothing");
    }
    o2n_gfx_set_caller_priority(gi->caller_prio_own != 0);
    if (gi->caller_prio_own) {
        PROFILE("a game thread that waited for the graphics service gets the priority the "
                "game gave it back (caller_priority own)");
    }
    gfx->scene_fxaa = smoothing.fxaa;
    if (gfx->scene_fxaa) {
        const uint32_t option = gi->scene_fxaa_opt;
        O2N_INFO("present: the runtime's FXAA on the scene before its upscale, in the DLSS "
                 "stand-in or in place of the game's stretch (scene_fxaa%s%s; none if the FXAA "
                 "check fails)",
                 option ? ", option " : "", option ? gi->option[option - 1].name : "");
    }
    gfx->diagnostics = cfg->diagnostics;
    gfx->draw_timing = cfg->draw_timing;
    gfx->draw_dump_sticks = cfg->draw_dump_sticks;
    gfx->record_buf = g_boot.record;
    gfx->frame_timestamps =
        cfg->gpu_timing == 1 || (!cfg->gpu_timing && (cfg->diagnostics || cfg->draw_timing ||
                                                      o2n_log_get_level() >= O2N_LOG_INFO));
    O2N_INFO("frame pacing: GPU timestamps %s (gpu_timing %s)",
             gfx->frame_timestamps ? "on" : "off",
             cfg->gpu_timing == 1   ? "on"
             : cfg->gpu_timing == 2 ? "off"
                                    : "auto");
}

/* --- clocks ------------------------------------------------------------------ */

/* apm's configurations for handheld mode (switchbrew, PTM services). The
   Switch 1 SDK lets a game ask for the first one at most: CPU 1020, GPU 460.8
   and memory 1331.2 MHz, where the system's default has the GPU at 307.2. The
   second one, with memory at 1600 MHz, is on the system's list only. Docked
   mode is left alone, and a clock tool still overrides all of it. */
#define CLOCKS_RETAIL_MAX 0x92220008u
#define CLOCKS_MEMORY_1600 0x92220007u

/* 0: not readable */
static bool handheld_now(u32 *conf)
{
    *conf = 0;
    return R_SUCCEEDED(apmGetPerformanceConfiguration(ApmPerformanceMode_Normal, conf));
}

/* Asks for memory at 1600 MHz; false: it is not what apm then reads back. */
static bool ask_memory_1600(void)
{
    const u32 want = CLOCKS_MEMORY_1600;
    const Result rc = apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, want);
    if (R_FAILED(rc)) {
        O2N_ERR("clocks: apm refused handheld configuration 0x%x (0x%x); asking for the "
                "retail maximum instead",
                want, rc);
        return false;
    }
    u32 now;
    const bool read = handheld_now(&now);
    if (!read || now != want) {
        O2N_ERR("clocks: apm took handheld configuration 0x%x but reads 0x%x%s; asking "
                "for the retail maximum instead",
                want, now, read ? "" : " (unread)");
        return false;
    }
    return true;
}

void boot_handheld_clocks(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    if (gi->bad_line[O2N_BAD_CLOCKS]) {
        O2N_ERR("%s line %u: handheld_clocks must be retail, memory_1600 or system; retail is "
                "used",
                O2N_GAME_INFO_NAME, gi->bad_line[O2N_BAD_CLOCKS]);
    }
    /* Left open, in case the configuration ends with the session. */
    Result rc = apmInitialize();
    if (R_FAILED(rc)) {
        O2N_ERR("clocks: apm failed (0x%x); handheld mode keeps the system's clocks", rc);
        return;
    }
    u32 was, now;
    const char *unread = handheld_now(&was) ? "" : " (unread)";
    if (gi->handheld_clocks == O2N_CLOCKS_SYSTEM) {
        O2N_INFO("clocks: handheld_clocks = system: no request; handheld configuration 0x%x%s",
                 was, unread);
        return;
    }
    const bool fast = gi->handheld_clocks == O2N_CLOCKS_MEMORY_1600 && ask_memory_1600();
    if (!fast) {
        const u32 want = CLOCKS_RETAIL_MAX;
        rc = apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, want);
        if (R_FAILED(rc)) {
            O2N_ERR("clocks: apm refused handheld configuration 0x%x (0x%x); handheld mode keeps "
                    "the system's (0x%x)",
                    want, rc, was);
            return;
        }
    }
    handheld_now(&now);
    O2N_INFO("clocks: handheld configuration 0x%x%s -> 0x%x (%s); docked mode keeps the "
             "system's; a clock tool still overrides it",
             was, unread, now,
             fast ? "memory_1600: CPU 1020, GPU 460.8, memory 1600 MHz by the system's list "
                    "(unverified)"
                  : "the retail maximum: CPU 1020, GPU 460.8, memory 1331.2 MHz");
}
