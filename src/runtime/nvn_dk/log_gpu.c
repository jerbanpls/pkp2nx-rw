/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* Dispatches on the game's other queues (a particle simulation, say), in the
   frames that have pass timestamps: one timestamp before each and one behind
   a barrier that waits for it. The queue that presents may run between the
   two, how much is not known, so a span is the most the dispatch can have
   taken. The big-scratch queue is made for compute alone and cannot do these
   reports, which are the 3D engine's: its dispatches are just counted. */
enum {
    OQ_MARKS = 2 * OQ_DISPATCHES, /* a frame's: start and end of each */
    OQ_KEYS = 12, /* pairs of shader and queue told apart in a summary */
};
_Static_assert(FP_RING * OQ_MARKS * sizeof(FpMark) % DK_MEMBLOCK_ALIGNMENT == 0, "oq block size");

typedef struct OqSum {
    uint64_t n, ticks, longest;
} OqSum;

static struct {
    MarkBlock marks; /* FP_RING x OQ_MARKS */
    /* The frames read since the last summary. */
    struct {
        uint64_t frames;
        OqSum all;
        struct {
            OqWhat what;
            OqSum sum;
        } key[OQ_KEYS];
        uint64_t rest;         /* ticks of those key[] had no room for */
        uint64_t untimed, big; /* dispatches without times; on the big-scratch queue */
    } w;
} g_oq;

static bool oq_block(void)
{
    if (g_oq.marks.cpu) {
        return true;
    }
    if (!marks_make(&g_oq.marks, FP_RING * OQ_MARKS,
                    "NVN: compute timing on the other queues is off, as it got no memory block for "
                    "its timestamps")) {
        return false;
    }
    O2N_INFO("NVN: compute timing: in the frames with pass timestamps, up to %u dispatches on "
             "queues that do not present are timed too, each by itself (listed in the frame "
             "pacing summary)",
             (unsigned)OQ_DISPATCHES);
    return true;
}

/* Before a dispatch on q: where its end is to be written (oq_end), 0 if it is
   not timed. */
static DkGpuAddr oq_start(NvnQueueHost *q, uint64_t key)
{
    if (!g_fp.queue || fp_on(q) || !fp_detailed(g_now.frame) || !oq_block()) {
        return 0;
    }
    FpFrame *const f = fp_frame(g_now.frame);
    if (f->others == OQ_DISPATCHES) {
        g_oq.w.untimed++;
        return 0;
    }
    const uint32_t first = (uint32_t)(g_now.frame % FP_RING) * OQ_MARKS;
    if (!f->others) {
        /* What was there was read, FP_LAG frames after it was written. */
        marks_clear(&g_oq.marks, first, OQ_MARKS);
    }
    const uint32_t at = first + 2 * f->others;
    f->other[f->others++] = (OqWhat){key, (uint8_t)(queue_index(q) + 1)};
    mark_report(q, &g_oq.marks, DkCounter_Timestamp, at);
    return g_oq.marks.gpu + (at + 1) * sizeof(FpMark);
}

static void oq_end(NvnQueueHost *q, DkGpuAddr end)
{
    if (end) {
        dkCmdBufBarrier(q->cb, DkBarrier_Primitives, 0);
        dkCmdBufReportCounter(q->cb, DkCounter_Timestamp, end);
    }
}

/* A dispatch went to the big-scratch queue. */
static void oq_big(void)
{
    g_oq.w.big += g_fp.queue && fp_detailed(g_now.frame);
}

static void oq_sum(OqSum *s, uint64_t ticks)
{
    s->n++;
    s->ticks += ticks;
    s->longest = ticks > s->longest ? ticks : s->longest;
}

static void oq_add(OqWhat what, uint64_t ticks)
{
    oq_sum(&g_oq.w.all, ticks);
    for (uint32_t i = 0; i < OQ_KEYS; i++) {
        OqWhat *const has = &g_oq.w.key[i].what;
        if (!g_oq.w.key[i].sum.n) {
            *has = what;
        }
        if (has->key == what.key && has->qn == what.qn) {
            oq_sum(&g_oq.w.key[i].sum, ticks);
            return;
        }
    }
    g_oq.w.rest += ticks;
}

