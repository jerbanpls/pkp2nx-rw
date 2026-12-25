/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* What each shown frame cost, for those who act on it: the scene GPU time a
   resolution controller reads, the figures of the present gate, and the log's
   report of long frames, from marks and counters the CPU reads back some
   presents later. Then the graphics part of the stall report. */

static uint64_t max_u64(uint64_t a, uint64_t b)
{
    return a > b ? a : b;
}

/* What a resolution controller is told of a shown frame (or, with the present
   gate, of its group): its load, as time in a 60 Hz refresh, so that a frame
   that needs all of the rate aimed for reads as a full refresh.
     The load is the GPU's time and a rest. Games wait for the GPU in every
   frame, so their own work and the replay come on top of its time, and by the
   GPU alone a scene would keep its full size while frames are late. The rest
   can be seen only when a frame is late: then all of took_us (present to
   present without the fps_limit sleep and the waits for the display) was
   work. It counts up to half a budget, or one slow frame would shrink the
   scene to nothing. Frames in time wait for the display and tell nothing, and
   the rest fades by 1/32 with each (half in about 22 frames); slower, and one
   late frame every few seconds would keep the scene small.
     More than three budgets is a hitch, from loading or new shaders, and
   changes nothing. */
static uint64_t g_sgt_rest_us;

/* The rest after a frame of the budget: up to a quarter of the way to what a
   late one shows of it, down with one in time. */
static uint64_t sgt_rest(uint64_t rest, uint64_t budget_us, uint64_t gpu_us, uint64_t took_us)
{
    if (took_us <= budget_us + budget_us / 16) {
        return rest - (rest + 31) / 32;
    }
    g_sgt.now.late++;
    const uint64_t shown = took_us > gpu_us ? took_us - gpu_us : 0, most = budget_us / 2;
    return (3 * rest + (shown < most ? shown : most) + 3) / 4;
}

/* What a shown frame cost, in microseconds. */
typedef struct {
    uint64_t gpu;  /* on the GPU, 0: not known yet */
    uint64_t work; /* from present to present, less what it waited */
} SceneCost;

/* A load as the controllers read it: ns of a 60 Hz refresh, with the aim taken
   for all of it. The divisions round down, so their order is part of the
   result. */
static uint64_t sgt_figure(uint64_t load_us, uint32_t fps)
{
    return load_us * 1000u * fps / 60u * 100u / g_nvn_gpu_time.aim;
}

/* The figure of frame no goes out before the number: a hook that sees the
   number finds this figure, or a newer one. */
static void sgt_hand_over(uint64_t no, uint64_t figure)
{
    __atomic_store_n(&g_nvn_gpu_time.ns, figure, __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_gpu_time.of, no, __ATOMIC_RELEASE);
}

static void sgt_start_log(uint64_t gpu_us, uint32_t fps, uint64_t figure)
{
    O2N_INFO("NVN: scene GPU time: each shown frame's GPU time goes to the %s resolution "
             "controller now. The first is %lu.%lu ms, where fps_limit %u leaves %lu.%lu ms, "
             "and is passed on as %lu.%lu ms of a 60 Hz refresh",
             g_nvn_live.on ? "runtime's" : "game's", TENTHS(gpu_us / 100), fps,
             TENTHS(1000000u / fps / 100), TENTHS(figure / 100000));
}

/* Shown frame no was timed. */
static void sgt_frame(uint64_t no, SceneCost cost)
{
    const uint32_t fps = sgt_fps_now();
    if (!fps || !cost.gpu) {
        return;
    }
    const uint64_t budget_us = 1000000u / fps;
    if (max_u64(cost.gpu, cost.work) > 3 * budget_us) {
        g_sgt.now.hitches++;
        return;
    }
    g_sgt_rest_us = sgt_rest(g_sgt_rest_us, budget_us, cost.gpu, cost.work);
    const uint64_t figure = sgt_figure(cost.gpu + g_sgt_rest_us, fps);
    sgt_hand_over(no, figure);
    g_sgt.now.n++;
    g_sgt.now.sum_us += cost.gpu;
    g_sgt.now.max_us = max_u64(g_sgt.now.max_us, cost.gpu);
    g_sgt.now.rest_us += g_sgt_rest_us;
    static bool started;
    if (!started) {
        started = true;
        sgt_start_log(cost.gpu, fps, figure);
    }
}

/* --- the present gate: 1 frame in how many is shown (service thread) --------
   Where the settings leave that open, o2n/pgate.h decides it from what the
   groups shown so far took and needed. */

/* A shown frame, in microseconds. */
typedef struct {
    uint64_t took;  /* since the shown frame before */
    uint64_t gpu;   /* 0: not known */
    uint64_t cpu;   /* the presenting thread */
    uint64_t alone; /* the part of that in the shown frame itself, 0: not known */
    uint64_t replay;
} GateFrame;

