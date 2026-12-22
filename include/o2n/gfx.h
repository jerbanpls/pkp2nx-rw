/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/hook.h"

#define O2N_GFX_SHOW_TIMEOUT_MS 5000u
#define O2N_GFX_OPEN_TIMEOUT_MS 5000u
#define O2N_SDK_ATTACH_EVENT \
    "_ZN2nn2os33AttachReadableHandleToSystemEventEPNS0_15SystemEventTypeEjbNS0_14EventClearModeE"
#define O2N_NVN_MAX_POOLS 8192
#define O2N_SKIP_MAX 64u
#define O2N_NV_OUT_OF_MEMORY 0x1000u
#define O2N_NVN_STUBS 1024
#define O2N_NVN_STUB_BYTES 8

enum {
    O2N_GFX_OP_NONE = 0,
    O2N_GFX_OP_SHOW,
    O2N_GFX_OP_OPEN_LAYER,
    O2N_GFX_OP_RUN
};

typedef uint32_t (*O2nGfxFn)(void *ctx);

typedef struct {
    bool ready;
    void *window;
    uint32_t frames;
    bool overlay;
    uint32_t fps_limit;
    uint32_t docked_output;
    uint32_t upscale;
    uint32_t scene_upscale;
    bool scene_fxaa;
    bool diagnostics;
    bool draw_timing;
    bool frame_timestamps;
    bool draw_dump_sticks;
    uint64_t record_buf;
    uint64_t limit_ticks;
    uint64_t pace_ticks, pace_presents;
    uint32_t pace_now_us, pace_backoffs;
    uint64_t acq_wait;
    uint32_t acq_seq;
    uint64_t present_cpu;
    uint64_t present_show_cpu;
    uint64_t present_tid;
    bool nvn_window;
} O2nGfxRuntime;

typedef struct {
    uint32_t over, under, hold;
    uint32_t over_n, under_n;
} O2nSceneGpuHold;

extern O2nGfxRuntime g_o2n_gfx;
extern const O2nHookDef g_o2n_gfx_hooks[];
extern const uint32_t g_o2n_gfx_hook_count;
extern const uint8_t o2n_nvn_missing_stubs[];

uint32_t o2n_gfx_call(uint32_t op, uint64_t arg0, uint64_t arg1, uint32_t timeout_ms);
uint32_t o2n_gfx_run(O2nGfxFn fn, void *ctx, uint32_t timeout_ms);
uint32_t o2n_gfx_vsync_handle(void *out);
void o2n_gfx_set_attach_event(uint64_t fn);
uint32_t o2n_gfx_peek(uint64_t arg[2], uint32_t *seq);
void o2n_gfx_serve_done(uint32_t result);
uint32_t o2n_gfx_bell(void);
bool o2n_gfx_wait_bell(uint32_t seen, uint64_t timeout_ns);
void o2n_gfx_kick(void);
bool o2n_gfx_image_wait(uint64_t ns);
bool o2n_gfx_service_start(void);
void *o2n_gfx_take_window(void);
uint32_t o2n_gfx_service_handle(void);
bool o2n_gfx_busy(uint32_t *op);
bool o2n_gfx_stuck(void);
int32_t o2n_gfx_boost(void);
void o2n_gfx_unboost(int32_t prio);
void o2n_gfx_set_caller_priority(bool own);

bool o2n_nvn_post_step(void);
bool o2n_nvn_serve_early(void);
bool o2n_nvn_post_busy(void);
bool o2n_nvn_presents_pending(void);
bool o2n_nvn_request_ready(void);
void o2n_nvn_ts_serve(void);