/* Reads frame f, FP_LAG frames later. */
static void oq_read(const FpFrame *f)
{
    if (!fp_detailed(f->no)) {
        return;
    }
    g_oq.w.frames++; /* also without a dispatch: the sums are for a frame */
    const uint32_t first = (uint32_t)(f->no % FP_RING) * OQ_MARKS;
    for (uint32_t i = 0; i < f->others; i++) {
        const volatile FpMark *const m = &g_oq.marks.cpu[first + 2 * i];
        const uint64_t start = m[0].ts, end = m[1].ts;
        if (!start || end < start) {
            g_oq.w.untimed++;
            continue;
        }
        oq_add(f->other[i], end - start);
    }
}

/* The summary's part about them. */
static void oq_window_log(void)
{
    const uint64_t nf = g_oq.w.frames ? g_oq.w.frames : 1;
    if (g_oq.w.all.n || g_oq.w.untimed || g_oq.w.big) {
        O2N_INFO_LONG("frame pacing: compute on the queues that do not present, most first: "
                      "%lu.%lu dispatches a frame, %lu.%02lu ms a frame in %lu timed frames. A "
                      "dispatch counts from its start to its end, and the presenting queue may "
                      "work in between. Not timed: %lu, and %lu on the big-scratch queue",
                      TENTHS(g_oq.w.all.n * 10 / nf), HUNDREDTHS(gpu_ms100(g_oq.w.all.ticks, nf)),
                      UL(g_oq.w.frames), UL(g_oq.w.untimed), UL(g_oq.w.big));
    }
    for (;;) {
        uint32_t best = 0;
        for (uint32_t i = 1; i < OQ_KEYS; i++) {
            const OqSum *const s = &g_oq.w.key[i].sum, *const b = &g_oq.w.key[best].sum;
            best = s->n && (!b->n || s->ticks > b->ticks) ? i : best;
        }
        const OqWhat what = g_oq.w.key[best].what;
        const OqSum s = g_oq.w.key[best].sum;
        if (!s.n) {
            break;
        }
        O2N_INFO("frame pacing:   compute %016lx, queue %u: %lu.%02lu ms a frame in %lu.%lu "
                 "dispatches, of which the longest took %lu.%02lu ms",
                 UL(what.key), (unsigned)what.qn, HUNDREDTHS(gpu_ms100(s.ticks, nf)),
                 TENTHS(s.n * 10 / nf), HUNDREDTHS(gpu_ms100(s.longest, 1)));
        g_oq.w.key[best].sum.n = 0; /* told */
    }
    if (g_oq.w.rest) {
        O2N_INFO("frame pacing:   all further compute shaders took %lu.%02lu ms a frame",
                 HUNDREDTHS(gpu_ms100(g_oq.w.rest, nf)));
    }
    memset(&g_oq.w, 0, sizeof(g_oq.w));
}

/* How many of frame f's timestamps the GPU has written before the first that it
   has not; `marks` if it wrote them all. */
static uint32_t fp_written(const FpFrame *f, uint32_t marks)
{
    const volatile FpMark *const m = &g_fp.marks.cpu[fp_marks_at(f->no, 0)];
    uint32_t k = 0;
    while (k < marks && m[k].ts) {
        k++;
    }
    return k;
}

/* The GPU is at mark k of frame f. */
static void fp_stall_mark(const FpFrame *f, uint32_t k)
{
    static const char *const k_what[] = {[O2N_PT_SUBMIT_START] = "the start of a submit",
                                         [O2N_PT_BIND] = "a render-target bind",
                                         [O2N_PT_SUBMIT_END] = "the end of a submit"};
    const uint32_t set = f->mark_set[k];
    const char *const what = k_what[f->mark_kind[k]];
    if (set >= O2N_PT_SHAPES) {
        O2N_INFO("stall: GPU position: in frame %lu the GPU has still to write timestamp %u of "
                 "%u (%s); which set that is in is not known, as the frame had no timestamps "
                 "by pass",
                 UL(f->no), k + 1, f->marks, what);
        return;
    }
    const O2nPassEnt *const e = &g_passes.e[set];
    char work[96];
    fp_pass_name(set, work, sizeof(work));
    O2N_INFO("stall: GPU position: in frame %lu the GPU did not write timestamp %u of %u (%s). "
             "The work before it is %s, drawn most with the pixel shaders %016lx %016lx "
             "%016lx %016lx and the vertex shaders %016lx %016lx",
             UL(f->no), k + 1, f->marks, what, work, UL(e->ps_key[0]), UL(e->ps_key[1]),
             UL(e->ps_key[2]), UL(e->ps_key[3]), UL(e->vs_key[0]), UL(e->vs_key[1]));
}

