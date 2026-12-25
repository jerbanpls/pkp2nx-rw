/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- the present gate (o2n/pgate.h) ---------------------------------------------------------------
 *
 * A game.ini can name an instruction (present_gate) that its game runs at the
 * start of each frame, on the thread that presents, with a register that says
 * whether the frame will be shown. o2n_nvn_present_gate decides that: one in
 * k is. k comes from the service thread, which times the shown frames
 * (nvn_dk.c). What the gate's thread submits in the other frames carries
 * NVN_SUBMIT_UNSHOWN, and the replay leaves out its drawing (unshown_leaves_out). */
NvnGate g_nvn_gate = {.k = 1, .k_max = O2N_PGATE_KMAX};
static bool g_pg_on;               /* there is a gate (both from the boot) */
static uint64_t g_pg_thread;       /* the gate's thread (TLS address), 0: no frame yet */
static O2nPgateFrames g_pg_frames; /* belongs to that thread */
static uint64_t g_pg_show_t0;      /* its CPU ticks at the start of the shown frame it is in, or 0 */
static uint32_t g_pg_skip;         /* it is in a frame that is not shown */
static uint32_t g_pg_group;        /* how many frames the next present stands for */
static uint32_t g_pg_seen;         /* some frame began here since the last present */

void o2n_nvn_pgate_setup(uint32_t fps_limit, uint32_t k_max, const uint64_t *keep, uint32_t n)
{
    /* The frame rates the game asks for that are left to it: what fits. */
    uint32_t kept = 0;
    while (kept < n && kept < O2N_PGATE_KEEP_MAX) {
        g_nvn_gate.keep[kept] = keep[kept];
        kept++;
    }
    g_nvn_gate.nkeep = kept;
    const uint32_t most = o2n_pgate_k_max(k_max);
    g_nvn_gate.k_max = most;
    g_pg_on = true;
    __atomic_store_n(&g_nvn_gate.k, o2n_pgate_k_min(fps_limit, most), __ATOMIC_RELEASE);
}

/* For the frame pacing report. */
NvnGateCounts nvn_pgate_counts(void)
{
    return (NvnGateCounts){.waited = COUNTED(g_pg_frames.waited),
                           .forced = COUNTED(g_pg_frames.forced)};
}

bool nvn_pgate_on(void)
{
    return g_pg_on;
}

/* The frames a present stands for. Only the first present after a gated
   frame gets them: one from a loading screen or menu that does not run the
   gate stands for none. */
uint32_t nvn_pgate_group(void)
{
    return g_pg_on ? __atomic_exchange_n(&g_pg_group, 0u, __ATOMIC_ACQ_REL) : 0;
}

/* Whether the calling thread is the gate's. */
static bool pgate_mine(void)
{
    return g_pg_on && tls_self() == __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE);
}

/* The frame the calling thread is in (gpu_sync_ahead): 0 not the gate's
   thread, 1 a shown one or none yet, 2 one that is not shown. */
static uint32_t pgate_frame(void)
{
    return !pgate_mine() ? 0 : __atomic_load_n(&g_pg_skip, __ATOMIC_ACQUIRE) ? 2 : 1;
}

static uint64_t pgate_submit_flags(void)
{
    return pgate_frame() == 2 ? NVN_SUBMIT_UNSHOWN : 0;
}

/* The calling thread's own CPU time in ticks. */
static bool thread_ticks(uint64_t *ticks)
{
    return R_SUCCEEDED(
        svcGetInfo(ticks, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX));
}

static bool steps_shows_next(void);

/* The calling thread is the gate's from now on. */
static void gate_thread_note(void)
{
    static uint32_t changes;
    const uint64_t me = tls_self(), was = __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE);
    if (was == me) {
        return;
    }
    __atomic_store_n(&g_pg_thread, me, __ATOMIC_RELEASE);
    if (changes++ < 4) {
        O2N_INFO("NVN: present gate: %s thread begins frame %lu (k %u)", was ? "another" : "its",
                 (unsigned long)g_pg_frames.frames + 1, COUNTED(g_nvn_gate.k));
    }
}

/* Whether the frame that begins is shown, by the gate's own count. own_choice:
   the game would show it. */
static bool gate_shows(bool own_choice)
{
    __atomic_store_n(&g_pg_seen, 1u, __ATOMIC_RELEASE);
    const uint32_t k = __atomic_load_n(&g_nvn_gate.k, __ATOMIC_ACQUIRE);
    if (!o2n_pgate_frame(&g_pg_frames, k, own_choice)) {
        return false;
    }
    __atomic_store_n(&g_pg_group, g_pg_frames.last_group, __ATOMIC_RELEASE);
    return true;
}