void *o2n_nvn_lookup(const char *name);
unsigned o2n_nvn_implemented(void);
void o2n_nvn_set_game_dir(const char *dir);
const char *o2n_nvn_game_dir(void);
void o2n_nvn_selftest(void);
void o2n_nvn_clocks_open(void);
bool o2n_nvn_movie_texture(const void *p, int *w, int *h, uint32_t *format);
uint32_t o2n_nvn_movie_write(const void *p, const void *rgba, int w, int h);
uint32_t o2n_nvn_movie_signal(void *sync);
void o2n_nvn_pkg_status(bool final, int (*copy)(void *dst, const void *src, size_t n));
void o2n_nvn_mem_status(bool final);
void o2n_nvn_pool_spans(void (*fn)(void *ctx, uint64_t addr, uint64_t size), void *ctx);
void o2n_nvn_gpu_spans(void (*fn)(void *ctx, uint64_t addr, uint64_t size), void *ctx);
bool o2n_nvn_gpu_held(uint64_t addr, uint64_t size, bool *pool);
void o2n_nvn_gpu_pools_on(bool on);
void o2n_nvn_pgate_setup(uint32_t fps_limit, uint32_t k_max, const uint64_t *keep, uint32_t n);
void o2n_nvn_present_gate(uint64_t *reg);
void o2n_nvn_frame_steps_setup(uint32_t fps_limit, uint32_t k_max);
void o2n_nvn_frame_steps(uint64_t *reg);
void o2n_nvn_set_swapchain_images(uint32_t n);
void o2n_nvn_set_present_pacing(bool on);
bool o2n_nvn_present_pacing(void);
void o2n_nvn_scene_gpu_time_setup(uint32_t fps_limit, uint32_t aim, const O2nSceneGpuHold *hold);
void o2n_nvn_scene_gpu_time(uint64_t *reg);
uint64_t o2n_nvn_live_addr(void);
void o2n_nvn_live_setup(uint32_t rw, uint32_t rh, uint32_t fw, uint32_t fh,
                        uint32_t sw, uint32_t sh, bool dynamic);
void o2n_nvn_set_discard_pool(uint32_t slot);
void o2n_nvn_set_premap(bool on);
void o2n_nvn_set_frame_gen(bool on);
void o2n_nvn_premap_stats(uint64_t *made, uint64_t *used, uint64_t *dropped);
void o2n_nvn_set_barrier_l2(uint32_t mode);
void o2n_nvn_set_bind_cache(uint32_t mode);
void o2n_nvn_set_gs_fold(uint32_t mode);
void o2n_nvn_set_async_submit(bool on);
void o2n_nvn_set_render_cond(uint32_t mode);
void o2n_nvn_set_sync_ahead(uint32_t mode);
void o2n_nvn_set_frame_ahead(uint32_t mode);
void o2n_nvn_set_clear_skip(uint32_t mode);
void o2n_nvn_set_tiled_cache(uint32_t mode);
void o2n_nvn_set_cached_pools(uint32_t mode);
void o2n_nvn_set_uncached_pools(uint32_t mode);
void o2n_nvn_set_map_headroom(uint32_t mib);
void o2n_nvn_set_map_quick(bool on);
void o2n_nvn_set_shader_prefetch(uint32_t mib);
void o2n_nvn_set_dither(uint32_t mode);
void o2n_nvn_set_timestamps(uint32_t mode);
void o2n_nvn_set_shader_swaps(const uint64_t *from, const uint64_t *to, uint32_t n);
void o2n_nvn_set_shader_depth_off(const uint64_t *keys, uint32_t n);
void o2n_nvn_set_bisect(const uint64_t *keys, uint32_t n, uint32_t phase_ms);
void o2n_nvn_fault_report_wait(uint32_t ms);
void o2n_nvn_set_skip(const uint64_t *keys, uint32_t n);
void o2n_nvn_set_marks(bool on);
void o2n_nvn_set_readback(bool on);
void o2n_nvn_set_passthrough_test(bool on);
void o2n_nvn_set_present_wait(bool game);
void o2n_nvn_set_serialize(uint32_t mode);
void o2n_nvn_set_zcull(uint32_t mode);
void o2n_nvn_set_target_barrier(uint32_t mode);
void o2n_nvn_set_l2_wait(uint32_t mode);
void o2n_nvn_set_list_split(bool on);
void o2n_nvn_set_kick_split(bool on);
void o2n_nvn_set_dry_fence(bool on);
void o2n_nvn_set_replay_rare(bool on);
uint32_t o2n_nvn_gpu_stall_ticks(void);
void o2n_nvn_gpu_brief(char *out, size_t n);
void o2n_nvn_hang_report(void);
void o2n_nvn_stall_probe(void);
void o2n_nvn_channel_brief(char *out, size_t n);
void o2n_nvn_set_texture_size(uint32_t size);
void o2n_nvn_set_max_anisotropy(uint32_t max);
uint32_t o2n_nvn_health(void *ctx);
uint32_t o2n_nvn_window_flush(void *ctx);
size_t o2n_nvn_lows_text(char *out, size_t outsz);
void o2n_nvn_idle(void);

uint32_t o2n_nv_status(uint32_t sizes[4], uint32_t *nv_error);
void o2n_nv_status_text(char *buf, size_t cap);
bool o2n_nv_out_of_memory(const char *what);

void o2n_hook_missing_entry(void);