/* In a stall: how far the GPU is on the queue that presents. A frame's
   timestamps are 0 until the GPU writes them, so the oldest one still 0 is at
   the end of the work it has not finished, and that mark's set or shader says
   what this is (or the work was recorded and never sent). The service thread
   may write the ring meanwhile: take it as a hint. */
static void fp_stall_where(void)
{
    if (!g_fp.marks.cpu) {
        O2N_INFO("stall: GPU position: it cannot be told, as this run takes no timestamps");
        return;
    }
    const uint64_t now = g_now.frame;
    struct {
        uint64_t frame;
        uint32_t marks;
    } done = {0, 0}; /* the newest frame with marks, all written */
    for (uint32_t back = now < FP_RING ? (uint32_t)now + 1 : FP_RING; back-- > 0;) {
        const FpFrame *f = fp_frame(now - back);
        if (f->no != now - back) {
            continue;
        }
        const uint32_t marks = f->marks < g_fp.cap ? f->marks : g_fp.cap;
        const uint32_t k = fp_written(f, marks);
        if (k < marks) {
            fp_stall_mark(f, k);
            return;
        }
        if (marks) {
            done.frame = now - back;
            done.marks = marks;
        }
    }
    O2N_INFO("stall: GPU position: the presenting queue is not where it hangs, as the GPU wrote "
             "all timestamps of the last %u frames, up to frame %lu with its %u",
             (unsigned)FP_RING, UL(done.frame), done.marks);
}
_Static_assert(FP_NO_SET >= O2N_PT_SHAPES, "FP_NO_SET is no entry of the pass table");

/* Did the GPU write entry k's grid copy of a diagnostic readback? The block
   is full of 0xEE before. */
static bool rb_landed(const volatile uint8_t *block, uint32_t k)
{
    const volatile uint8_t *s = block + k * sizeof(RbGrid);
    for (uint32_t i = 0; i < sizeof(RbGrid); i++) {
        if (s[i] != RB_NONE) {
            return true;
        }
    }
    return false;
}

static void rb_stall_entry(const char *what, uint32_t k)
{
    const RbEnt *e = &g_rb.ent[k];
    O2N_INFO("stall:   %s: number %u of %u, pass %u, %s of texture %u (%ux%u, format 0x%x, level %u, "
             "layer %u)",
             what, k + 1, g_rb.n, e->pass, rb_kind(e->kind), e->tex, e->w, e->h, e->fmt, e->level,
             e->layer);
}

/* For queue qi of a readback of n entries: did its copies arrive, and if not,
   between which two did the GPU stop? */
static void rb_stall_queue(uint32_t qi, uint32_t n)
{
    const volatile uint8_t *const block = dkMemBlockGetCpuAddr(g_rb.block);
    const bool passed = fence_passed(&g_rb.fence[qi]);
    /* The last whose copy landed, and the first whose did not (n: none). */
    int32_t before = -1;
    uint32_t k = 0;
    for (; k < n; k++) {
        const bool mine = g_rb.ent[k].q == qi + 1;
        if (mine && !rb_landed(block, k)) {
            break;
        }
        before = mine ? (int32_t)k : before;
    }
    const bool stopped = k < n;
    O2N_INFO("stall: diagnostic readback, queue %u: %s, and its fence has %s", qi + 1,
             stopped ? "a grid copy did not land" : "every grid copy landed",
             passed ? "passed" : "NOT passed");
    if (stopped && before >= 0) {
        rb_stall_entry("last copied", (uint32_t)before);
    }
    if (stopped) {
        rb_stall_entry("first not copied", k);
    }
}

/* In a stall: the readback of a diagnostic frame puts a barrier and copies
   behind every pass of the game's queues, and a screen dump copies too, so a
   GPU stuck in such a frame may be stuck in the runtime's work. This says if
   they are still waited for, and for each queue the last target whose copy
   arrived and the first whose did not: the GPU stopped between them. */
static void rb_stall_where(void)
{
    static const char *const k_state[] = {"idle", "recording", "waiting for the GPU"};
    const uint32_t state = g_rb.state;
    O2N_INFO("stall: the diagnostic readback is %s (frame %lu, %u target(s)); the screen dump is "
             "%s",
             state < 3 ? k_state[state] : "in no known state", UL(g_rb.frame), g_rb.n,
             g_shot.copy.under_way ? "waiting for the GPU" : "not waiting");
    for (uint32_t qi = 0; state && g_rb.block && qi < DIAG_QUEUES; qi++) {
        if (g_rb.fenced[qi]) {
            rb_stall_queue(qi, g_rb.n);
        }
    }
}