/* What a group needed, and what one with a frame less would have; 0 when the
   GPU's part is not known. */
typedef struct {
    uint64_t now, fewer;
} GateNeed;

/* Every frame of a group takes a step of the game on the presenting thread, so
   the smaller group saves one step there; the GPU and the replay do next to
   nothing for a frame not shown. */
static GateNeed pgate_need(uint32_t group, const GateFrame *f)
{
    if (!f->gpu) {
        return (GateNeed){0};
    }
    const uint64_t other = max_u64(f->gpu, f->replay);
    GateNeed need = {.now = max_u64(f->cpu, other)};
    need.fewer = need.now;
    if (group >= 2 && f->alone && f->alone <= f->cpu) {
        const uint64_t step = (f->cpu - f->alone) / (group - 1u);
        need.fewer = max_u64(f->alone + step * (group - 2u), other);
    }
    return need;
}

/* The first changes only: a controller that swings would fill the log. */
static void pgate_change_log(uint32_t was, uint32_t group, const GateFrame *f)
{
    enum { CHANGES_TOLD = 16 };
    static uint32_t changes;
    if (changes == CHANGES_TOLD) {
        return;
    }
    changes++;
    O2N_INFO("NVN: present gate: from 1 frame in %u shown to 1 in %u. A shown frame took "
             "%lu.%lu ms, for %u refresh(es): %lu.%lu ms on the GPU (0: not known), %lu.%lu "
             "ms on the presenting thread, %lu.%lu ms of replay",
             was, g_pg.ctl.k, TENTHS(f->took / 100), group, TENTHS(f->gpu / 100),
             TENTHS(f->cpu / 100), TENTHS(f->replay / 100));
}

/* The frame that ended a group of that many. */
static void pgate_note(uint32_t group, const GateFrame *f)
{
    if (!g_pg.ready) {
        o2n_pgate_ctl_init(&g_pg.ctl, g_o2n_gfx.fps_limit, g_nvn_gate.k_max);
        g_pg.ready = true;
    }
    g_pg.groups[group < O2N_PGATE_KMAX ? group : O2N_PGATE_KMAX]++;
    const GateNeed need = pgate_need(group, f);
    const uint32_t was = g_pg.ctl.k;
    const uint32_t k =
        o2n_pgate_ctl_note_fewer(&g_pg.ctl, group, f->took, need.now, need.fewer);
    if (k != was) {
        __atomic_store_n(&g_nvn_gate.k, k, __ATOMIC_RELEASE); /* game threads read it */
        pgate_change_log(was, group, f);
    }
}

/* Adds each probe's hits between two presents to sums and, if wanted, 1 to
   the frames of those that had any. */
static void probes_add(uint64_t *sums, uint32_t *frames, const FpFrame *from, const FpFrame *to)
{
    for (uint32_t slot = 0; slot < O2N_PROBE_SLOTS; slot++) {
        const uint32_t hits = to->probe[slot] - from->probe[slot];
        sums[slot] += hits;
        if (frames && hits) {
            frames[slot]++;
        }
    }
}

/* The probes hit in long frame b and a few frames before it, if the ring has
   them (else from a on, the frame before): what made it long may have happened
   just earlier. */
static void fp_long_frame_probes_log(const FpFrame *a, const FpFrame *b)
{
    const FpFrame *from = fp_frame(b->no - FP_PROBE_BACK);
    if (b->no <= FP_PROBE_BACK || !from->valid || from->no != b->no - FP_PROBE_BACK) {
        from = a;
    }
    uint64_t probes[O2N_PROBE_SLOTS] = {0};
    char hits[640];
    probes_add(probes, NULL, from, b);
    fp_probe_list(probes, NULL, hits, sizeof(hits));
    if (hits[0]) {
        O2N_INFO_LONG("frame pacing: frame %lu: in this frame and %lu before it these probes were "
                      "hit: %s",
                      UL(b->no), UL(b->no - from->no - 1), hits);
    }
}

/* The ns of all service calls in d, the totals between two presents. */
static uint64_t fp_service_ns(const uint64_t *d)
{
    uint64_t ns = 0;
    for (const uint64_t *op = &d[TOT_NC]; op < &d[TOT_NC + NC_OPS]; op++) {
        ns += *op;
    }
    return ns;
}

/* The lines of a long frame: b, after a, with d the totals between their
   presents. busy is its GPU ticks if they could be read. */
