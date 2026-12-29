/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The runtime's graphics side as the rest of the runtime sees it. One thread,
   the service thread, owns the screen; game threads hand it one operation at a
   time through a mailbox and wait for the answer. The NVN layer's reports and
   hooks into the game are declared here too; its settings: o2n/nvn_profile.h. */

#pragma once

/* C library types */
#include <stdbool.h>
#include <stddef.h> /* size_t */
#include <stdint.h>

#include "o2n/hook.h" /* O2nHookDef */

/* ---- limits ---- */

/* How long a call may take before the service thread counts as stuck. */
#define O2N_GFX_OPEN_TIMEOUT_MS 5000u /* the layer, or the vsync event */
#define O2N_GFX_SHOW_TIMEOUT_MS 5000u /* a solid color, on top of its fade */
/* Memory pools of the game at once. */
#define O2N_NVN_MAX_POOLS 8192u
/* Stubs in hook_asm.s: NVN functions the game can ask for and not get. */
#define O2N_NVN_STUBS 1024u
#define O2N_NVN_STUB_BYTES 8u /* two instructions */
#define O2N_NV_OUT_OF_MEMORY 0x1000u /* O2nNvStatus.error */

/* the SDK function that ties a kernel event to the game's event object */
#define O2N_SDK_ATTACH_EVENT \
    "_ZN2nn2os33AttachReadableHandleToSystemEventEPNS0_15SystemEventTypeEjbNS0_14EventClearModeE"

/* ---- types ---- */

/* Operations of the mailbox. */
enum {
    O2N_GFX_OP_NONE,       /* nothing waiting */
    O2N_GFX_OP_OPEN_LAYER, /* the game's window, if it is not there yet */
    O2N_GFX_OP_SHOW,       /* a solid color: arg[0] 0xRRGGBB, arg[1] fade in ms */
    O2N_GFX_OP_RUN         /* call an O2nGfxFn */
};

/* A function to be run on the service thread. */
typedef uint32_t (*O2nGfxFn)(void *ctx);

/* The mailbox's request. The calling side writes it, the service thread reads
   it where it lies and puts the answer into it. */
typedef struct {
    uint32_t op;     /* O2N_GFX_OP_* */
    uint32_t number; /* one more than the request before it */
    uint64_t arg[2];
    uint32_t result; /* 0 until the service thread says otherwise */
} O2nGfxRequest;

/* What the graphics side replaces in the SDK, as boot sees it. */
typedef struct {
    const O2nHookDef *hooks; /* functions by name, and ours for them */
    uint32_t hook_count;
    uint64_t attach_event;   /* O2N_SDK_ATTACH_EVENT, which ours call; boot
                                fills it in, 0: the game has none */
} O2nGfxSdk;

/* The driver's answer to nvdrv's GetStatus, as it comes. */
typedef struct {
    uint32_t size[4], unknown[4], error;
} O2nNvStatus;

/* A texture of the game, for a picture that the runtime makes. */
typedef struct {
    void *tex; /* what the game gave: it may be no texture */
    int w, h;
    uint32_t format;
} O2nNvnTarget;

/* The state shared by the graphics units. */
typedef struct {
    bool ready;                 /* the service thread takes calls */
    const char *game_dir;       /* the game's folder on the SD card: packs,
                                   captures, lists; "" until boot knows it */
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

    bool nvn_window;            /* the game's window belongs to deko3d */
} O2nGfxRuntime;

/* ---- data ---- */

extern O2nGfxRuntime g_o2n_gfx;

extern O2nGfxSdk g_o2n_gfx_sdk;

/* code in hook_asm.s that ends the game with the name of what is missing */
void o2n_hook_missing_entry(void);
extern const uint8_t o2n_nvn_missing_stubs[]; /* O2N_NVN_STUBS of them */

/* ---- the service thread ---- */

bool o2n_gfx_service_start(void); /* at boot; false: there will be no graphics */
uint32_t o2n_gfx_service_handle(void);

/* The window goes to deko3d; whether it has a free image within ns. */
void *o2n_gfx_take_window(void); /* NULL: it could not be opened */
bool o2n_gfx_image_wait(uint64_t ns);

/* The display's vsync event (*out: handle). */
uint32_t o2n_gfx_vsync_handle(void *out);
extern bool g_o2n_gfx_vsync_game; /* the game asked for it, and waits on it */

/* ---- the mailbox ---- */

/* Calling side: hand over an operation and wait for its result. After a
   timeout the mailbox stays stuck and later calls fail. */