/* The profile probes with hits: "NAME 3, NAME 1", each with the number of
   frames that hit it where frames is given. */
static void fp_probe_list(const uint64_t *hits, const uint32_t *frames, char *out, size_t size)
{
    Text t = text_in(out, size);
    for (uint32_t i = 0; i < O2N_PROBE_SLOTS; i++) {
        if (hits[i]) {
            char name[64];
            o2n_probe_name(i, name, sizeof(name));
            text_add(&t, "%s%s %lu", t.len ? ", " : "", name, UL(hits[i]));
            if (frames) {
                text_add(&t, " (in %u frames)", frames[i]);
            }
        }
    }
}

static const char *mode_name(uint32_t mode, uint32_t off, uint32_t alternate)
{
    return mode == off ? "off" : mode == alternate ? "alternate" : "on";
}

/* Barriers the game's work got, over n frames. */
static void fp_barrier_log(uint64_t n)
{
    const FpWindow *w = &g_fp.w;
    O2N_INFO("frame pacing: the L2 cache was flushed by %lu.%lu barriers a frame, %lu.%lu of which "
             "asked for it. In %lu of these %lu frames barriers that invalidate the texture or "
             "shader cache flushed it too (gpu_barrier_l2 %s)",
             TENTHS(w->l2 * 10 / n), TENTHS(w->l2_asked * 10 / n), UL(w->l2_frames), UL(n),
             mode_name(g_barrier_l2.mode, O2N_BARRIER_L2_OFF, O2N_BARRIER_L2_ALTERNATE));
    const uint64_t added = grown(&g_tb_logged, g_tb_added);
    O2N_INFO("frame pacing: %lu.%lu barriers a frame were added, each where the game bound other "
             "render targets after drawing without a barrier; that was on in %lu of these %lu "
             "frames (gpu_target_barrier %s)",
             TENTHS(added * 10 / n), UL(w->tb_frames), UL(n),
             mode_name(g_target_barrier.mode, O2N_TARGET_BARRIER_OFF,
                       O2N_TARGET_BARRIER_ALTERNATE));
}

/* Pools with command memory. The service thread reads the records in it, and
   a GPU block over it takes the CPU's cache away from them too
   (gpu_cached_pools), which makes that slow. */
static void fp_cmdmem_log(void)
{
    uint32_t pools = 0, blocks = 0;
    const uint32_t top = nvn_pools_top();
    for (uint32_t i = 0; i < top; i++) {
        const NvnPoolHost *p = &g_nvn.pools[i];
        if (p->used && __atomic_load_n(&p->cmdmem, __ATOMIC_RELAXED)) {
            pools++;
            blocks += p->part.list || (p->state == 1 && p->mb);
        }
    }
    O2N_INFO("frame pacing: command memory lies in %u live pool(s), and over %u of these is a GPU "
             "memory block (which the CPU sees %s)",
             pools, blocks, o2n_nvn_pool_cpu_cached(NVN_POOL_CPU_CACHED) ? "cached" : "uncached");
}

/* The game threads add these up in the gate. */
static void fp_lock_spin_log(uint64_t n)
{
    if (g_o2n_lock_spin.mode == O2N_LOCK_SPIN_OFF) {
        return;
    }
    static uint64_t last[5];
    const O2nGateStats *g = &g_o2n_gate_stats;
    const uint64_t locks = grown_at(&last[0], &g->svc_by_num[0x1A]);
    const uint64_t spins = grown_at(&last[1], &g->lock_spins);
    const uint64_t freed = grown_at(&last[2], &g->lock_spin_freed);
    const uint64_t moved = grown_at(&last[3], &g->lock_spin_moved);
    const uint64_t ticks = grown_at(&last[4], &g->lock_spin_ticks);
    const bool on = __atomic_load_n(&g_o2n_lock_spin.on, __ATOMIC_RELAXED);
    /* scripts/pacing.py reads the first part. */
    O2N_INFO_LONG("frame pacing: lock spin: %lu.%lu ms a frame checking on all threads; it was %s "
                  "in these frames (lock_spin %s). The game waited for a lock %lu.%lu times a "
                  "frame (ArbitrateLock), the gate looked at %lu.%lu of those locks itself first, "
                  "%lu.%lu came free without a kernel wait, %lu.%lu got another owner (the game's "
                  "own loop then looks again)",
                  TENTHS(ms10(ticks, n)), on ? "on" : "off",
                  mode_name(g_o2n_lock_spin.mode, O2N_LOCK_SPIN_OFF, O2N_LOCK_SPIN_ALTERNATE),
                  TENTHS(locks * 10 / n), TENTHS(spins * 10 / n), TENTHS(freed * 10 / n),
                  TENTHS(moved * 10 / n));
}