static void fp_long_frame_log(const FpFrame *a, const FpFrame *b, const uint64_t *d, bool read,
                              uint64_t busy, uint32_t timed)
{
    const unsigned long r = UL(b->no);
    const uint64_t *op_ns = &d[TOT_NC];
    uint32_t top;
    fp_top_ops(op_ns, &top, 1);
    O2N_INFO("frame pacing: frame %lu took %lu ms: GPU time %s%lu.%lu %s (from %u timed submits), "
             "the service thread %lu ms, for the most part at %s (%lu ms), and the present %lu ms",
             r, UL(fp_ms(b->tick - a->tick)), read ? "" : "unread ",
             TENTHS(read ? gpu_ms10(busy, 1) : 0), g_fp.tpm ? "ms" : "kticks", timed,
             UL(fp_service_ns(d) / 1000000u), call_name(top, "none"),
             UL(top < NC_OPS ? op_ns[top] / 1000000u : 0), UL(op_ns[NC_PRESENT] / 1000000u));
    O2N_INFO_LONG("frame pacing: frame %lu: the game's threads waited %lu ms for service calls "
                  "(%lu ms for one) and %lu ms for the GPU or the display; %lu GPU blocks were "
                  "mapped; lazy memory had %lu faults, %lu reclaim pauses, %lu starvation relief "
                  "pauses and %lu compressed chunks to bring back (%lu ms)",
                  r, UL(fp_ms(d[TOT_WAIT_RPC])), UL(fp_ms(b->wait_max)), UL(fp_ms(d[TOT_WAIT_GPU])),
                  UL(d[TOT_BLOCKS]), UL(d[TOT_FAULTS]), UL(d[TOT_PAUSES]), UL(d[TOT_RELIEF]),
                  UL(d[TOT_ZBACK]), UL(d[TOT_ZBACK_NS] / 1000000u));
    O2N_INFO_LONG("frame pacing: frame %lu, to uptime %lu ms: the service thread was %lu ms "
                  "without a swapchain image, %lu ms in dkQueuePresentImage and %lu ms without "
                  "command memory; reclaim paused threads for %lu ms, the fps_limit sleep took "
                  "%lu ms, and %lu RomFS reads %lu ms",
                  r, UL(fp_ms(b->tick)), UL(fp_ms(d[TOT_ACQUIRE])), UL(fp_ms(d[TOT_QPRESENT])),
                  UL(fp_ms(d[TOT_RINGWAIT])), UL(d[TOT_PAUSE_NS] / 1000000u),
                  UL(fp_ms(d[TOT_LIMIT])), UL(d[TOT_ROMFS_READS]), UL(fp_ms(d[TOT_ROMFS])));
    if (b->ipc.ticks) {
        O2N_INFO("frame pacing: frame %lu: a game thread waited up to %lu.%lu ms for one service "
                 "request (%s, command %u)",
                 r, TENTHS(ms10(b->ipc.ticks, 1)), o2n_ipc_name_of(b->ipc.handle).text,
                 (unsigned)b->ipc.cmd);
    }
    /* A frame can be long with the GPU, the service thread and the memory all
       quiet: then it is in the game's threads. */
    char line[O2N_LOG_LINE_MAX];
    Text t = text_in(line, sizeof(line));
    text_add(&t, "frame pacing: frame %lu: what the threads that led the last report ran in it (id "
                 "ms):",
             r);
    uint32_t listed = 0;
    for (uint32_t i = 0; i < FP_BUSIEST; i++) {
        const O2nTopItem *const thread = busiest(i);
        if (thread && a->topc[i] && b->topc[i] >= a->topc[i]) {
            text_add(&t, "%s %lu %lu", listed++ ? "," : "", UL(thread->id),
                     UL(fp_ms(b->topc[i] - a->topc[i])));
        }
    }
    if (listed) {
        O2N_INFO("%s", line);
    }
    O2N_INFO("frame pacing: frame %lu: it saw the start of %lu urgent memory passes, %lu of them "
             "because a map failed or a thread was out of memory",
             r, UL(d[TOT_URGENT]), UL(d[TOT_URGENT_WAITED]));
    if (g_serial.mode) {
        O2N_INFO("frame pacing: frame %lu: gpu_serialize made %lu waits (%lu ms) for queues with "
                 "work since the wait before and %lu (%lu ms) for queues without; %lu queues were "
                 "passed over, as they wait for an event",
                 r, UL(d[TOT_SER_SENT_N]), UL(fp_ms(d[TOT_SER_SENT])), UL(d[TOT_SER_IDLE_N]),
                 UL(fp_ms(d[TOT_SER_IDLE])), UL(d[TOT_SER_SKIPS]));
    }
    O2N_INFO("frame pacing: frame %lu: it loaded %lu shaders in %lu ms (reading the pack took %lu "
             "ms of that) and made %lu GPU blocks in %lu ms",
             r, UL(d[TOT_LOAD_N]), UL(fp_ms(d[TOT_LOAD])), UL(fp_ms(d[TOT_LOAD_READ])),
             UL(d[TOT_BLOCKS]), UL(fp_ms(d[TOT_BLOCK_TICKS])));
    O2N_INFO_LONG("frame pacing: frame %lu: %lu SVC calls of the game (among them ArbitrateLock "
                  "%lu, ArbitrateUnlock %lu, WaitForAddress %lu, SignalToAddress %lu, SleepThread "
                  "%lu); %lu recordings ended with %lu KiB of records; %lu calls of its memory "
                  "callbacks (%lu for command memory, %lu for control memory) took %lu ms, all "
                  "threads together, the longest %lu ms",
                  r, UL(d[TOT_SVC_ALL]), UL(d[TOT_SVC]), UL(d[TOT_SVC + 1]), UL(d[TOT_SVC + 2]),
                  UL(d[TOT_SVC + 3]), UL(d[TOT_SVC + 4]), UL(d[TOT_RECS]),
                  UL(d[TOT_REC_BYTES] >> 10), UL(d[TOT_CB_CMD] + d[TOT_CB_CTL]),
                  UL(d[TOT_CB_CMD]), UL(d[TOT_CB_CTL]), UL(fp_ms(d[TOT_CB_TICKS])),
                  UL(fp_ms(b->cb_max)));
    fp_long_frame_probes_log(a, b);
}

