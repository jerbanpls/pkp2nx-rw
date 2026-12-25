/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The runtime's graphics side as the rest of the runtime sees it. One thread,
   the service thread, owns the screen; game threads hand it one operation at a
   time through a mailbox and wait for the answer. The NVN layer's settings,
   reports and hooks into the game are declared here too. */

#pragma once

/* C library types */
#include <stdbool.h>
#include <stddef.h> /* size_t */
#include <stdint.h>

#include "o2n/hook.h" /* O2nHookDef */

/* ---- limits ---- */

#define O2N_GFX_SHOW_TIMEOUT_MS 5000u  /* wait for a picture to be shown */
#define O2N_GFX_OPEN_TIMEOUT_MS 5000u  /* wait for the layer to open */
#define O2N_NVN_MAX_POOLS       8192   /* memory pools at once */
#define O2N_SKIP_MAX            64u    /* gpu_skip shader keys */
#define O2N_NVN_STUBS           1024   /* entries for NVN calls we lack */
#define O2N_NVN_STUB_BYTES      8      /* code of each */
#define O2N_NV_OUT_OF_MEMORY    0x1000u

/* the SDK function that ties a kernel event to the game's event object */
#define O2N_SDK_ATTACH_EVENT \
    "_ZN2nn2os33AttachReadableHandleToSystemEventEPNS0_15SystemEventTypeEjbNS0_14EventClearModeE"

/* ---- types ---- */

/* Operations of the mailbox. */
enum {
    O2N_GFX_OP_NONE,       /* nothing waiting */
    O2N_GFX_OP_SHOW,       /* show a picture */
    O2N_GFX_OP_OPEN_LAYER, /* open the game's layer */
    O2N_GFX_OP_RUN         /* call an O2nGfxFn */
};

/* A function to be run on the service thread. */
typedef uint32_t (*O2nGfxFn)(void *ctx);

/* The state shared by the graphics units. */
typedef struct {
    bool ready;                 /* the service thread takes calls */
    void *window;               /* the display window */
    uint32_t frames;            /* frames shown */
    bool overlay;               /* draw the status strip */
    uint32_t loading_screen;    /* the setting, o2n/loading.h */
    bool starting; /* the game has drawn nothing but black so far (nvn_dk.c) */
    /* settings, as in o2n/config.h */
    uint32_t fps_limit;         /* 0: no limit */
    uint32_t docked_output;     /* 720 or 1080 */
    uint32_t upscale;           /* upscaler of the finished picture */
    uint32_t scene_upscale;     /* upscaler of the 3D scene */
    bool scene_fxaa;            /* FXAA on the scene */
    bool diagnostics;           /* captures on fixed frames */
    bool draw_timing;           /* time the draws */
    bool frame_timestamps;      /* time each frame on the GPU */
    bool draw_dump_sticks;      /* sticks start a draw dump */

    uint64_t record_buf;        /* memory kept for Capture recording */

    /* frame pacing counters, for the summaries */
    uint64_t limit_ticks;       /* slept for the frame limit */
    uint64_t pace_ticks, pace_presents; /* slept by present pacing */
    uint32_t pace_now_us, pace_backoffs; /* its sleep now, times it backed off */
    uint64_t acq_wait;          /* last wait for a screen image */
    uint32_t acq_seq;           /* counts those waits */
    uint64_t present_cpu;       /* CPU time between presents */
    uint64_t present_show_cpu;  /* and within shown frames */
    uint64_t present_tid;       /* the thread that presents */

    bool nvn_window;            /* the NVN layer drives the window */
} O2nGfxRuntime;

/* scene_gpu_time: the limits of its over/under/hold rule. */
typedef struct {
    uint32_t over, under, hold; /* tenths of a percent */
    uint32_t over_n, under_n;   /* frames in a row */
} O2nSceneGpuHold;

/* ---- data ---- */

extern O2nGfxRuntime g_o2n_gfx;

/* SDK functions the graphics side replaces, and their number */
extern const O2nHookDef g_o2n_gfx_hooks[];
extern const uint32_t g_o2n_gfx_hook_count;

/* the entries for missing NVN calls, and what they jump to */
extern const uint8_t o2n_nvn_missing_stubs[];
void o2n_hook_missing_entry(void);

/* ---- the service thread ---- */

bool o2n_gfx_service_start(void);
uint32_t o2n_gfx_service_handle(void);

/* The window goes to deko3d; whether it has a free image within ns. */
void *o2n_gfx_take_window(void);
bool o2n_gfx_image_wait(uint64_t ns);