static void fp_share3_log(void)
{
    if (!g_o2n_share3.used) {
        return;
    }
    const O2nShare3Count s = o2n_gate_share3_count();
    /* scripts/pacing.py reads the first part. */
    O2N_INFO_LONG("frame pacing: shared core 3: it was %s in these frames (%s). %u game threads may "
                  "run there, %u workers may not now, %u have cores the game chose, %u could not be "
                  "read; %u masks refused since the start (last 0x%x)",
                  g_o2n_share3.on ? "on" : "off", g_o2n_share3.alternates ? "in turns" : "always",
                  s.there, s.waiting, s.kept, s.unknown, s.refused, s.rc);
}

/* The place of the largest of n counts, the first of equal ones. */
static uint32_t largest_at(const uint64_t *count, uint32_t n)
{
    uint32_t at = 0;
    for (uint32_t i = 1; i < n; i++) {
        at = count[i] > count[at] ? i : at;
    }
    return at;
}

/* The calls that most often let the GPU catch up, three at most, by name. */
static void fp_settle_ops(char *buf, size_t size)
{
    uint64_t left[NC_OPS];
    memcpy(left, g_fa.by_op, sizeof(left));
    Text t = text_in(buf, size);
    for (uint32_t k = 0; k < 3 && text_room(&t, 32); k++) {
        const uint32_t op = largest_at(left, NC_OPS);
        if (!left[op]) {
            break;
        }
        text_add(&t, "%s%s %lu", k ? ", " : "", call_name(op, "other"), UL(left[op]));
        left[op] = 0;
    }
    if (!t.len) {
        text_add(&t, "none");
    }
}

/* gpu_frame_ahead. */
static void fp_frame_ahead_log(uint64_t n)
{
    const bool on = __atomic_load_n(&g_nvn_fa.on, __ATOMIC_RELAXED);
    char ops[96];
    fp_settle_ops(ops, sizeof(ops));
    /* scripts/pacing.py reads this one, so it has to fit one log line. */
    O2N_INFO("frame pacing: %lu.%lu waits a frame for its fence ended ahead of the GPU (sync "
             "%u), %lu.%lu service calls a frame let the GPU catch up, for %lu.%lu ms; this "
             "was %s in these frames (gpu_frame_ahead %s)",
             TENTHS(__atomic_load_n(&g_nvn_fa.answers, __ATOMIC_RELAXED) * 10 / n),
             (unsigned)__atomic_load_n(&g_nvn_fa.slot, __ATOMIC_RELAXED),
             TENTHS(g_nvn_fa.settles * 10 / n), TENTHS(ms10(g_nvn_fa.settle_ticks, n)),
             on ? "on" : "off",
             mode_name(g_fa.mode, O2N_FRAME_AHEAD_OFF, O2N_FRAME_AHEAD_ALTERNATE));
    O2N_INFO("frame pacing: frame ahead: not answered early: %lu.%lu waits a frame as the frame "
             "before was not done, %lu.%lu as a later fence was on its queue; the service "
             "calls that waited most: %s",
             TENTHS(__atomic_load_n(&g_nvn_fa.prev_waits, __ATOMIC_RELAXED) * 10 / n),
             TENTHS(__atomic_load_n(&g_nvn_fa.later, __ATOMIC_RELAXED) * 10 / n), ops);
}

/* gpu_sync_ahead. */
static void fp_sync_ahead_log(uint64_t n)
{
    O2N_INFO_LONG("frame pacing: sync ahead (gpu_sync_ahead %s, %s in these frames): %lu.%lu "
                  "waits a frame on the syncs of frames not shown ended before the GPU passed "
                  "their fence; %lu.%lu service calls a frame, %lu.%lu ms, had to wait for "
                  "that GPU work",
                  mode_name(g_sa.mode, O2N_SYNC_AHEAD_OFF, O2N_SYNC_AHEAD_ALTERNATE),
                  g_sa.on ? "on" : "off", TENTHS(g_sa.answers * 10 / n),
                  TENTHS(g_sa.settles * 10 / n), TENTHS(ms10(g_sa.ticks, n)));
}

