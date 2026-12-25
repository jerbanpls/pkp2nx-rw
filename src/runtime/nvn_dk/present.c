/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- the scene GPU time (game.ini scene_gpu_time): service thread -------- */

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
    g_sgt.late++;
    const uint64_t shown = took_us > gpu_us ? took_us - gpu_us : 0, most = budget_us / 2;
    return (3 * rest + (shown < most ? shown : most) + 3) / 4;
}

/* Frame r was on the GPU for gpu_us, and took took_us less what it waited. */
static void sgt_note(uint64_t r, uint64_t gpu_us, uint64_t took_us)
{
    const uint32_t fps = sgt_fps_now();
    if (!fps || !gpu_us) {
        return;
    }
    const uint64_t budget_us = 1000000u / fps;
    if ((gpu_us > took_us ? gpu_us : took_us) > 3 * budget_us) {
        g_sgt.hitches++;
        return;
    }
    g_sgt_rest_us = sgt_rest(g_sgt_rest_us, budget_us, gpu_us, took_us);
    const uint64_t load_us = gpu_us + g_sgt_rest_us;
    const uint64_t ns = load_us * 1000u * fps / 60u * 100u / g_nvn_gpu_time.aim;
    __atomic_store_n(&g_nvn_gpu_time.ns, ns, __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_gpu_time.of, r, __ATOMIC_RELEASE); /* after the figure it is of */
    g_sgt.n++;
    g_sgt.sum_us += gpu_us;
    g_sgt.max_us = max_u64(g_sgt.max_us, gpu_us);
    g_sgt.rest_us += g_sgt_rest_us;
    if (g_sgt.logged) {
        return;
    }
    g_sgt.logged = true;
    O2N_INFO("NVN: scene GPU time: each shown frame's GPU time goes to the %s resolution "
             "controller now. The first is %lu.%lu ms, where fps_limit %u leaves %lu.%lu ms, "
             "and is passed on as %lu.%lu ms of a 60 Hz refresh",
             g_nvn_live.on ? "runtime's" : "game's", TENTHS(gpu_us / 100), fps,
             TENTHS(budget_us / 100), TENTHS(ns / 100000));
}

/* --- the present gate's k (o2n/pgate.h): service thread ------------------- */

/* A shown frame, in microseconds. */
typedef struct {
    uint64_t took;  /* since the shown frame before */
    uint64_t gpu;   /* 0: not known */
    uint64_t cpu;   /* the presenting thread */
    uint64_t alone; /* the part of that in the shown frame itself, 0: not known */
    uint64_t replay;
} GateFrame;

/* The controller sees what a group of this many frames needs, and what one of
   a frame fewer would. Every frame of a group takes a step of the game on the
   presenting thread, so the smaller group saves one step there; the GPU and
   the replay do next to nothing for a frame not shown. */
static void pgate_note(uint32_t group, const GateFrame *f)
{
    if (!g_pg_ctl_up) {
        g_pg_ctl_up = true;
        o2n_pgate_ctl_init(&g_pg_ctl, g_o2n_gfx.fps_limit, g_nvn_gate.k_max);
    }
    const uint32_t at = group < O2N_PGATE_KMAX ? group : O2N_PGATE_KMAX;
    g_pg_groups[at]++;
    uint64_t need = 0, fewer = 0; /* unknown without the GPU's part */
    if (f->gpu) {
        need = max_u64(f->gpu, max_u64(f->cpu, f->replay));
        fewer = need;
        if (group >= 2 && f->alone && f->alone <= f->cpu) {
            const uint64_t step = (f->cpu - f->alone) / (group - 1u);
            fewer = max_u64(f->gpu, max_u64(f->alone + step * (group - 2u), f->replay));
        }
    }
    const uint32_t was = g_pg_ctl.k;
    const uint32_t k = o2n_pgate_ctl_note_fewer(&g_pg_ctl, group, f->took, need, fewer);
    if (k == was) {
        return;
    }
    __atomic_store_n(&g_nvn_gate.k, k, __ATOMIC_RELEASE);
    static uint32_t lines;
    if (lines < 16) {
        lines++;
        O2N_INFO("NVN: present gate: from 1 frame in %u shown to 1 in %u. A shown frame took "
                 "%lu.%lu ms, for %u refresh(es): %lu.%lu ms on the GPU (0: not known), %lu.%lu "
                 "ms on the presenting thread, %lu.%lu ms of replay",
                 was, k, TENTHS(f->took / 100), group, TENTHS(f->gpu / 100), TENTHS(f->cpu / 100),
                 TENTHS(f->replay / 100));
    }
}

