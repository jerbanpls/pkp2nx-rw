/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- presents --------------------------------------------------------------------------------------- */

/* Whether something else holds this frame to the limit already: the present
   gate, whose k is chosen for it, and frames of several steps, both by how
   long nvn_dk.c present_frame keeps them on the display; and with
   gpu_present_wait = game a present interval that is slow enough at 60 Hz.
   There the game waits for its window texture, and a sleep here would count
   as its own work if it picks its frame rate by that. */
static bool present_held(int32_t interval, uint32_t fps)
{
    if ((g_fs_on || g_pg_on) && __atomic_exchange_n(&g_pg_seen, 0u, __ATOMIC_ACQ_REL)) {
        return true;
    }
    return g_nvn_present_game && interval > 0 && (uint64_t)interval * fps >= 60u &&
           __atomic_load_n(&g_nvn_post.on, __ATOMIC_ACQUIRE);
}

/* fps_limit: the presenting thread sleeps until its place in a fixed schedule
   before it hands the present over. Not the service thread, which all game
   threads need. */
static void present_limit(int32_t interval)
{
    static O2nFpsLimit pace;
    const uint32_t fps = g_o2n_gfx.fps_limit;
    if (!fps || present_held(interval, fps)) {
        return;
    }
    if (!pace.interval) {
        pace.interval = armGetSystemTickFreq() / fps;
        O2N_INFO("NVN: fps_limit: at most %u frames a second", fps);
    }
    const uint64_t early = o2n_fps_limit_wait(&pace, armGetSystemTick());
    if (early) {
        svcSleepThread((int64_t)armTicksToNs(early));
        COUNT(g_o2n_gfx.limit_ticks, early);
    }
}

/* present_pacing: a present that has to wait for a swapchain image was ready
   too early, and so was the input its frame used. So the presenting thread
   sleeps after a present, and the game's next frame begins later. How long is
   up to o2n_pace_step (o2n/fpsblock.h), from the image waits, which it learns
   up to two presents late, and from presents that came too late. */
static bool g_pace_on; /* gpu setting present_pacing */

bool o2n_nvn_present_pacing(void)
{
    return g_pace_on;
}

void o2n_nvn_set_present_pacing(bool wanted)
{
    g_pace_on = wanted;
}

/* The present now, of frames that are `period` us long: whether it came too
   late. More than two frames since the last present is no late frame: something
   else was going on, and what was seen before says nothing now. */
static bool pace_late(O2nPace *pace, uint32_t period)
{
    static uint64_t last;
    const uint64_t now = armGetSystemTick(), before = last;
    last = now;
    const uint64_t gap = before ? armTicksToNs(now - before) / 1000u : 0;
    if (gap > 2ull * period) {
        o2n_pace_restart(pace);
        return false;
    }
    return gap > period + period / 4u;
}

/* Whether there was a new wait for a swapchain image, and how long, in us. */
static bool pace_image_wait(uint64_t *us)
{
    static uint32_t seen;
    const uint32_t waits = __atomic_load_n(&g_o2n_gfx.acq_seq, __ATOMIC_ACQUIRE);
    *us = 0;
    if (waits == seen) {
        return false;
    }
    seen = waits;
    *us = armTicksToNs(__atomic_load_n(&g_o2n_gfx.acq_wait, __ATOMIC_RELAXED)) / 1000u;
    return true;
}

static void present_pace(void)
{
    static O2nPace pace;
    if (!g_pace_on) {
        return;
    }
    const uint32_t limit = g_o2n_gfx.fps_limit, period = 1000000u / (limit ? limit : 60u);
    const bool late = pace_late(&pace, period);
    uint64_t waited;
    const bool news = pace_image_wait(&waited);
    const uint32_t us = o2n_pace_step(&pace, news, waited, late, period);
    __atomic_store_n(&g_o2n_gfx.pace_now_us, us, __ATOMIC_RELAXED);
    __atomic_store_n(&g_o2n_gfx.pace_backoffs, pace.backoffs, __ATOMIC_RELAXED);
    if (!us) {
        return;
    }
    const uint64_t from = armGetSystemTick();
    svcSleepThread((int64_t)us * 1000);
    const uint64_t took = armGetSystemTick() - from;
    COUNT(g_o2n_gfx.pace_ticks, took);
    COUNT(g_o2n_gfx.pace_presents, 1u);
    COUNT(g_o2n_gfx.limit_ticks, took); /* like it, not a part of the frame's work */
}

/* The presenting thread's CPU time since its last present, and since its
   shown frame began: for the frame pacing report. If it is about as long as
   the frame, this thread is what limits the frame rate. */
static void present_cpu_note(void)
{
    static uint64_t last, last_tid;
    uint64_t cpu = 0, tid = 0;
    if (!thread_ticks(&cpu) || R_FAILED(svcGetThreadId(&tid, CUR_THREAD_HANDLE))) {
        return;
    }
    if (tid == last_tid && cpu >= last) {
        COUNT(g_o2n_gfx.present_cpu, cpu - last);
    }
    last = cpu;
    last_tid = tid;
    if (g_pg_show_t0 && pgate_mine()) {
        if (cpu >= g_pg_show_t0) {
            COUNT(g_o2n_gfx.present_show_cpu, cpu - g_pg_show_t0);
        }
        g_pg_show_t0 = 0;
    }
}

static uint64_t pair(int32_t lo, int32_t hi)
{
    return (uint32_t)lo | (uint64_t)(uint32_t)hi << 32;
}

/* Which thread presents: for the freeze samples (stall.c; its id now and then,
   as it can change) and for the timing of its kernel calls (gate.c). */
static void presenter_note(NvnWin *w)
{
    uint64_t tid = 0;
    const bool due = w->presents % 256 == 0;
    w->presents++;
    if (due && R_SUCCEEDED(svcGetThreadId(&tid, CUR_THREAD_HANDLE))) {
        __atomic_store_n(&g_o2n_gfx.present_tid, tid, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_o2n_frame_tls, tls_self(), __ATOMIC_RELAXED);
    present_cpu_note();
}

/* How long the display shall hold this present (NVN_PRESENT_PACK). */
static uint64_t present_hold(void)
{
    if (pgate_mine()) {
        /* Hidden frames do not present; if one does, it is over now. */
        __atomic_store_n(&g_pg_skip, 0u, __ATOMIC_RELEASE);
    }
    const uint64_t by_gate = nvn_pgate_group();
    const uint32_t steps = steps_take();
    if (g_fs_on) {
        COUNT(g_fs_presents, 1u);
    }
    /* A frame of several steps: as long as fps_limit asks for, whatever the
       gate said. */
    return steps ? NVN_PRESENT_PACK(g_fs.k_min, steps) : by_gate;
}

static void nvnQueuePresentTexture(NvnQueue *q, NvnWin *w, int idx)
{
    FIRST("nvnQueuePresentTexture");
    NvnCall c = {.op = NC_PRESENT, .a = {queue_slot(q), w->slot}};
    const NvnWinHost *const h = win_host(w);
    if (!c.a[0] || !h) {
        return;
    }
    ft_ev(FT_PRESENT, 0, 0);
    presenter_note(w);

    /* All that belongs to this present is read now, as the console does:
       queued, it may run when the game has changed it for the next frame. */
    const int32_t interval = h->interval;
    c.a[2] = pair(idx, interval);
    present_limit(interval);
    live_step();
    c.a[3] = present_hold();
    c.a[4] = pair(h->crop[0], h->crop[1]);
    c.a[5] = pair(h->crop[2], h->crop[3]);
    present_room();
    post_or_run(&c, NULL, 0, 3);
    present_pace();
}