static void fp_ahead_log(uint64_t n)
{
    if (g_fa.mode != O2N_FRAME_AHEAD_OFF) {
        fp_frame_ahead_log(n);
    }
    if (g_sa.mode != O2N_SYNC_AHEAD_OFF) {
        fp_sync_ahead_log(n);
    }
}

/* gpu_clear_skip: clears left out, and the five things that most often kept
   the next one from it. */
static void fp_clear_skip_log(uint64_t n)
{
    O2N_INFO("frame pacing: %lu.%lu clears a frame were left out, as they repeat one with the same "
             "targets, values and masks and at least their scissor, with no write in between; that "
             "was on in %lu of these %lu frames (gpu_clear_skip %s)",
             TENTHS(g_cs.skipped * 10 / n), UL(g_fp.w.cs_frames), UL(n),
             mode_name(g_cs.option.mode, O2N_CLEAR_SKIP_OFF, O2N_CLEAR_SKIP_ALTERNATE));
    char buf[256];
    Text t = text_in(buf, sizeof(buf));
    for (uint32_t k = 0; k < 5 && text_room(&t, 64); k++) {
        uint32_t best = 0;
        for (uint32_t why = 1; why < OP_COUNT + CS_REASONS; why++) {
            best = g_cs.disarmed[why] > g_cs.disarmed[best] ? why : best;
        }
        if (!g_cs.disarmed[best]) {
            break;
        }
        const char *name = best >= OP_COUNT ? k_cs_reason[best - OP_COUNT] : op_name(best);
        text_add(&t, "%s%s %lu.%lu", k ? ", " : " ", name ? name : "?",
                 TENTHS((uint64_t)g_cs.disarmed[best] * 10 / n));
        g_cs.disarmed[best] = 0;
    }
    O2N_INFO("frame pacing: what ended the frames with an armed clear:%s",
             t.len ? buf : " nothing");
}

/* " KEY 40% KEY 12% ..." of an entry's most used shaders. */
static void fp_shader_list(Text *t, const uint64_t *key, const uint64_t *used, uint64_t draws)
{
    for (uint32_t i = 0; i < O2N_PT_PS && draws; i++) {
        if (used[i] && text_room(t, 32)) {
            text_add(t, " %016lx %lu%%", UL(key[i]), UL(used[i] * 100 / draws));
        }
    }
}

/* A scene that is scaled: the share of draws at each tenth of the target. */
static void fp_viewport_shares(const O2nPassEnt *e)
{
    uint64_t draws = 0;
    for (uint32_t b = 0; b < O2N_PT_VP_BUCKETS; b++) {
        draws += e->vp_hist[b];
    }
    if (!draws || e->viewports.min.w == e->viewports.max.w) {
        return;
    }
    char shares[160];
    Text t = text_in(shares, sizeof(shares));
    for (uint32_t b = 0; b < O2N_PT_VP_BUCKETS; b++) {
        const uint64_t share = (uint64_t)e->vp_hist[b] * 100u / draws;
        if (!share || !text_room(&t, 24)) {
            continue;
        }
        if (b == O2N_PT_VP_BUCKETS - 1) {
            text_add(&t, " 100%% %lu%%", UL(share));
        } else {
            text_add(&t, " %u-%u%% %lu%%", b * 10u, b * 10u + 9u, UL(share));
        }
    }
    if (t.len) {
        O2N_INFO("frame pacing:     draws by how wide the viewport is in the target:%s", shares);
    }
}

/* What entry e's draws were made of, from `read` frames with counters; c: those
   in thousands a frame. */
static void fp_geometry(const O2nPassEnt *e, uint64_t read, const uint64_t c[O2N_PT_CTRS])
{
    if (!read || !e->draws) {
        return;
    }
    /* Runs for each vertex fed in: what is under 1 the GPU's vertex reuse
       saved. */
    const uint64_t in = e->ctr[O2N_PT_CTR_VERTS];
    O2N_INFO("frame pacing:     geometry: each frame %luk vertices went in, with %lu.%02lu "
             "vertex shader runs apiece; of %luk primitives %luk came to the clipper and %luk "
             "out of it",
             UL(c[O2N_PT_CTR_VERTS]), HUNDREDTHS(in ? e->ctr[O2N_PT_CTR_VS] * 100 / in : 0),
             UL(c[O2N_PT_CTR_PRIMS]), UL(c[O2N_PT_CTR_CLIP_IN]), UL(c[O2N_PT_CTR_CLIP_OUT]));
}