/* A frame's GPU time. */
typedef struct {
    uint64_t busy, first, end; /* GPU ticks */
    uint32_t timed;            /* submits */
    bool read;                 /* the GPU had written all of it */
} FpGpu;

static uint32_t cut_to_u32(uint64_t v)
{
    return v < UINT32_MAX ? (uint32_t)v : UINT32_MAX;
}

/* The frame trace: did a traced frame wait for the GPU? Its GPU time, and how
   long ago its present was; an event holds two 32-bit numbers. */
static void fp_trace_frame(const FpFrame *f, uint64_t busy)
{
    if (nvn_ft_active()) {
        const uint64_t ago_ns = armTicksToNs(armGetSystemTick() - f->tick);
        nvn_ft_service(NVN_FT_SV_FRAME, cut_to_u32(fp_gpu_us(busy)), cut_to_u32(ago_ns / 1000u));
    }
}

/* Reads the marks of frame b into the pass table and the window's gaps. */
static void fp_read_marks(const FpFrame *b, FpGpu *g)
{
    static uint64_t ts[FP_MARKS_DIAG], values[O2N_PT_CTRS][FP_MARKS_DIAG];
    const uint32_t n = b->marks;
    const uint64_t *counters[O2N_PT_CTRS];
    /* The counters count if the GPU wrote them up to the last mark; frames
       without pass timestamps have none. */
    bool counted = n != 0 && g_fp.reports == FP_REPORTS;
    for (uint32_t c = 0; c < O2N_PT_CTRS; c++) {
        counters[c] = values[c];
        counted = counted && g_fp.marks.cpu[fp_marks_at(b->no, c + 1) + n - 1].ts != 0;
    }
    marks_copy(ts, &g_fp.marks, fp_marks_at(b->no, 0), n, true);
    for (uint32_t c = 0; counted && c < O2N_PT_CTRS; c++) {
        marks_copy(values[c], &g_fp.marks, fp_marks_at(b->no, c + 1), n, false);
    }
    FpWindow *w = &g_fp.w;
    const O2nPassStamps stamps = {.n = n,
                                  .ts = ts,
                                  .kind = b->mark_kind,
                                  .pass = b->mark_set,
                                  .from = b->mark_from,
                                  .ctr = counted ? counters : NULL};
    O2nPassTime time;
    g->read = o2n_pt_charge(&g_passes, &stamps, &time);
    g->busy = time.busy;
    g->end = time.end;
    g->timed = time.submits;
    if (!g->read || !g->timed) {
        w->late++; /* the next frame's number does not follow gap_r then */
        return;
    }
    const O2nPassGaps gaps = o2n_pt_gaps(&stamps);
    g->first = gaps.first;
    w->gap_n++;
    w->gap_split += gaps.split;
    w->gap_split_un += gaps.split_unshown;
    w->gap_submit += gaps.late;
    if (g_fp.gap_r && g_fp.gap_r + 1 == b->no && g_fp.gap_end && g->first >= g_fp.gap_end) {
        w->edge_n++;
        w->gap_edge += g->first - g_fp.gap_end;
    }
    g_fp.gap_r = b->no;
    g_fp.gap_end = g->end;
    const uint32_t with = fp_detailed(b->no) ? 1 : 0;
    w->with_frames[with]++;
    w->with_busy[with] += g->busy;
    w->busy += g->busy;
    if (!w->gpu0) {
        w->gpu0 = g->end;
        w->tick0 = b->tick;
    }
    w->gpu1 = g->end;
    w->tick1 = b->tick;
    const int64_t behind = (int64_t)o2n_gpu_ticks_to_ns(g->end) - (int64_t)armTicksToNs(b->tick);
    const bool first = !w->behind.frames++;
    w->behind.least = first || behind < w->behind.least ? behind : w->behind.least;
    w->behind.most = first || behind > w->behind.most ? behind : w->behind.most;
    fp_trace_frame(b, g->busy);
}

