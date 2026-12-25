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
static struct {
    bool on;         /* there is one: known from the boot on */
    uint64_t thread; /* the gate's (TLS address), 0: no frame yet */
    /* That thread's own. */
    O2nPgateFrames frames;
    uint64_t show_t0; /* its CPU ticks at the start of the shown frame it is in, or 0 */
    uint32_t skip;    /* it is in a frame that is not shown */
    /* Notes for the next present, which takes them. */
    uint32_t group; /* how many frames it stands for */
    uint32_t seen;  /* some frame began here since the last one */
} g_gate;

/* A note that one call leaves for the next one that looks: 0, or what it says,
   once. */
static uint32_t note_take(uint32_t *note)
{
    return __atomic_exchange_n(note, 0u, __ATOMIC_ACQ_REL);
}

static void note_leave(uint32_t *note, uint32_t what)
{
    __atomic_store_n(note, what, __ATOMIC_RELEASE);
}

static void gate_use(const O2nNvnProfile *p)
{
    const O2nGameInfo *const gi = p->game;
    if (!gi->has_present_gate) {
        return;
    }
    NvnGate *const to = &g_nvn_gate;
    /* The compute shaders that hidden frames run, too. */
    _Static_assert(sizeof(to->keep) == sizeof(gi->present_gate_keep), "room for all");
    to->nkeep = gi->present_gate_keep_n;
    o2n_memcpy(to->keep, gi->present_gate_keep, sizeof(to->keep));
    to->k_max = o2n_pgate_k_max(gi->present_gate_kmax);
    g_gate.on = true;
    __atomic_store_n(&to->k, o2n_pgate_k_min(p->fps_limit, to->k_max), __ATOMIC_RELEASE);
}

/* For the frame pacing report. */
NvnGateCounts nvn_pgate_counts(void)
{
    return (NvnGateCounts){.waited = COUNTED(g_gate.frames.waited),
                           .forced = COUNTED(g_gate.frames.forced)};
}

bool nvn_pgate_on(void)
{
    return g_gate.on;
}

/* The frames a present stands for. Only the first present after a gated
   frame gets them: one from a loading screen or menu that does not run the
   gate stands for none. */
uint32_t nvn_pgate_group(void)
{
    return g_gate.on ? note_take(&g_gate.group) : 0;
}

/* Whether the calling thread is the gate's. */
static bool pgate_mine(void)
{
    return g_gate.on && tls_self() == __atomic_load_n(&g_gate.thread, __ATOMIC_ACQUIRE);
}

/* The frame the calling thread is in (gpu_sync_ahead): 0 not the gate's
   thread, 1 a shown one or none yet, 2 one that is not shown. */