/* The lines of entry i: n frames of counts, read frames of GPU time and
   counters; all is every entry's GPU time. */
static void fp_pass_entry_log(uint32_t i, uint64_t n, uint64_t read, uint64_t all)
{
    const O2nPassEnt *e = &g_passes.e[i];
    char name[72];
    fp_pass_name(i, name, sizeof(name));
    O2N_INFO("frame pacing:   %s: %lu.%02lu ms a frame (%lu%%); each frame had %lu.%lu binds, "
             "%lu.%lu draws, %lu.%lu dispatches, %lu.%lu barriers, %lu.%lu clears and %lu.%lu "
             "copies",
             name, HUNDREDTHS(read && g_fp.tpm ? gpu_ms100(e->ticks, read) : 0),
             UL(all ? e->ticks * 100 / all : 0), TENTHS(e->binds * 10 / n),
             TENTHS(e->draws * 10 / n), TENTHS(e->dispatches * 10 / n),
             TENTHS(e->barriers * 10 / n), TENTHS(e->clears * 10 / n), TENTHS(e->copies * 10 / n));
    if (e->shape.cs) {
        O2N_INFO("frame pacing:     workgroups a frame: %lu.%lu", TENTHS(e->groups * 10 / n));
        return;
    }
    char list[192];
    Text t = text_in(list, sizeof(list));
    fp_shader_list(&t, e->vs_key, e->vs_n, e->draws);
    if (t.len) {
        O2N_INFO("frame pacing:     most draws by vertex shader:%s", list);
    }
    uint64_t c[O2N_PT_CTRS]; /* thousands a frame */
    for (uint32_t k = 0; k < O2N_PT_CTRS; k++) {
        c[k] = read ? e->ctr[k] / read / 1000 : 0;
    }
    O2N_INFO("frame pacing:     shader runs a frame: %luk for vertices, %luk for pixels; the "
             "viewport was between %ux%u and %ux%u",
             UL(c[O2N_PT_CTR_VS]), UL(c[O2N_PT_CTR_FS]), e->viewports.min.w,
             e->viewports.min.h, e->viewports.max.w, e->viewports.max.h);
    fp_viewport_shares(e);
    fp_geometry(e, read, c);
    t = text_in(list, sizeof(list));
    fp_shader_list(&t, e->ps_key, e->ps_n, e->draws);
    O2N_INFO("frame pacing:     most draws by pixel shader:%s", t.len ? list : " none");
}

/* The replay's part of a summary of n frames, with the sets and shaders that
   took the most GPU time. Counts are taken at replay and times FP_LAG frames
   later: over a window that is as good as the same. */