/* The summary, once the window has at least that many frames. The background
   comes in the middle of a window: with a line that says so. */
static void fp_sum_up(uint64_t least, bool background)
{
    const uint64_t frames = g_fp.w.frames;
    if (frames < least) {
        return;
    }
    if (background) {
        O2N_INFO("frame pacing: as the game went to the background, here is the summary of the "
                 "%lu frames since the last",
                 UL(frames));
    }
    fp_window_end();
}

/* Shown frame b for the resolution controller, with its GPU time if it was
   read. A frame that filled its marks (!whole) lost the later ones, so that
   time is not all of it. */
static void fp_scene_time(const FpFrame *b, const uint64_t *d, uint64_t took, uint64_t gpu_us,
                          bool whole)
{
    if (!whole) {
        g_sgt.now.full++;
        return;
    }
    const uint64_t idle = d[TOT_LIMIT] + d[TOT_ACQUIRE] + d[TOT_QPRESENT];
    const uint64_t busy_ns = armTicksToNs(took > idle ? took - idle : 0);
    sgt_frame(b->no, (SceneCost){.gpu = gpu_us, .work = busy_ns / 1000u});
}

/* Frame b for the present gate, if it ended a group. One put together from the
   game's own steps did not: its times say nothing about k. */
static void fp_gate_group(const FpFrame *b, const uint64_t *d, uint64_t took_ns, uint64_t gpu_us)
{
    if (!b->group || b->steps) {
        return;
    }
    if (d[TOT_SCPU]) {
        g_fp.w.scpu += d[TOT_SCPU];
        g_fp.w.scpu_n++;
    }
    /* The replay: the service thread's calls without its waits. */
    const uint64_t service_us = fp_service_ns(d) / 1000u;
    const uint64_t wait_us =
        armTicksToNs(d[TOT_ACQUIRE] + d[TOT_RINGWAIT] + d[TOT_QPRESENT]) / 1000u;
    const GateFrame f = {
        .took = took_ns / 1000u,
        .gpu = gpu_us,
        .cpu = armTicksToNs(d[TOT_PCPU]) / 1000u,
        .alone = armTicksToNs(d[TOT_SCPU]) / 1000u,
        .replay = service_us > wait_us ? service_us - wait_us : 0,
    };
    pgate_note(b->group, &f);
}

/* Frame b, with d the totals since the present before, goes into the window's
   sums and the frame times of the run. */
static void fp_count(const FpFrame *a, const FpFrame *b, const uint64_t *d, uint64_t took,
                     uint64_t ms)
{
    FpWindow *w = &g_fp.w;
    for (uint32_t i = 0; i < TOT_COUNT; i++) {
        w->tot[i] += d[i];
    }
    probes_add(w->probe, w->probe_frames, a, b);
    w->frames++;
    w->cpu += took;
    w->cb_max = max_u64(w->cb_max, b->cb_max);
    w->l2_frames += b->l2;
    w->cs_frames += b->cs;
    w->tb_frames += b->tb;
    w->hist[ms < 20 ? 0 : ms < 34 ? 1 : ms < 50 ? 2 : ms < 67 ? 3 : ms < 100 ? 4 : ms < 200 ? 5
                                                                                           : 6]++;
    o2n_ft_add(&w->ft, armTicksToNs(took));
    o2n_ft_add(&g_ft_all, armTicksToNs(took));
}

/* Frame r, FP_LAG presents after its own. */
static void fp_read(uint64_t r)
{
    const FpFrame *a = fp_frame(r - 1), *b = fp_frame(r);
    if (!a->valid || a->no != r - 1 || !b->valid || b->no != r) {
        return;
    }
    FpWindow *w = &g_fp.w;
    uint64_t d[TOT_COUNT];
    for (uint32_t i = 0; i < TOT_COUNT; i++) {
        d[i] = b->tot[i] - a->tot[i];
    }
    const uint64_t took = b->tick - a->tick, took_ns = armTicksToNs(took), ms = fp_ms(took);
    FpGpu gpu = {0};
    if (!w->frames && !w->pauses) {
        w->first = r;
    }
    if (ms < FP_PAUSE_MS) {
        fp_count(a, b, d, took, ms);
        fp_read_marks(b, &gpu);
    } else {
        w->pauses++;
        w->gpu0 = w->gpu1 = 0; /* the GPU's tick rate is measured from the next frame on */
    }
    const bool timed = gpu.read && gpu.timed, whole = b->marks + 2 <= g_fp.cap;
    const uint64_t gpu_us = timed && whole ? fp_gpu_us(gpu.busy) : 0;
    if (g_nvn_gpu_time.fps && timed) {
        fp_scene_time(b, d, took, gpu_us, whole);
    }
    fp_gate_group(b, d, took_ns, gpu_us);
    if (ms >= FP_HITCH_MS && w->hitches < FP_HITCH_LINES && log_keeps(O2N_LOG_INFO)) {
        w->hitches++;
        fp_long_frame_log(a, b, d, gpu.read, gpu.busy, gpu.timed);
    }
    fp_sum_up(FP_WINDOW, false);
}