/* The hook. *reg: the byte with the game's own choice, replaced by ours. */
void o2n_nvn_present_gate(uint64_t *reg)
{
    gate_thread_note();
    /* The last frame may have been one of several steps (below). Those are all
       shown, and so is the one after, whether it is another of them or the
       game has left play: that one is paced by the fps limit. It ends no
       group. */
    const bool after_steps = steps_shows_next();
    if (after_steps) {
        o2n_pgate_restart(&g_pg_frames);
    }
    const bool show = after_steps || gate_shows((uint8_t)*reg);
    *reg = (*reg & ~0xFFull) | show;
    if (show && !thread_ticks(&g_pg_show_t0)) { /* up to its present: present_show_cpu */
        g_pg_show_t0 = 0;
    }
    __atomic_store_n(&g_pg_skip, !show, __ATOMIC_RELEASE);
    ft_gate(show, after_steps);
}

/* --- frames of several steps (o2n/pgate.h) -----------------------------------------------------
 *
 * Another way to save GPU time: the profile's code runs the game's step
 * several times in one frame. The frame_steps instruction, at the start of
 * such a frame on the presenting thread, asks here how many, and the time
 * since the last such frame gives the answer. The present that ends the frame
 * is held on the display for as many refreshes as fps_limit asks for, instead
 * of a sleep (nvnQueuePresentTexture).
 *
 * A game can have both this (in play) and a present gate (in its menus). The
 * gate shows the frame that begins after one of several steps. If the gate
 * did start a frame as not shown, submits of it have been left out already,
 * so it must stay hidden: the answer is 0, one step, and the gate is asked
 * again.
 *
 * Only the time between two such frames in a row counts. After a frame of
 * another kind (the code said one step, O2N_STEPS_ASK_ONE, or there was more
 * than one present since the last time) it starts again with the fewest. */
static bool g_fs_on;           /* game.ini has a frame_steps line */
static O2nSteps g_fs;          /* of the hook's thread; nvn_steps_counts reads it */
static uint64_t g_fs_last;     /* tick the last such frame began at, 0: the next is the first */
static uint32_t g_fs_cur;      /* steps of the frame in progress, 0: another kind */
static uint32_t g_fs_frame;    /* the same for the next present to take */
static uint32_t g_fs_next;     /* for the gate: show the next frame */
static uint32_t g_fs_presents; /* since the hook ran last */

static NvnOneStep g_fs_one; /* a place is entered by the hook's thread only */

static void steps_place_note(uint32_t place)
{
    uint32_t *count = place ? &g_fs_one.other : &g_fs_one.none;
    for (uint32_t i = 0; place && i < NVN_STEP_PLACES; i++) {
        uint32_t have = __atomic_load_n(&g_fs_one.place[i], __ATOMIC_ACQUIRE);
        if (!have) {
            __atomic_store_n(&g_fs_one.place[i], place, __ATOMIC_RELEASE);
        }
        if (!have || have == place) {
            count = &g_fs_one.count[i];
            break;
        }
    }
    COUNT(*count, 1u);
}

static uint32_t take_count(uint32_t *count)
{
    return __atomic_exchange_n(count, 0u, __ATOMIC_RELAXED);
}

/* The counts since the last call. */
void nvn_steps_one_take(NvnOneStep *out)
{
    for (uint32_t i = 0; i < NVN_STEP_PLACES; i++) {
        out->place[i] = __atomic_load_n(&g_fs_one.place[i], __ATOMIC_ACQUIRE);
        out->count[i] = out->place[i] ? take_count(&g_fs_one.count[i]) : 0;
    }
    out->none = take_count(&g_fs_one.none);
    out->other = take_count(&g_fs_one.other);
    out->hidden = take_count(&g_fs_one.hidden);
}

static bool steps_shows_next(void)
{
    return g_fs_on && __atomic_exchange_n(&g_fs_next, 0u, __ATOMIC_ACQ_REL);
}

void o2n_nvn_frame_steps_setup(uint32_t fps_limit, uint32_t k_most)
{
    o2n_steps_init(&g_fs, fps_limit, k_most);
    g_fs_on = true;
}

/* A frame of several steps begins: how many it gets. presents: since the
   last such frame. */
static uint32_t steps_several(uint32_t presents)
{
    const uint64_t now = armGetSystemTick(), before = g_fs_last;
    g_fs_last = now ? now : 1; /* 0 has a meaning of its own, here and in us */
    uint64_t us = 0;
    if (before && presents < 2) {
        us = armTicksToNs(now - before) / 1000u;
        us = us ? us : 1;
    }
    const uint32_t steps = o2n_steps_next(&g_fs, us);
    ft_ev(FT_STEPS, steps, us > UINT32_MAX ? UINT32_MAX : (uint32_t)us);
    return steps;
}