uint32_t o2n_gfx_call(uint32_t op, uint64_t arg0, uint64_t arg1, uint32_t timeout_ms);
uint32_t o2n_gfx_run(O2nGfxFn fn, void *ctx, uint32_t timeout_ms);
bool o2n_gfx_stuck(void);
/* Stuck, a call under way (*op: which) or queued work left. */
bool o2n_gfx_busy(uint32_t *op);

/* Serving side: the request that waits, or NULL; then, with its result set,
   the caller may have it. */
O2nGfxRequest *o2n_gfx_request(void);
void o2n_gfx_answered(void);

/* The bell wakes the service thread: ring it, read its count, and sleep until
   the count differs from seen (false: timed out; UINT64_MAX: no limit). */
void o2n_gfx_kick(void);
uint32_t o2n_gfx_bell(void);
bool o2n_gfx_wait_bell(uint32_t seen, uint64_t timeout_ns);

/* Raise the caller's priority while it waits, and put it back. With own set,
   the caller keeps the raised priority until the mailbox is free again. */
int32_t o2n_gfx_boost(void); /* what o2n_gfx_unboost needs */
void o2n_gfx_unboost(int32_t prio);
void o2n_gfx_set_caller_priority(bool own);

/* ---- NVN: work of the service thread ---- */

/* Does one piece of queued work: a queued call, or a present set aside. With a
   request waiting (asked), only what comes before it, or an answer ahead of
   queued work if that has no say in the answer. False: there was nothing to
   do, and a request is to be served now. */
bool o2n_nvn_work(bool asked);
bool o2n_nvn_serve_early(void);       /* only that answer; also between two draws */
void o2n_nvn_ts_serve(void);          /* timestamps a game thread waits for */
bool o2n_nvn_presents_pending(void);  /* presents are set aside */
bool o2n_nvn_post_busy(void);         /* calls are queued; any thread may ask */
void o2n_nvn_show_stall(void);        /* the last picture again, if the game stalls */
/* the game left the foreground: a last summary; not 0: it was not made in time */
uint32_t o2n_nvn_left_foreground(uint32_t wait_ms);

/* ---- NVN: start and lookup ---- */

void *o2n_nvn_lookup(const char *name); /* NULL: the runtime has no such function */
/* at start */
void o2n_nvn_clocks_open(void); /* while sm still answers the launcher */
void o2n_nvn_selftest(void);

/* ---- NVN: movies ---- */

/* Is t->tex a texture, and then its size and format; put a w x h picture of
   4-byte texels into it; signal a sync. */
bool o2n_nvn_movie_texture(O2nNvnTarget *t);
uint32_t o2n_nvn_movie_write(const void *tex, const void *rgba, int w, int h);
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

/* ---- NVN: reports ---- */

/* summaries; final: the game is over. copy reads memory that may be gone (NULL:
   such memory is not read) */
void o2n_nvn_mem_status(bool final);
void o2n_nvn_pkg_status(bool final, int (*copy)(void *dst, const void *src, size_t n));
void o2n_nvn_lsfg_status(bool ended); /* frame generation's record for Settings */
void o2n_nvn_lsfg_background(bool yes); /* the game is where it may be closed: that record stays up to date */
size_t o2n_nvn_lows_text(char *out, size_t outsz); /* frame times of the run */
void o2n_nvn_premap_stats(uint64_t *made, uint64_t *used, uint64_t *dropped);

/* one-line states for the heartbeat */
void o2n_nvn_gpu_brief(char *out, size_t n);
void o2n_nvn_channel_brief(char *out, size_t n);
/* hangs: stall count (every 500 ms), probe, report, and waiting for it */
uint32_t o2n_nvn_gpu_stall_ticks(void);
void o2n_nvn_stall_probe(void *arg); /* a thread's main function */
uint32_t o2n_nvn_health(void *ctx);  /* an O2nGfxFn */
void o2n_nvn_hang_report(void);
void o2n_nvn_fault_report_wait(uint32_t ms);

/* the Switch graphics driver's memory: status, and whether it ran out */
uint32_t o2n_nv_status(O2nNvStatus *out); /* all zero when it fails */
typedef struct {
    char s[96];
} O2nNvText;
O2nNvText o2n_nv_status_text(void); /* the status as log lines show it */
bool o2n_nv_out_of_memory(const char *what); /* true: used up by `what`, the game is stopped */

/* ---- NVN: hooks into the game ---- */

/* Called with the game's register. */
void o2n_nvn_present_gate(uint64_t *reg);   /* is this frame to be shown? */
void o2n_nvn_scene_gpu_time(uint64_t *reg); /* the GPU time the game scales by */
void o2n_nvn_frame_steps(uint64_t *reg);    /* the length of the game's step */

/* where the render size is that the game reads while running */
uint64_t o2n_nvn_live_addr(void);