/* The display's vsync event (*out: handle), and the SDK's attach function. */
uint32_t o2n_gfx_vsync_handle(void *out);
void o2n_gfx_set_attach_event(uint64_t fn);

/* ---- the mailbox ---- */

/* Calling side: hand over an operation and wait for its result. After a
   timeout the mailbox stays stuck and later calls fail. */
uint32_t o2n_gfx_call(uint32_t op, uint64_t arg0, uint64_t arg1, uint32_t timeout_ms);
uint32_t o2n_gfx_run(O2nGfxFn fn, void *ctx, uint32_t timeout_ms);
bool o2n_gfx_stuck(void);
/* Stuck, a call under way (*op: which) or queued work left. */
bool o2n_gfx_busy(uint32_t *op);

/* Serving side: the waiting operation, or O2N_GFX_OP_NONE; then its result. */
uint32_t o2n_gfx_peek(uint64_t arg[2], uint32_t *seq);
void o2n_gfx_serve_done(uint32_t result);

/* The bell wakes the service thread: ring it, read its count, and sleep until
   the count differs from seen (false: timed out; UINT64_MAX: no limit). */
void o2n_gfx_kick(void);
uint32_t o2n_gfx_bell(void);
bool o2n_gfx_wait_bell(uint32_t seen, uint64_t timeout_ns);

/* Raise the caller's priority while it waits, and put it back. With own set,
   the caller keeps the raised priority until the mailbox is free again. */
int32_t o2n_gfx_boost(void);
void o2n_gfx_unboost(int32_t prio);
void o2n_gfx_set_caller_priority(bool own);

/* ---- NVN: work of the service thread ---- */

/* queued calls and presents set aside: run one; is any left */
bool o2n_nvn_post_step(void);
bool o2n_nvn_post_busy(void);
bool o2n_nvn_presents_pending(void); /* not yet shown */
/* a mailbox request waits: do one thing that comes before it (false: serve it),
   or answer it ahead of queued work if that has no say in the answer */
bool o2n_nvn_before_request(void);
bool o2n_nvn_serve_early(void);
void o2n_nvn_ts_serve(void);          /* sync time reports wanted */
void o2n_nvn_show_stall(void);        /* the last picture again, if the game stalls */
/* the game left the foreground: a last summary; not 0: it was not made in time */
uint32_t o2n_nvn_left_foreground(uint32_t wait_ms);

/* ---- NVN: start and lookup ---- */

void *o2n_nvn_lookup(const char *name); /* our function of an NVN name */
unsigned o2n_nvn_implemented(void);     /* how many there are */
/* the game's folder on the SD card: packs, captures, lists */
void o2n_nvn_set_game_dir(const char *dir);
const char *o2n_nvn_game_dir(void);
/* at start */
void o2n_nvn_selftest(void); /* logged */
void o2n_nvn_clocks_open(void);

/* ---- NVN: movies ---- */

/* Is p a texture, and its size and format; put a w x h picture of 4-byte
   texels into it; signal a sync. */
bool o2n_nvn_movie_texture(const void *p, int *w, int *h, uint32_t *format);
uint32_t o2n_nvn_movie_write(const void *p, const void *rgba, int w, int h); /* from rgba */
uint32_t o2n_nvn_movie_signal(void *sync);

/* ---- NVN: memory held by the GPU ---- */

typedef void O2nSpanFn(void *ctx, uint64_t addr, uint64_t size); /* called for each range */
/* every memory pool */
void o2n_nvn_pool_spans(O2nSpanFn *fn, void *ctx);
/* what compression must not touch */
void o2n_nvn_gpu_spans(O2nSpanFn *fn, void *ctx);
/* the same for one range */
typedef enum {
    O2N_GPU_NO_POOL,   /* none of it is pool memory */
    O2N_GPU_POOL_FREE, /* some is, but nothing the GPU reads */
    O2N_GPU_HOLDS,     /* it must be left alone */
} O2nGpuHold;
O2nGpuHold o2n_nvn_gpu_hold(uint64_t addr, uint64_t size);
/* count pools as held by the GPU, or not */
void o2n_nvn_gpu_pools_on(bool on);

/* ---- NVN: reports ---- */

uint32_t o2n_nvn_health(void *ctx);      /* the watchdog's part */
void o2n_nvn_mem_status(bool final);
void o2n_nvn_pkg_status(bool final, int (*copy)(void *dst, const void *src, size_t n));
size_t o2n_nvn_lows_text(char *out, size_t outsz); /* frame times of the run */
void o2n_nvn_premap_stats(uint64_t *made, uint64_t *used, uint64_t *dropped);