/* All the totals as they are now. */
static void fp_totals(uint64_t t[TOT_COUNT])
{
    t[TOT_WAIT_GPU] = __atomic_load_n(&g_nvn_waited.ticks[0], __ATOMIC_RELAXED);
    t[TOT_WAIT_RPC] = __atomic_load_n(&g_nvn_waited.ticks[1], __ATOMIC_RELAXED);
    t[TOT_FAULTS] = __atomic_load_n(&g_o2n_commit.faults, __ATOMIC_RELAXED);
    t[TOT_BLOCKS] = g_nvn_blocks_made;
    t[TOT_BLOCK_TICKS] = g_blk_ticks;
    t[TOT_PAUSES] = o2n_reclaim_count(O2N_RECLAIM_PAUSES);
    t[TOT_PAUSE_NS] = o2n_reclaim_count(O2N_RECLAIM_PAUSE_NS);
    t[TOT_URGENT] = o2n_reclaim_count(O2N_RECLAIM_URGENT);
    t[TOT_URGENT_WAITED] = o2n_reclaim_count(O2N_RECLAIM_WAITED);
    o2n_zram_back_totals(&t[TOT_ZBACK], &t[TOT_ZBACK_NS]);
    t[TOT_RELIEF] = o2n_stall_relief_pauses();
    t[TOT_ACQUIRE] = g_pres.waited.image;
    t[TOT_QPRESENT] = g_pres.waited.show;
    t[TOT_RINGWAIT] = g_ring_use.waited;
    t[TOT_PRING] = g_pres.waited.ring;
    t[TOT_RING] = g_ring_use.slices;
    t[TOT_ROMFS] = __atomic_load_n(&g_o2n_romfs.ticks, __ATOMIC_RELAXED);
    t[TOT_ROMFS_READS] = __atomic_load_n(&g_o2n_romfs.reads, __ATOMIC_RELAXED);
    t[TOT_LIMIT] = __atomic_load_n(&g_o2n_gfx.limit_ticks, __ATOMIC_RELAXED);
    t[TOT_SER_IDLE] = g_serial.waits[0].ticks;
    t[TOT_SER_SENT] = g_serial.waits[1].ticks;
    t[TOT_SER_IDLE_N] = g_serial.waits[0].n;
    t[TOT_SER_SENT_N] = g_serial.waits[1].n;
    t[TOT_SER_SKIPS] = g_serial.passed_by;
    t[TOT_PCPU] = __atomic_load_n(&g_o2n_gfx.present_cpu, __ATOMIC_RELAXED);
    t[TOT_SCPU] = __atomic_load_n(&g_o2n_gfx.present_show_cpu, __ATOMIC_RELAXED);
    t[TOT_WIN_N] = __atomic_load_n(&g_nvn_waited.windows, __ATOMIC_RELAXED);
    t[TOT_WIN_TICKS] = __atomic_load_n(&g_nvn_waited.window_ticks, __ATOMIC_RELAXED);
    t[TOT_PP_N] = g_pp.waited;
    t[TOT_PP_TICKS] = g_pp.ticks;
    t[TOT_LOAD] = g_loads.ticks;
    t[TOT_LOAD_READ] = g_loads.read_ticks;
    t[TOT_LOAD_N] = g_loads.n;
    const O2nNvnCbStats *s = &g_o2n_nvn_rec.stats;
    t[TOT_CB_CMD] = __atomic_load_n(&s->calls[O2N_NVN_OUT_OF_COMMAND_MEMORY], __ATOMIC_RELAXED);
    t[TOT_CB_CTL] = __atomic_load_n(&s->calls[O2N_NVN_OUT_OF_CONTROL_MEMORY], __ATOMIC_RELAXED);
    t[TOT_CB_TICKS] = __atomic_load_n(&s->ticks, __ATOMIC_RELAXED);
    t[TOT_RECS] = __atomic_load_n(&s->recordings, __ATOMIC_RELAXED);
    t[TOT_REC_BYTES] = __atomic_load_n(&s->bytes, __ATOMIC_RELAXED);
    t[TOT_SVC_ALL] = __atomic_load_n(&g_o2n_gate_stats.svc_calls, __ATOMIC_RELAXED);
    for (uint32_t i = 0; i < FP_SVC_KINDS; i++) {
        t[TOT_SVC + i] =
            __atomic_load_n(&g_o2n_gate_stats.svc_by_num[k_fp_svc[i]], __ATOMIC_RELAXED);
    }
    memcpy(&t[TOT_NC], g_nc_ns, sizeof(g_nc_ns));
}