static uint32_t pgate_frame(void)
{
    return !pgate_mine() ? 0 : __atomic_load_n(&g_gate.skip, __ATOMIC_ACQUIRE) ? 2 : 1;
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
static struct {
    bool on;           /* game.ini has a frame_steps line */
    O2nSteps sums;     /* of the hook's thread; nvn_steps_counts reads it */
    uint64_t last;     /* tick the last such frame began at, 0: the next is the first */
    uint32_t now;      /* steps of the frame in progress, 0: another kind */
    uint32_t presents; /* since the hook ran last */
    NvnOneStep one;    /* a place is entered by the hook's thread only */
    /* Notes: */
    uint32_t to_present; /* `now` for the next present */
    uint32_t ended;      /* for the gate: such a frame was the last one */
} g_steps;

static void steps_place_note(uint32_t place)
{
    uint32_t *count = place ? &g_steps.one.other : &g_steps.one.none;
    for (uint32_t i = 0; place && i < NVN_STEP_PLACES; i++) {
        uint32_t have = __atomic_load_n(&g_steps.one.place[i], __ATOMIC_ACQUIRE);
        if (!have) {
            __atomic_store_n(&g_steps.one.place[i], place, __ATOMIC_RELEASE);
        }
        if (!have || have == place) {
            count = &g_steps.one.count[i];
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
        out->place[i] = __atomic_load_n(&g_steps.one.place[i], __ATOMIC_ACQUIRE);
        out->count[i] = out->place[i] ? take_count(&g_steps.one.count[i]) : 0;
    }
    out->none = take_count(&g_steps.one.none);
    out->other = take_count(&g_steps.one.other);
    out->hidden = take_count(&g_steps.one.hidden);
}

/* For the gate: whether the last frame was one of several steps. */
static bool steps_ended(void)
{
    return g_steps.on && note_take(&g_steps.ended);
}

/* The steps of the frame a present ends, for the first present after it; 0: it
   was of another kind. */
static uint32_t steps_take(void)
{
    return g_steps.on ? note_take(&g_steps.to_present) : 0;
}

static void steps_use(const O2nNvnProfile *p)
{
    g_steps.on = p->game->has_frame_steps;
    if (g_steps.on) {
        o2n_steps_init(&g_steps.sums, p->fps_limit, p->game->frame_steps_kmax);
    }
}

/* A frame of several steps begins: how many it gets. presents: since the
   last such frame. */
static uint32_t steps_several(uint32_t presents)
{
    const uint64_t now = armGetSystemTick(), before = g_steps.last;
    g_steps.last = now ? now : 1; /* 0 has a meaning of its own, here and in us */
    uint64_t us = 0;
    if (before && presents < 2) {
        us = armTicksToNs(now - before) / 1000u;
        us = us ? us : 1;
    }
    const uint32_t steps = o2n_steps_next(&g_steps.sums, us);
    ft_ev(FT_STEPS, steps, us > UINT32_MAX ? UINT32_MAX : (uint32_t)us);
    return steps;
}

/* What the frame that begins gets: its number of steps, or 0 if it is of
   another kind. one: the profile's code wants one step, at `place`. */
static uint32_t steps_begin(bool one, uint32_t place)
{
    const uint32_t presents = note_take(&g_steps.presents);
    if (one) {
        steps_place_note(place);
    } else if (__atomic_load_n(&g_gate.skip, __ATOMIC_ACQUIRE)) {
        COUNT(g_steps.one.hidden, 1u); /* the gate has begun it as not shown */
    } else {
        const uint32_t steps = steps_several(presents);
        note_leave(&g_steps.to_present, steps);
        note_leave(&g_steps.now, steps);
        note_leave(&g_steps.ended, 1);
        note_leave(&g_gate.seen, 1); /* no sleep in present_limit */
        return steps;
    }
    /* Any thread may ask what the frame is; the row of them ends here. */
    note_leave(&g_steps.now, 0);
    g_steps.last = 0;
    return 0;
}

/* The hook. *reg: the question in its high half, with O2N_STEPS_ASK_ONE a
   place in the low one; the answer. */
void o2n_nvn_frame_steps(uint64_t *reg)
{
    const uint32_t ask = (uint32_t)(*reg >> 32), place = (uint32_t)*reg;
    if (ask == O2N_STEPS_ASK_NOW) { /* from any thread: what is the frame now? */
        *reg = __atomic_load_n(&g_steps.now, __ATOMIC_ACQUIRE);
    } else {
        *reg = g_steps.on ? steps_begin(ask == O2N_STEPS_ASK_ONE, place) : 1;
    }
}

/* For the frame pacing report. */
NvnStepCounts nvn_steps_counts(void)
{
    NvnStepCounts c = {.gaps = COUNTED(g_steps.sums.gaps), .k_min = g_steps.sums.k_min, .k_max = g_steps.sums.k_max};
    for (uint32_t k = 0; k <= O2N_PGATE_KMAX; k++) {
        c.by_k[k] = COUNTED(g_steps.sums.by_k[k]);
    }
    return c;
}

bool nvn_steps_on(void)
{
    return g_steps.on;
}

/* --- the gate's hook -------------------------------------------------------------------------- */

/* The calling thread is the gate's from now on. */
static void gate_thread_note(void)
{
    static uint32_t changes;
    const uint64_t me = tls_self(), was = __atomic_load_n(&g_gate.thread, __ATOMIC_ACQUIRE);
    if (was == me) {
        return;
    }
    __atomic_store_n(&g_gate.thread, me, __ATOMIC_RELEASE);
    if (changes++ < 4) {
        O2N_INFO("NVN: present gate: %s thread begins frame %lu (k %u)", was ? "another" : "its",
                 (unsigned long)g_gate.frames.frames + 1, COUNTED(g_nvn_gate.k));
    }
}

/* Whether the frame that begins is shown, by the gate's own count, which also
   says how many frames the present of a shown one stands for. own_choice: the
   game would show it. */
static bool gate_shows(bool own_choice)
{
    note_leave(&g_gate.seen, 1);
    const uint32_t k = __atomic_load_n(&g_nvn_gate.k, __ATOMIC_ACQUIRE);
    const bool show = o2n_pgate_frame(&g_gate.frames, k, own_choice);
    if (show) {
        note_leave(&g_gate.group, g_gate.frames.last_group);
    }
    return show;
}

/* The hook. *reg: the byte with the game's own choice, replaced by ours. */
void o2n_nvn_present_gate(uint64_t *reg)
{
    gate_thread_note();
    /* The last frame may have been one of several steps. Those are all
       shown, and so is the one after, whether it is another of them or the
       game has left play: that one is paced by the fps limit. It ends no
       group. */
    const bool after_steps = steps_ended();
    if (after_steps) {
        o2n_pgate_restart(&g_gate.frames);
    }
    const bool show = after_steps || gate_shows((uint8_t)*reg);
    *reg = (*reg & ~0xFFull) | show;
    if (show && !thread_ticks(&g_gate.show_t0)) { /* up to its present: present_show_cpu */
        g_gate.show_t0 = 0;
    }
    __atomic_store_n(&g_gate.skip, !show, __ATOMIC_RELEASE);
    ft_gate(show, after_steps);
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
NvnGpuTime g_nvn_gpu_time = {.aim = 100};

/* What the game's controller does, as the line describes it, and what it was
   told so far. */
static struct {
    struct {
        uint64_t over, under; /* ns: it acts on frames above, below */
        uint32_t over_n, under_n;
        uint64_t harmless; /* ns that it does nothing for; 0: there is no line */
    } line;
    O2nSgtCount count;
    uint64_t hold_to; /* until a frame from this present on is timed */
} g_control;

/* So many thousandths of a refresh of the display, in ns. Always of a 60 Hz one:
   controllers and profiles are written for that. */
static uint64_t refresh_ns(uint32_t thousandths)
{
    const uint64_t whole = (1000000000u + 59u) / 60u;
    return whole * thousandths / 1000u;
}

static void gpu_time_use(const O2nNvnProfile *p)
{
    const O2nGameInfo *const gi = p->game;
    if (gi->has_scene_gpu_time && gi->scene_gpu_over_n && gi->scene_gpu_under_n) {
        g_control.line = (__typeof__(g_control.line)){
            .over = refresh_ns(gi->scene_gpu_over), .over_n = gi->scene_gpu_over_n,
            .under = refresh_ns(gi->scene_gpu_under), .under_n = gi->scene_gpu_under_n,
            .harmless = refresh_ns(gi->scene_gpu_hold)};
    }
    const uint32_t aim = p->scene.aim;
    g_nvn_gpu_time.aim = aim >= 50 && aim <= 100 ? aim : 100;
    __atomic_store_n(&g_nvn_gpu_time.fps, p->scene.fps, __ATOMIC_RELEASE); /* on: all of it is set */
}

/* The controller sees a frame of `of` that took ns. What it is told. */
static uint64_t control_told(uint64_t of, uint64_t ns)
{
    if (!g_control.line.harmless) {
        return ns;
    }
    const uint64_t told = of < g_control.hold_to ? g_control.line.harmless : ns;
    const int acts = o2n_sgt_step(&g_control.count, told, g_control.line.over, g_control.line.under,
                                  g_control.line.over_n, g_control.line.under_n);
    if (acts >= 0) {
        /* The frame in the making may still have the old size: so from the
           present after the next one. */
        g_control.hold_to = __atomic_load_n(&g_nvn_gpu_time.next, __ATOMIC_ACQUIRE) + 1;
        COUNT(g_nvn_gpu_time.holds[acts], 1);
    }
    return told;
}

/* The hook. *reg: the GPU time the game measured, replaced by the presenter's
   once that has one. */
void o2n_nvn_scene_gpu_time(uint64_t *reg)
{
    if (!__atomic_load_n(&g_nvn_gpu_time.fps, __ATOMIC_ACQUIRE)) {
        return;
    }
    const uint64_t of = __atomic_load_n(&g_nvn_gpu_time.of, __ATOMIC_ACQUIRE);
    const uint64_t ns = __atomic_load_n(&g_nvn_gpu_time.ns, __ATOMIC_ACQUIRE);
    if (ns) {
        COUNT(g_nvn_gpu_time.reads, 1);
        *reg = control_told(of, ns);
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
NvnLive g_nvn_live;
static O2nLiveSize g_live_ctl; /* the presenting thread's */

/* Where the profile's code finds the size. */
uint64_t o2n_nvn_live_addr(void)
{
    return (uint64_t)(uintptr_t)&g_nvn_live.size;
}

static void live_use(const O2nNvnProfile *p)
{
    if (!p->live.on) {
        return;
    }
    /* One that stays has nowhere to go: its floor is where it starts. */
    const O2nLiveDim largest = {p->live.w, p->live.h}, floor = {p->live.floor_w, p->live.floor_h};
    const O2nLiveDim step = {p->game->scene_step_w, p->game->scene_step_h};
    o2n_live_init(&g_live_ctl, largest, p->scene.fps ? floor : largest, step);
    __atomic_store_n(&g_nvn_live.size, o2n_live_size(&g_live_ctl), __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_live.on, g_live_ctl.steps != 0, __ATOMIC_RELEASE);
}

/* The size steps, down or up, as frame times of ns say. */
static void live_moves(bool down, uint64_t ns)
{
    const uint64_t size = o2n_live_size(&g_live_ctl);
    __atomic_store_n(&g_nvn_live.size, size, __ATOMIC_RELEASE);
    const uint64_t times = COUNT(g_nvn_live.moves[!down], 1);
    if (log_due(times, 8)) {
        const unsigned long tenths = (unsigned long)(ns / 100000u); /* of a ms */
        O2N_INFO("NVN: the live scene size goes %s to %ux%u (time %u): the GPU took %lu.%lu ms "
                 "for a frame, counted for a display of 60 Hz",
                 down ? "down" : "up", (unsigned)(uint32_t)size, (unsigned)(size >> 32),
                 (unsigned)times, tenths / 10, tenths % 10);
    }
}

/* At each present: one step if the GPU time says so. */
static void live_step(void)
{
    if (!__atomic_load_n(&g_nvn_live.on, __ATOMIC_ACQUIRE)) {
        return;
    }
    const uint64_t of = __atomic_load_n(&g_nvn_gpu_time.of, __ATOMIC_ACQUIRE);
    const uint64_t ns = __atomic_load_n(&g_nvn_gpu_time.ns, __ATOMIC_ACQUIRE);
    /* A change now is for the frame after this present. Before that one's
       present come those that are queued and this one, all of the old
       size. */
    const uint64_t first =
        __atomic_load_n(&g_nvn_gpu_time.next, __ATOMIC_ACQUIRE) + NVN_POST_PRESENTS_AHEAD + 2u;
    const uint32_t was = g_live_ctl.at;
    if (o2n_live_note(&g_live_ctl, ns, refresh_ns(1000), of, first)) {
        live_moves(g_live_ctl.at > was, ns);
    }
}