/* What the frame that begins gets: its number of steps, or 0 if it is of
   another kind. one: the profile's code wants one step, at `place`. */
static uint32_t steps_begin(bool one, uint32_t place)
{
    const uint32_t presents = __atomic_exchange_n(&g_fs_presents, 0u, __ATOMIC_ACQ_REL);
    if (one) {
        steps_place_note(place);
    } else if (__atomic_load_n(&g_pg_skip, __ATOMIC_ACQUIRE)) {
        COUNT(g_fs_one.hidden, 1u); /* the gate has begun it as not shown */
    } else {
        const uint32_t steps = steps_several(presents);
        __atomic_store_n(&g_fs_frame, steps, __ATOMIC_RELEASE);
        __atomic_store_n(&g_fs_cur, steps, __ATOMIC_RELEASE);
        __atomic_store_n(&g_fs_next, 1u, __ATOMIC_RELEASE);
        __atomic_store_n(&g_pg_seen, 1u, __ATOMIC_RELEASE); /* no sleep in present_limit */
        return steps;
    }
    __atomic_store_n(&g_fs_cur, 0u, __ATOMIC_RELEASE);
    g_fs_last = 0; /* the row ends here */
    return 0;
}

/* The hook. *reg: the question in its high half, with O2N_STEPS_ASK_ONE a
   place in the low one; the answer. */
void o2n_nvn_frame_steps(uint64_t *reg)
{
    const uint32_t ask = (uint32_t)(*reg >> 32), place = (uint32_t)*reg;
    if (ask == O2N_STEPS_ASK_NOW) { /* from any thread: what is the frame now? */
        *reg = __atomic_load_n(&g_fs_cur, __ATOMIC_ACQUIRE);
    } else {
        *reg = g_fs_on ? steps_begin(ask == O2N_STEPS_ASK_ONE, place) : 1;
    }
}

/* For the frame pacing report. */
NvnStepCounts nvn_steps_counts(void)
{
    NvnStepCounts c = {.gaps = COUNTED(g_fs.gaps), .k_min = g_fs.k_min, .k_max = g_fs.k_max};
    for (uint32_t k = 0; k <= O2N_PGATE_KMAX; k++) {
        c.by_k[k] = COUNTED(g_fs.by_k[k]);
    }
    return c;
}

bool nvn_steps_on(void)
{
    return g_fs_on;
}

/* The steps of the frame a present ends, for the first present after it. */
static uint32_t steps_take(void)
{
    return g_fs_on ? __atomic_exchange_n(&g_fs_frame, 0u, __ATOMIC_ACQ_REL) : 0;
}

/* --- the GPU time a game sees (game.ini scene_gpu_time) -------------------------------------
 *
 * A game with a resolution controller of its own reads the last frame's GPU
 * time from its timestamps. With dynamic resolution this hook, where it has
 * that number in a register, replaces it by the runtime's, which the service
 * thread works out for each shown frame it has timed (nvn_dk.c sgt_frame).
 * With a present gate the game's own would alternate, as hidden frames have
 * only copies and compute.
 *
 * The runtime's number is some presents old (the frame pacing reads
 * timestamps FP_LAG presents later). A controller that acts after a few heavy
 * frames would then act on the same frames again and again, down to its
 * lowest size. So if the line describes when it acts, this keeps the same
 * count as the controller (o2n_sgt_step), and once it must have acted, gives
 * it a harmless number until frames made after that are timed. Light frames
 * are held only after the first heavy ones, since before that the scene is
 * at full size. All on the game's frame thread. */
#define SGT_REFRESH_NS 16666667ull
NvnGpuTime g_nvn_gpu_time = {.aim = 100};
/* The line's hold, times in ns. ns 0: none. */
static struct {
    uint64_t over, under, ns;
    uint32_t over_n, under_n;
} g_sgt_line;
static O2nSgtCount g_sgt_count;
static uint64_t g_sgt_hold_to; /* hold until a frame from this present on is timed */

void o2n_nvn_scene_gpu_time_setup(uint32_t fps_limit, uint32_t aim, const O2nSceneGpuHold *hold)
{
    g_nvn_gpu_time.aim = aim >= 50 && aim <= 100 ? aim : 100;
    if (hold && hold->over_n && hold->under_n) { /* times in 1/1000 of a refresh */
        g_sgt_line.over = SGT_REFRESH_NS * hold->over / 1000u;
        g_sgt_line.under = SGT_REFRESH_NS * hold->under / 1000u;
        g_sgt_line.ns = SGT_REFRESH_NS * hold->hold / 1000u;
        g_sgt_line.over_n = hold->over_n;
        g_sgt_line.under_n = hold->under_n;
    }
    __atomic_store_n(&g_nvn_gpu_time.fps, fps_limit, __ATOMIC_RELEASE); /* on, with the line set */
}