/* The report's block, at the first present. Only the diagnostics setting has
   enough marks to need the large one, and the counters (fp_detailed). */
static bool fp_make(uint32_t qslot)
{
    const uint32_t cap = g_o2n_gfx.diagnostics ? FP_MARKS_DIAG : FP_MARKS;
    const uint32_t reports = g_o2n_gfx.diagnostics ? FP_REPORTS : 1;
    if (!marks_make(&g_fp.marks, reports * FP_RING * cap,
                    "NVN: frame pacing: there is no report, as there is no memory block for the "
                    "GPU timestamps")) {
        return false;
    }
    g_fp.cap = cap; /* for the run: the block has that size */
    g_fp.reports = reports;
    o2n_pt_init(&g_passes);
    O2N_INFO("NVN: frame pacing: measured on queue %u, with %s; every %u frames there is a "
             "summary, and a frame of %u ms or more has lines of its own (the first %u in each "
             "summary)",
             qslot,
             g_o2n_gfx.frame_timestamps
                 ? "GPU timestamps around each submit and at its render-target binds"
                 : "no GPU timestamps (GPU busy reads 0)",
             (unsigned)FP_WINDOW, (unsigned)FP_HITCH_MS, (unsigned)FP_HITCH_LINES);
    return true;
}

/* The longest time since the frame before, which game threads raise as they
   go. */
static uint64_t take_longest(uint64_t *ticks)
{
    return __atomic_exchange_n(ticks, 0, __ATOMIC_RELAXED);
}

/* Every probe's hits so far, 0 where there is no probe: the place in the ring
   still has an older frame's. */
static void fp_note_probes(uint32_t hits[O2N_PROBE_SLOTS])
{
    const uint32_t probes = o2n_probe_hits(hits, O2N_PROBE_SLOTS);
    memset(hits + probes, 0, (O2N_PROBE_SLOTS - probes) * sizeof(hits[0]));
}

/* Notes in f, on the CPU, the present at tick `now` that ends it. now was read
   first, so all totals reach at least up to it. */
static void fp_note_present(FpFrame *f, uint64_t now, uint32_t group, uint32_t steps)
{
    f->no = g_now.frame;
    f->tick = now;
    fp_totals(f->tot);
    f->wait_max = take_longest(&g_nvn_waited.longest);
    f->cb_max = take_longest(&g_o2n_nvn_rec.stats.ticks_max);
    f->ipc = o2n_gate_take_longest();
    for (uint32_t i = 0; i < FP_BUSIEST; i++) {
        const O2nTopItem *const thread = busiest(i);
        const bool known = thread && thread_ticks((Handle)thread->extra, &f->topc[i]);
        f->topc[i] = known ? f->topc[i] : 0;
    }
    fp_note_probes(f->probe);
    f->tb = g_target_barrier.on;
    f->cs = g_cs.option.on;
    f->l2 = g_barrier_l2.on;
    f->group = group;
    f->steps = steps;
}

/* The next frame begins: its place in the ring is emptied of the frame that
   had it. Only that one's marks are not 0 there: clearing all would be 86 KiB
   of uncached memory a frame with the diagnostics setting. */
static void fp_next_frame(void)
{
    g_now.frame++;
    __atomic_store_n(&g_nvn_gpu_time.next, g_now.frame, __ATOMIC_RELEASE);
    /* What it does before it binds targets (the game's report at the start of
       the GPU's work, its texture pool) is not the last pass's. A draw before
       a bind still goes to the bound targets (rt_cur). */
    g_now.cur = O2N_PT_NONE;
    ds_next_frame();
    FpFrame *const f = fp_frame(g_now.frame);
    const uint32_t used = f->marks < g_fp.cap ? f->marks : g_fp.cap;
    f->valid = false;
    f->no = g_now.frame;
    f->marks = f->others = 0;
    for (uint32_t report = 0; report < g_fp.reports; report++) {
        marks_clear(&g_fp.marks, fp_marks_at(f->no, report), used);
    }
}

/* A present of the game's: its frame ends here. group: the present gate's
   frames that end with it, 0 for none. */