static void fp_pass_log(uint64_t n)
{
    const FpWindow *w = &g_fp.w;
    O2N_INFO("frame pacing: where the GPU's time went, longest first: compute shaders and sets of "
             "render targets (#k is the frame's k-th bind of that size and format); %lu.%lu binds "
             "a frame, %lu.%lu of them not timed",
             TENTHS(w->binds * 10 / n), TENTHS(w->binds_untimed * 10 / n));
    uint64_t busy[2]; /* without pass timestamps, with */
    for (uint32_t i = 0; i < 2; i++) {
        busy[i] = w->with_frames[i] ? gpu_ms10(w->with_busy[i], w->with_frames[i]) : 0;
    }
    if (g_o2n_gfx.diagnostics) {
        O2N_INFO("frame pacing: GPU busy %lu.%lu ms a frame where passes had timestamps and "
                 "counters (%lu frames) and %lu.%lu where they had none (%lu frames, 1 in %u): the "
                 "difference is what measuring costs",
                 TENTHS(busy[1]), UL(w->with_frames[1]), TENTHS(busy[0]), UL(w->with_frames[0]),
                 (unsigned)FP_CONTROL_EVERY);
    } else {
        O2N_INFO("frame pacing: GPU busy %lu.%lu ms a frame; Diagnostics is off, so passes have no "
                 "timestamps and the sets listed next have no time",
                 TENTHS(busy[0]));
    }
    fp_barrier_log(n);
    if (g_c0_groups_sent) {
        O2N_INFO("frame pacing: workgroup counts in compute bank 0: %lu different ones went in so "
                 "far, %lu of these out of indirect dispatch buffers",
                 UL(g_c0_groups_sent), UL(g_c0_groups_copied));
    }
    fp_cmdmem_log();
    const uint64_t *const over = g_sum.compute.drawn_over;
    O2N_INFO_LONG("frame pacing: %lu.%lu draws a frame follow compute work that nothing waited for "
                  "(what the game put between: nothing %lu.%lu, just cache invalidations %lu.%lu, "
                  "a barrier for fragments or tiles %lu.%lu); its barriers waited for compute work "
                  "%lu.%lu times a frame; %lu.%lu dispatches a frame follow compute work that "
                  "nothing waited for",
                  TENTHS((over[0] + over[1] + over[2]) * 10 / n), TENTHS(over[0] * 10 / n),
                  TENTHS(over[1] * 10 / n), TENTHS(over[2] * 10 / n),
                  TENTHS(g_sum.compute.waited * 10 / n), TENTHS(g_sum.compute.overlaps * 10 / n));
    O2N_INFO("frame pacing: %lu.%lu calls a frame bind something for graphics",
             TENTHS(g_sum.bind_calls * 10 / n));
    O2N_INFO("frame pacing: vertex attributes and streams: %lu.%lu states a frame went out, and "
             "%lu.%lu a frame were the same as before and did not",
             TENTHS(g_sum.vtx_sent * 10 / n), TENTHS(g_sum.vtx_repeats * 10 / n));
    fp_lock_spin_log(n);
    fp_share3_log();
    char hits[640];
    fp_probe_list(w->probe, w->probe_frames, hits, sizeof(hits));
    if (hits[0]) {
        O2N_INFO_LONG("frame pacing: over %lu frames these probes were hit: %s", UL(n), hits);
    }
    if (g_rc.sets || g_rc.mode != O2N_RENDER_COND_ON) {
        O2N_INFO("frame pacing: %lu.%lu times a frame a render condition of the game's (for "
                 "occlusion tests); in these frames they %s (gpu_render_condition %s)",
                 TENTHS(g_rc.sets * 10 / n),
                 rc_counts() ? "reached the GPU" : "were left out (everything drawn)",
                 g_rc.mode == O2N_RENDER_COND_ON    ? "on"
                 : g_rc.mode == O2N_RENDER_COND_OFF ? "off"
                                                             : "alternate");
    }
    fp_ahead_log(n);
    static uint64_t addr_last[3];
    const uint64_t slow = grown_at(&addr_last[0], &g_nvn_addr.slow);
    const uint64_t walks = grown_at(&addr_last[1], &g_nvn_addr.walks);
    const uint64_t ticks = grown_at(&addr_last[2], &g_nvn_addr.ticks);
    O2N_INFO("frame pacing: %lu.%lu buffer addresses a frame share 2 MiB with pool memory; for "
             "%lu.%lu every pool was searched, as the index of GPU blocks (%u entries%s) lacked "
             "them: %lu.%lu ms a frame on the game's threads",
             TENTHS(slow * 10 / n), TENTHS(walks * 10 / n), g_nvn_gpu_spans.n,
             g_nvn_gpu_spans.lost ? " and took no more" : "", TENTHS(ms10(ticks, n)));
    fp_clear_skip_log(n);

    const uint64_t read = w->with_frames[1];
    uint16_t order[FP_PASS_LINES];
    /* First one line for a pass that was drawn at several sizes. */
    o2n_pt_merge_sizes(&g_passes, fp_keep_after());
    const uint32_t lines = o2n_pt_order(&g_passes, order, FP_PASS_LINES);
    uint64_t all = 0, shown = 0;
    for (uint32_t i = 0; i < O2N_PT_SHAPES; i++) {
        all += g_passes.e[i].ticks;
    }
    for (uint32_t i = 0; i < lines; i++) {
        shown += g_passes.e[order[i]].ticks;
        fp_pass_entry_log(order[i], n, read, all);
    }
    if (shown < all) {
        O2N_INFO("frame pacing:   sets not listed took %lu.%02lu ms a frame (%lu%%)",
                 HUNDREDTHS(read && g_fp.tpm ? gpu_ms100(all - shown, read) : 0),
                 UL((all - shown) * 100 / all));
    }
    /* Both use the names in the table. */
    ds_window_log();
    o2n_pt_reset(&g_passes);
}
