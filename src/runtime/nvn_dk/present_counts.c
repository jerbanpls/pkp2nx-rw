/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- what is counted for the presents ---------------------------------------
 *
 * Numbers several parts add to while they replay and present, and that the
 * frame pacing summary and the diagnostics print. All of the service
 * thread's own. */

/* Logs and one-time work reached from the replay's per-draw code: kept out
   of line, away from the code every draw runs. */
#define SELDOM __attribute__((cold, noinline))

/* An option that alternates if the settings say so: turned over at each
   summary (fp_alternate), so that one run shows both ways side by side. */
typedef struct {
    uint32_t mode; /* as set */
    bool on;       /* at the moment */
} AltOption;

static inline AltOption alt_option(uint32_t mode, uint32_t off)
{
    return (AltOption){mode, mode != off};
}

/* The game's presents. */
static struct {
    uint64_t seen;   /* so far, on the window presented last */
    uint32_t images; /* the swapchain images that window has */
    /* Ticks the service thread stood still in them: for an image to draw
       into, for command memory, and to hand the image over. */
    struct {
        uint64_t image, ring, show;
    } waited;
} g_pres;

/* gpu_swapchain_images (o2n/config.h). */
static uint32_t g_images_wanted;

BOOT_OPTION(o2n_nvn_set_swapchain_images, uint32_t, g_images_wanted)

/* How many images a new swapchain gets for a window of that many textures:
   as many, unless the option has a number that works. With one image nothing
   could be drawn while it is shown; for the most see NvnWinHost.images. */
static uint32_t swapchain_images(uint32_t textures)
{
    const bool usable = g_images_wanted > 1 && g_images_wanted <= NVN_SC_IMAGES_MAX;
    return usable ? g_images_wanted : textures;
}

/* The present gate (o2n/pgate.h). */
static struct {
    O2nPgateCtl ctl; /* finds its k from the shown frames' timing (pgate_note), */
    bool ready;      /* once this is set */
    uint64_t unshown_submits, dropped_records; /* of frames it did not show */
    uint64_t groups[O2N_PGATE_KMAX + 1]; /* shown frames by group size, this summary's */
} g_pg;

/* The scene GPU time given to the game (present.c sgt_note). */
static struct {
    /* This summary's: shown frames timed for it, their GPU time in all and at
       most, the rest time added; then the hitches left out, the late frames
       and those with no room for their marks. */
    struct {
        uint64_t n, sum_us, max_us, rest_us;
        uint64_t hitches, late, full;
    } now;
    uint64_t reads_before; /* the game's reads up to the summary before */
    bool logged;           /* the first frame was told */
} g_sgt;

/* The frame rate the resolution controller works towards: what fps_limit
   leaves, or what the present gate shows if that is less. With 1 frame in 2
   shown it is 30: no point in a smaller scene for frames nobody sees. */
static uint32_t sgt_fps_now(void)
{
    uint32_t fps = g_nvn_gpu_time.fps;
    const uint32_t group = RLX(g_nvn_gate.k);
    if (group > 1 && 60u / group < fps) {
        fps = 60u / group;
    }
    return fps;
}

/* What fp_window_next starts at 0 for each summary. */
static struct {
    uint64_t bind_calls;            /* deko3d calls for buffers, textures and images */
    uint64_t vtx_sent, vtx_repeats; /* vertex states sent, and those the GPU had */
    struct { /* stretches of compute work (queue_list.c) */
        uint64_t drawn_over[3]; /* that a draw ended, by the barriers in between */
        uint64_t waited;        /* that a waiting barrier ended */
        uint64_t overlaps;      /* dispatches into an open one */
    } compute;
} g_sum;