/* The lines of a long frame: b, after a, with d the totals between their
   presents. busy is its GPU ticks if they could be read. */
static void fp_long_frame_log(const FpFrame *a, const FpFrame *b, const uint64_t *d, bool read,
                              uint64_t busy, uint32_t timed)
{
    const unsigned long r = UL(b->no);
    const uint64_t *op_ns = &d[TOT_NC];
    uint64_t service = 0;
    uint32_t top;
    for (uint32_t op = 0; op < NC_OPS; op++) {
        service += op_ns[op];
    }
    fp_top_ops(op_ns, &top, 1);
    O2N_INFO("frame pacing: frame %lu took %lu ms: GPU time %s%lu.%lu %s (from %u timed submits), "
             "the service thread %lu ms, for the most part at %s (%lu ms), and the present %lu ms",
             r, UL(fp_ms(b->tick - a->tick)), read ? "" : "unread ",
             TENTHS(read ? fp_gpu_x10(busy) : 0), g_fp.tpm ? "ms" : "kticks", timed,
             UL(service / 1000000u), fp_op_name(top),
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
    if (b->ipc_long) {
        char service_name[O2N_IPC_NAME_MAX];
        o2n_ipc_handle_name(b->ipc_handle, service_name, sizeof(service_name));
        O2N_INFO("frame pacing: frame %lu: a game thread waited up to %lu.%lu ms for one service "
                 "request (%s, command %u)",
                 r, TENTHS(ms10(b->ipc_long, 1)), service_name, (unsigned)b->ipc_cmd);
    }
    /* A frame can be long with the GPU, the service thread and the memory all
       quiet: then it is in the game's threads. */
    char line[O2N_LOG_LINE_MAX];
    Text t = text_in(line, sizeof(line));
    text_add(&t, "frame pacing: frame %lu: what the threads that led the last report ran in it (id "
                 "ms):",
             r);
    uint32_t listed = 0;
    for (uint32_t i = 0; i < FP_FRAME_TOP; i++) {
        if (g_fp_top[i].h && a->topc[i] && b->topc[i] >= a->topc[i]) {
            text_add(&t, "%s %lu %lu", listed++ ? "," : "", UL(g_fp_top[i].id),
                     UL(fp_ms(b->topc[i] - a->topc[i])));
        }
    }
    if (listed) {
        O2N_INFO("%s", line);
    }
    O2N_INFO("frame pacing: frame %lu: it saw the start of %lu urgent memory passes, %lu of them "
             "because a map failed or a thread was out of memory",
             r, UL(d[TOT_URGENT]), UL(d[TOT_URGENT_WAITED]));
    if (g_serialize) {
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
    /* The probes from a few frames earlier on, if the ring has them: what made
       the frame long may have happened just before it. */
    const FpFrame *from = &g_fp.f[(b->no - FP_PROBE_BACK) % FP_RING];
    if (b->no <= FP_PROBE_BACK || !from->valid || from->no != b->no - FP_PROBE_BACK) {
        from = a;
    }
    uint64_t probes[O2N_PROBE_SLOTS];
    for (uint32_t i = 0; i < O2N_PROBE_SLOTS; i++) {
        probes[i] = b->probe[i] - from->probe[i];
    }
    char hits[640];
    fp_probe_list(probes, NULL, hits, sizeof(hits));
    if (hits[0]) {
        O2N_INFO_LONG("frame pacing: frame %lu: in this frame and %lu before it these probes were "
                      "hit: %s",
                      r, UL(b->no - from->no - 1), hits);
    }
}

/* A frame's GPU time. */
typedef struct {
    uint64_t busy, first, end; /* GPU ticks */
    uint32_t timed;            /* submits */
    bool read;                 /* the GPU had written all of it */
} FpGpu;

/* Reads the marks of frame b into the pass table and the window's gaps. */
static void fp_read_marks(const FpFrame *b, FpGpu *g)
{
    static uint64_t ts[FP_MARKS_DIAG], values[O2N_PT_CTRS][FP_MARKS_DIAG];
    const uint32_t slot = (uint32_t)(b->no % FP_RING), n = b->marks;
    const uint64_t *counters[O2N_PT_CTRS];
    /* The counters count if the GPU wrote them up to the last mark; frames
       without pass timestamps have none. */
    bool counted = n != 0;
    for (uint32_t c = 0; c < O2N_PT_CTRS; c++) {
        counters[c] = values[c];
        counted =
            counted && g_fp.marks.cpu[((c + 1) * FP_RING + slot) * g_fp.cap + n - 1].ts != 0;
    }
    const volatile FpMark *m = g_fp.marks.cpu + slot * g_fp.cap;
    for (uint32_t i = 0; i < n; i++) {
        ts[i] = m[i].ts;
    }
    for (uint32_t c = 0; counted && c < O2N_PT_CTRS; c++) {
        m += FP_RING * g_fp.cap;
        for (uint32_t i = 0; i < n; i++) {
            values[c][i] = m[i].value;
        }
    }
    FpWindow *w = &g_fp.w;
    const O2nPassStamps stamps = {.n = n,
                                  .ts = ts,
                                  .kind = g_fp.kind[slot],
                                  .pass = g_fp.shape[slot],
                                  .from = g_fp.from[slot],
                                  .ctr = counted ? counters : NULL};
    O2nPassTime time;
    g->read = o2n_pt_charge(&g_fp.pt, &stamps, &time);
    g->busy = time.busy;
    g->end = time.end;
    g->timed = time.submits;
    if (!g->read || !g->timed) {
        w->late++;
        g_fp.gap_r = 0;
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
    const uint32_t with = fp_control(b->no) ? 0 : 1;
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
    if (!w->clk_n || behind < w->clk_min) {
        w->clk_min = behind;
    }
    if (!w->clk_n || behind > w->clk_max) {
        w->clk_max = behind;
    }
    w->clk_n++;
    if (nvn_ft_active()) {
        /* The frame trace: did a traced frame wait for the GPU? */
        const uint64_t gpu = fp_gpu_us(g->busy);
        const uint64_t age = armTicksToNs(armGetSystemTick() - b->tick) / 1000u;
        nvn_ft_service(NVN_FT_SV_FRAME, gpu < UINT32_MAX ? (uint32_t)gpu : UINT32_MAX,
                       age < UINT32_MAX ? (uint32_t)age : UINT32_MAX);
    }
}

/* Frame r, FP_LAG presents after its own. */
static void fp_read(uint64_t r)
{
    const FpFrame *a = &g_fp.f[(r - 1) % FP_RING], *b = &g_fp.f[r % FP_RING];
    if (!a->valid || a->no != r - 1 || !b->valid || b->no != r) {
        return;
    }
    FpWindow *w = &g_fp.w;
    uint64_t d[TOT_COUNT];
    for (uint32_t i = 0; i < TOT_COUNT; i++) {
        d[i] = b->tot[i] - a->tot[i];
        w->tot[i] += d[i];
    }
    for (uint32_t i = 0; i < O2N_PROBE_SLOTS; i++) {
        const uint32_t hits = b->probe[i] - a->probe[i];
        w->probe[i] += hits;
        w->probe_frames[i] += hits != 0;
    }
    if (!w->frames++) {
        w->first = r;
    }
    const uint64_t took = b->tick - a->tick, took_ns = armTicksToNs(took), ms = fp_ms(took);
    w->cpu += took;
    w->cb_max = max_u64(w->cb_max, b->cb_max);
    w->l2_frames += b->l2;
    w->cs_frames += b->cs;
    w->tb_frames += b->tb;
    w->hist[ms < 20 ? 0 : ms < 34 ? 1 : ms < 50 ? 2 : ms < 67 ? 3 : ms < 100 ? 4 : ms < 200 ? 5
                                                                                           : 6]++;
    o2n_ft_add(&w->ft, took_ns);
    o2n_ft_add(&g_ft_all, took_ns);

    FpGpu gpu;
    fp_read_marks(b, &gpu);
    /* A frame that filled its marks lost the later ones: its GPU time is not
       all of it. */
    const bool timed = gpu.read && gpu.timed, whole = b->marks + 2 <= g_fp.cap;
    const uint64_t gpu_us = timed && whole ? fp_gpu_us(gpu.busy) : 0;
    if (g_nvn_gpu_time.fps && timed) {
        if (whole) {
            const uint64_t idle = d[TOT_LIMIT] + d[TOT_ACQUIRE] + d[TOT_QPRESENT];
            sgt_note(r, gpu_us, armTicksToNs(took > idle ? took - idle : 0) / 1000u);
        } else {
            g_sgt.full++;
        }
    }
    if (b->group) {
        if (d[TOT_SCPU]) {
            w->scpu += d[TOT_SCPU];
            w->scpu_n++;
        }
        /* The replay: the service thread's calls without its waits. */
        uint64_t service_us = 0;
        for (uint32_t op = 0; op < NC_OPS; op++) {
            service_us += d[TOT_NC + op];
        }
        service_us /= 1000u;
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
    if (ms >= FP_HITCH_MS && g_fp.hitches < FP_HITCH_LINES) {
        g_fp.hitches++;
        fp_long_frame_log(a, b, d, gpu.read, gpu.busy, gpu.timed);
    }
    if (w->frames >= FP_WINDOW) {
        fp_window_log();
    }
}

/* All the totals as they are now. */
static void fp_totals(uint64_t t[TOT_COUNT])
{
    uint64_t bytes;
    t[TOT_WAIT_GPU] = __atomic_load_n(&g_nvn_waited.ticks[0], __ATOMIC_RELAXED);
    t[TOT_WAIT_RPC] = __atomic_load_n(&g_nvn_waited.ticks[1], __ATOMIC_RELAXED);
    t[TOT_FAULTS] = __atomic_load_n(&g_o2n_commit.faults, __ATOMIC_RELAXED);
    t[TOT_BLOCKS] = g_nvn_blocks_made;
    t[TOT_BLOCK_TICKS] = g_blk_ticks;
    t[TOT_PAUSES] = o2n_reclaim_pauses();
    t[TOT_PAUSE_NS] = o2n_reclaim_pause_ns();
    t[TOT_URGENT] = o2n_reclaim_urgent_passes();
    t[TOT_URGENT_WAITED] = o2n_reclaim_waited_passes();
    o2n_zram_back_totals(&t[TOT_ZBACK], &t[TOT_ZBACK_NS]);
    t[TOT_RELIEF] = o2n_stall_relief_pauses();
    t[TOT_ACQUIRE] = g_acquire_ticks;
    t[TOT_QPRESENT] = g_qpresent_ticks;
    t[TOT_RINGWAIT] = g_ringwait_ticks;
    t[TOT_PRING] = g_pring_ticks;
    t[TOT_RING] = g_ring_taken;
    t[TOT_ROMFS] = o2n_romfs_io_ticks();
    o2n_romfs_io_stats(&t[TOT_ROMFS_READS], &bytes);
    t[TOT_LIMIT] = __atomic_load_n(&g_o2n_gfx.limit_ticks, __ATOMIC_RELAXED);
    t[TOT_SER_IDLE] = g_ser_ticks[0];
    t[TOT_SER_SENT] = g_ser_ticks[1];
    t[TOT_SER_IDLE_N] = g_ser_waits[0];
    t[TOT_SER_SENT_N] = g_ser_waits[1];
    t[TOT_SER_SKIPS] = g_ser_skips;
    t[TOT_PCPU] = __atomic_load_n(&g_o2n_gfx.present_cpu, __ATOMIC_RELAXED);
    t[TOT_SCPU] = __atomic_load_n(&g_o2n_gfx.present_show_cpu, __ATOMIC_RELAXED);
    t[TOT_WIN_N] = __atomic_load_n(&g_nvn_waited.windows, __ATOMIC_RELAXED);
    t[TOT_WIN_TICKS] = __atomic_load_n(&g_nvn_waited.window_ticks, __ATOMIC_RELAXED);
    t[TOT_PP_N] = g_pp_count;
    t[TOT_PP_TICKS] = g_pp_ticks;
    t[TOT_LOAD] = g_ld_ticks;
    t[TOT_LOAD_READ] = g_ld_read_ticks;
    t[TOT_LOAD_N] = g_ld_n;
    const O2nNvnCbStats *s = &g_o2n_nvn_cb_stats;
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
   enough marks to need the large one. */
static bool fp_make(uint32_t qslot)
{
    g_fp.cap = g_o2n_gfx.diagnostics ? FP_MARKS_DIAG : FP_MARKS;
    if (!marks_make(&g_fp.marks, FP_REPORTS * FP_RING * g_fp.cap)) {
        O2N_ERR("NVN: frame pacing: there is no report, as there is no memory block for the GPU "
                "timestamps");
        g_fp.failed = true;
        return false;
    }
    o2n_pt_init(&g_fp.pt);
    O2N_INFO("NVN: frame pacing: measured on queue %u, with %s; every %u frames there is a "
             "summary, and a frame of %u ms or more has lines of its own (the first %u in each "
             "summary)",
             qslot,
             g_o2n_gfx.frame_timestamps
                 ? "GPU timestamps around each submit and at its render-target binds"
                 : "no GPU timestamps (GPU busy reads 0)",
             FP_WINDOW, FP_HITCH_MS, FP_HITCH_LINES);
    return true;
}

/* The present that ends frame f, on the CPU: all totals up to here. */
static void fp_note_present(FpFrame *f)
{
    f->tick = armGetSystemTick();
    f->no = g_fp.frame;
    fp_totals(f->tot);
    f->wait_max = __atomic_exchange_n(&g_nvn_waited.longest, 0, __ATOMIC_RELAXED);
    f->cb_max = __atomic_exchange_n(&g_o2n_nvn_cb_stats.ticks_max, 0, __ATOMIC_RELAXED);
    o2n_ipc_frame_longest(&f->ipc_long, &f->ipc_handle, &f->ipc_cmd);
    for (uint32_t i = 0; i < FP_FRAME_TOP; i++) {
        const Handle h = g_fp_top[i].h;
        const bool known = h && thread_ticks(h, &f->topc[i]);
        f->topc[i] = known ? f->topc[i] : 0;
    }
    memset(f->probe, 0, sizeof(f->probe));
    (void)o2n_probe_hits(f->probe, O2N_PROBE_SLOTS);
    f->tb = g_target_barrier;
    f->cs = g_clear_skip;
    f->l2 = g_barrier_l2;
    /* A frame of several steps of the game is no group of the gate's: its
       times say nothing about k. */
    f->group = g_present_steps ? 0 : g_present_group;
    f->valid = true;
}

/* The next frame begins: its place in the ring is emptied of the frame that
   had it. Only that one's marks are not 0 there: clearing all would be 86 KiB
   of uncached memory a frame with the diagnostics setting. */
static void fp_next_frame(void)
{
    g_fp.frame++;
    __atomic_store_n(&g_nvn_gpu_time.next, g_fp.frame, __ATOMIC_RELEASE);
    /* What it does before it binds targets (the game's report at the start of
       the GPU's work, its texture pool) is not the last pass's. A draw before
       a bind still goes to the bound targets (rt_cur). */
    g_fp.cur = O2N_PT_NONE;
    ds_begin();
    FpFrame *const f = fp_cur();
    const uint32_t used = f->marks < g_fp.cap ? f->marks : g_fp.cap;
    const uint32_t slot = (uint32_t)(g_fp.frame % FP_RING);
    f->valid = false;
    f->no = g_fp.frame;
    f->marks = 0;
    for (uint32_t report = 0; report < FP_REPORTS; report++) {
        marks_clear(&g_fp.marks, (report * FP_RING + slot) * g_fp.cap, used);
    }
}

/* A present of the game's: its frame ends here. */
static void fp_present(uint32_t qslot)
{
    vp_scene_frame();
    const bool up = !g_fp.failed && (g_fp.marks.cpu || fp_make(qslot));
    if (!up) {
        return;
    }
    if (g_fp.q != qslot) { /* the frames in the ring are another queue's */
        for (uint32_t i = 0; i < FP_RING; i++) {
            g_fp.f[i].valid = false;
        }
        g_fp.open = false;
        g_fp.cur = O2N_PT_NONE;
        g_fp.q = qslot;
    }
    fp_note_present(fp_cur());
    if (g_fp.frame > FP_LAG) { /* the GPU is through with that one, as a rule */
        const uint64_t done = g_fp.frame - FP_LAG;
        fp_read(done);
        oq_read(done);
    }
    ds_read();
    fp_next_frame();
}

/* Has the GPU passed the fence? With 1 us to wait and not 0, as deko3d looks
   for queue errors only in waits that have a time. */
static bool fence_passed(DkFence *f)
{
    return dkFenceWait(f, 1000) == DkResult_Success;
}

/* The game goes to the background: the summary of what there is, unless it is
   too little. */
uint32_t o2n_nvn_window_flush(void *ctx)
{
    (void)ctx;
    const bool enough = !g_fp.failed && g_fp.w.frames >= FP_PARTIAL_MIN;
    if (enough) {
        O2N_INFO("frame pacing: as the game went to the background, here is the summary of the "
                 "%lu frames since the last",
                 UL(g_fp.w.frames));
        fp_window_log();
    }
    return 0;
}

/* The last records of every queue, and where the GPU stands. */
static void stall_dump(void)
{
    enum { BACK = 120 };
    for (uint32_t i = 0; i < FR_QUEUES; i++) {
        const NvnQueueHost *q = &g_nvn.queues[i];
        if (q->q && q->records) {
            fr_dump(i, q->records > BACK ? q->records - BACK : 1, q->records,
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
            text_add(&t, " %s %lu", k_nc_names[op] ? k_nc_names[op] : "?", UL(more));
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
        held += ring->armed[s] && !fence_passed(&ring->fence[s]) ? 1 : 0;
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

/* The graphics part of the watchdog's report. */
uint32_t o2n_nvn_health(void *ctx)
{
    (void)ctx;
    health_calls();
    if (!g_nvn.device_up) {
        O2N_INFO("stall: NVN: the game has no deko3d device");
        return 0;
    }
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        if (g_nvn.queues[i].q) {
            health_queue(i);
        }
    }
    health_syncs();
    O2N_INFO("stall: deko3d errors since the start: %u", g_dk_errors);
    /* The report also comes at set times while the game runs well: the dump is
       for no present in 10 s, and once. */
    static bool dumped;
    const uint64_t last = dumped ? 0 : g_ovl.last_present;
    if (last && armTicksToNs(armGetSystemTick() - last) >= 10000000000ull) {
        dumped = true;
        stall_dump();
    }
    gpu_error_report();
    return 0;
}