static void fp_present(uint32_t qslot, uint32_t group, uint32_t steps)
{
    scene_frame_end();
    if (!g_fp.marks.cpu && !fp_make(qslot)) {
        return;
    }
    const NvnQueueHost *const q = &g_nvn.queues[qslot - 1];
    if (g_fp.queue != q) { /* the frames in the ring are another queue's */
        for (uint32_t i = 0; i < FP_RING; i++) {
            g_fp.ring[i].valid = false;
        }
        g_now.open = false;
        g_now.cur = O2N_PT_NONE;
        g_fp.queue = q;
    }
    FpFrame *const ended = fp_frame(g_now.frame);
    fp_note_present(ended, armGetSystemTick(), group, steps);
    ended->valid = true; /* it has all that fp_read wants */
    if (g_now.frame > FP_LAG) { /* the GPU is through with that one, as a rule */
        const uint64_t done = g_now.frame - FP_LAG;
        fp_read(done);
        oq_read(fp_frame(done));
    }
    fp_next_frame();
}

/* On the service thread, for o2n_nvn_left_foreground. */
static uint32_t fp_background(void *ctx)
{
    (void)ctx;
    fp_sum_up(FP_PARTIAL_MIN, true);
    return 0;
}

/* The game goes to the background: the summary of what there is, unless that
   is too little. Not 0: the service thread did not take it in wait_ms. */
uint32_t o2n_nvn_left_foreground(uint32_t wait_ms)
{
    return o2n_gfx_run(fp_background, NULL, wait_ms);
}

/* The last records of every queue, and where the GPU stands. */
static void stall_dump(void)
{
    enum { BACK = 120 };
    for (uint32_t i = 0; i < DIAG_QUEUES; i++) {
        const NvnQueueHost *q = &g_nvn.queues[i];
        if (q->q && q->records) {
            const uint64_t first = q->records > BACK ? q->records - BACK : 1;
            fr_dump(i, (FrRange){first, q->records, false},
                    "what was replayed last when the stall was noticed");
        }
    }
    fp_stall_where();
    rb_stall_where();
}

/* What the game asked of NVN since the report before. */
static void health_calls(void)
{
    char buf[200];
    Text t = text_in(buf, sizeof(buf));
    for (uint32_t op = 0; op < NC_OPS; op++) {
        const uint64_t more = grown(&g_nc_seen[op], g_nc_calls[op]);
        if (more && text_room(&t, 40)) {
            text_add(&t, " %s %lu", call_name(op, "?"), UL(more));
        }
    }
    O2N_INFO("stall: what the game asked of NVN after the previous report:%s",
             t.len ? buf : " none");
}

static void health_queue(uint32_t i)
{
    const NvnQueueHost *const q = &g_nvn.queues[i];
    QueueRing *const ring = &g_rings[i];
    uint32_t held = 0;
    for (uint32_t s = 0; s < ring->nslices; s++) {
        held += ring->slices[s].in_use && !fence_passed(&ring->slices[s].fence);
    }
    O2N_INFO("stall: NVN queue %u: %lu submits with %lu records and %lu draws; the GPU has not "
             "passed %u of its command slices; deko3d queue %s",
             i + 1, UL(q->submits), UL(q->records), UL(q->draws), held,
             dkQueueIsInErrorState(q->q) ? "IN ERROR STATE (GPU fault)" : "not in error");
}

/* The game's syncs that have a fence, and those the GPU has not come to. */
static void health_syncs(void)
{
    char names[200];
    uint32_t with = 0, ahead = 0;
    Text t = text_in(names, sizeof(names));
    for (uint32_t i = 0; i < NVN_MAX_SYNCS; i++) {
        NvnSyncHost *const s = &g_nvn.syncs[i];
        if (!s->used || s->state != 1) {
            continue;
        }
        with++;
        if (fence_passed(&s->fence)) {
            continue;
        }
        ahead++;
        if (text_room(&t, 12)) {
            text_add(&t, " %u", i + 1);
        }
    }
    O2N_INFO("stall: of the game's NVN syncs %u have a fence, and the GPU has not come to %u of "
             "these%s%s", with, ahead, ahead ? ":" : "", names);
}

/* The dump, once, when there was no present for 10 s: the report also comes at
   set times while the game runs well. */
static void health_dump(void)
{
    static bool dumped;
    const uint64_t last = dumped ? 0 : g_last_present.at;
    if (last && armTicksToNs(armGetSystemTick() - last) >= 10000000000ull) {
        dumped = true;
        stall_dump();
    }
}

static void health_device(void)
{
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        if (g_nvn.queues[i].q) {
            health_queue(i);
        }
    }
    health_syncs();
    O2N_INFO("stall: deko3d errors since the start: %u", g_dk_errors);
    health_dump();
    gpu_error_report(); /* a failed queue has a long report of its own: last */
}

/* The graphics part of the watchdog's report. */
uint32_t o2n_nvn_health(void *ctx)
{
    (void)ctx;
    health_calls();
    if (g_nvn.device_up) {
        health_device();
    } else {
        O2N_INFO("stall: NVN: the game has no deko3d device");
    }
    return 0;
}