/* one-line states for the heartbeat */
void o2n_nvn_gpu_brief(char *out, size_t n);
void o2n_nvn_channel_brief(char *out, size_t n);
/* hangs: stall count (every 500 ms), probe, report, and waiting for it */
uint32_t o2n_nvn_gpu_stall_ticks(void);
void o2n_nvn_stall_probe(void *arg); /* a thread's main function */
void o2n_nvn_hang_report(void);
void o2n_nvn_fault_report_wait(uint32_t ms);

/* the Switch graphics driver's memory: status, and whether it ran out */
uint32_t o2n_nv_status(uint32_t sizes[4], uint32_t *nv_error);
void o2n_nv_status_text(char *buf, size_t cap);
bool o2n_nv_out_of_memory(const char *what);

/* ---- NVN: hooks into the game ---- */

/* Each hook has a setup and is then called with the game's register. */
void o2n_nvn_pgate_setup(uint32_t fps_limit, uint32_t k_max, const uint64_t *keep, uint32_t n);
void o2n_nvn_present_gate(uint64_t *reg);
void o2n_nvn_frame_steps_setup(uint32_t fps_limit, uint32_t k_max);
void o2n_nvn_frame_steps(uint64_t *reg);
void o2n_nvn_scene_gpu_time_setup(uint32_t fps_limit, uint32_t aim, const O2nSceneGpuHold *hold);
void o2n_nvn_scene_gpu_time(uint64_t *reg);

/* the render size the game reads while running, and where it may go */
typedef struct {
    uint32_t w, h;
    uint32_t floor_w, floor_h, step_w, step_h;
    bool dynamic;               /* else it stays */
} O2nLiveRange;
void o2n_nvn_live_setup(const O2nLiveRange *range);
uint64_t o2n_nvn_live_addr(void);

/* ---- NVN: settings, from game.ini and settings.ini ---- */

/* presenting */
void o2n_nvn_set_swapchain_images(uint32_t n);
void o2n_nvn_set_present_pacing(bool on);
bool o2n_nvn_present_pacing(void);
void o2n_nvn_set_present_wait(bool game);
void o2n_nvn_set_frame_gen(bool on);
void o2n_nvn_set_ahead(uint32_t sync, uint32_t frame); /* O2N_SYNC_AHEAD_*, O2N_FRAME_AHEAD_* */
/* memory */
void o2n_nvn_set_discard_pool(uint32_t slot);
void o2n_nvn_set_premap(bool on);
void o2n_nvn_set_cached_pools(uint32_t mode);
void o2n_nvn_set_uncached_pools(uint32_t mode); /* gpu_uncached_pools */
void o2n_nvn_set_map_headroom(uint32_t mib); /* gpu_map_headroom_mib */
void o2n_nvn_set_map_quick(bool on);
/* textures and shaders */
void o2n_nvn_set_texture_size(uint32_t size);
void o2n_nvn_set_max_anisotropy(uint32_t max);
/* 0: off */
void o2n_nvn_set_shader_prefetch(uint32_t mib);
void o2n_nvn_set_shader_swaps(const uint64_t *from, const uint64_t *to, uint32_t n); /* shader_swap */
void o2n_nvn_set_shader_depth_off(const uint64_t *keys, uint32_t n);
/* command lists and barriers */
void o2n_nvn_set_barrier_l2(uint32_t mode);
void o2n_nvn_set_l2_wait(uint32_t mode);
void o2n_nvn_set_target_barrier(uint32_t mode);
void o2n_nvn_set_async_submit(bool on);
void o2n_nvn_set_list_split(bool on); /* default on */
void o2n_nvn_set_kick_split(bool on); /* default off */
void o2n_nvn_set_dry_fence(bool on);
void o2n_nvn_set_replay_rare(bool on);
/* drawing */
void o2n_nvn_set_render_cond(uint32_t mode);
void o2n_nvn_set_clear_skip(uint32_t mode);
void o2n_nvn_set_dither(uint32_t mode);
void o2n_nvn_set_zcull(uint32_t mode);
void o2n_nvn_set_serialize(uint32_t mode);
void o2n_nvn_set_timestamps(uint32_t mode);
/* tests */
void o2n_nvn_set_bisect(const uint64_t *keys, uint32_t n, uint32_t phase_ms);
/* leave these shaders out */
void o2n_nvn_set_skip(const uint64_t *keys, uint32_t n);
/* command marks and readback checks */
void o2n_nvn_set_marks(bool on);
void o2n_nvn_set_readback(bool on);