/* The hook. *reg: the GPU time the game measured, replaced by the presenter's
   once that has one. */
void o2n_nvn_scene_gpu_time(uint64_t *reg)
{
    const bool on = __atomic_load_n(&g_nvn_gpu_time.fps, __ATOMIC_ACQUIRE) != 0;
    const uint64_t of = on ? __atomic_load_n(&g_nvn_gpu_time.of, __ATOMIC_ACQUIRE) : 0;
    uint64_t ns = on ? __atomic_load_n(&g_nvn_gpu_time.ns, __ATOMIC_ACQUIRE) : 0;
    if (ns == 0) {
        return;
    }
    COUNT(g_nvn_gpu_time.reads, 1);
    const bool line = g_sgt_line.ns != 0;
    if (line && of < g_sgt_hold_to) {
        ns = g_sgt_line.ns;
    }
    *reg = ns;
    if (!line) {
        return;
    }
    int acts = o2n_sgt_step(&g_sgt_count, ns, g_sgt_line.over, g_sgt_line.under,
                            g_sgt_line.over_n, g_sgt_line.under_n);
    if (acts >= 0) {
        /* The frame in the making may still have the old size: so from the
           present after the next one. */
        g_sgt_hold_to = __atomic_load_n(&g_nvn_gpu_time.next, __ATOMIC_ACQUIRE) + 1;
        COUNT(g_nvn_gpu_time.holds[acts], 1);
    }
}

/* --- a scene size that changes while playing (game.ini scene_size live) ------------------------
 *
 * For a game without a resolution controller the runtime is the controller
 * (o2n/livesize.h). The profile's code reads the size for each frame from
 * g_nvn_live.size: width in the low half, height in the high, in one word so
 * that no read gets half a change. It starts as the render size; with dynamic
 * resolution the presenting game thread steps it at each present, by the
 * same GPU time figure as above. */
static O2nLiveSize g_live;
NvnLive g_nvn_live;

/* Where the profile's code finds the size. */
uint64_t o2n_nvn_live_addr(void)
{
    return (uint64_t)(uintptr_t)&g_nvn_live.size;
}

/* Render size, floor (used if dynamic) and step. */
void o2n_nvn_live_setup(uint32_t rw, uint32_t rh, uint32_t fw, uint32_t fh, uint32_t sw,
                        uint32_t sh, bool dynamic)
{
    const O2nLiveDim largest = {rw, rh}, floor = {fw, fh}, step = {sw, sh};
    o2n_live_init(&g_live, largest, dynamic ? floor : largest, step);
    __atomic_store_n(&g_nvn_live.size, o2n_live_size(&g_live), __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_live.on, g_live.steps != 0, __ATOMIC_RELEASE);
}

/* At each present: one step if the GPU time says so. */
static void live_step(void)
{
    const bool moves = __atomic_load_n(&g_nvn_live.on, __ATOMIC_ACQUIRE) != 0;
    if (!moves) {
        return;
    }
    const uint64_t of = __atomic_load_n(&g_nvn_gpu_time.of, __ATOMIC_ACQUIRE);
    const uint64_t ns = __atomic_load_n(&g_nvn_gpu_time.ns, __ATOMIC_ACQUIRE);
    /* A change now is for the frame after this present. Before that one's
       present come those that are queued and this one, all of the old
       size. */
    const uint64_t first =
        __atomic_load_n(&g_nvn_gpu_time.next, __ATOMIC_ACQUIRE) + NVN_POST_PRESENTS_AHEAD + 2u;
    uint32_t was = g_live.at;
    if (!o2n_live_note(&g_live, ns, SGT_REFRESH_NS, of, first)) {
        return;
    }
    uint64_t size = o2n_live_size(&g_live);
    __atomic_store_n(&g_nvn_live.size, size, __ATOMIC_RELEASE);
    const bool down = g_live.at > was;
    uint64_t n = COUNT(g_nvn_live.moves[!down], 1);
    if (log_due(n, 8)) {
        O2N_INFO("NVN: the live scene size goes %s to %ux%u (time %u): the GPU took %lu.%lu ms "
                 "for a frame, counted for a display of 60 Hz",
                 down ? "down" : "up", (unsigned)(uint32_t)size, (unsigned)(size >> 32),
                 (unsigned)n, (unsigned long)(ns / 1000000), (unsigned long)(ns / 100000 % 10));
    }
}
