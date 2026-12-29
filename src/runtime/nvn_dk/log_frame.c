/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

size_t o2n_nvn_lows_text(char *out, size_t outsz)
{
    const int len = g_ft_all.n ? o2n_ft_text(&g_ft_all, out, outsz) : 0;
    return len > 0 && (size_t)len < outsz ? (size_t)len : 0;
}

/* The game's occlusion counts (g_sc), and the last of them one by one, by
   the present after which they were asked for. */
static void fp_samples_log(void)
{
    if (!g_sc.now.n && !g_sc.now.nocpu && !g_sc.now.lost) {
        return;
    }
    O2N_INFO_LONG("frame pacing: sample counts (the game's occlusion queries): the game read %lu, "
                  "each after the GPU was past it: from %lu to %lu, with %lu times 0. It was at "
                  "most %u present(s) after the frame that asked. %lu had their old timestamp "
                  "still (the GPU's write did not show there), %lu were not in CPU memory, and %lu "
                  "did not come in time",
                  UL(g_sc.now.n), UL(g_sc.now.min), UL(g_sc.now.max), UL(g_sc.now.zero),
                  g_sc.now.lag_max, UL(g_sc.now.same_ts), UL(g_sc.now.nocpu), UL(g_sc.now.lost));
    char buf[512];
    Text t = text_in(buf, sizeof(buf));
    const uint32_t count = g_sc.nlast < SC_LAST ? g_sc.nlast : SC_LAST;
    uint32_t before = 0;
    for (uint32_t i = 0; i < count && text_room(&t, 56); i++) {
        const uint32_t at = (g_sc.nlast - count + i) % SC_LAST, gen = g_sc.last[at].gen;
        if (i == 0 || gen != before) {
            text_add(&t, "%safter present %u:", i ? "; " : "", gen);
        }
        before = gen;
        text_add(&t, " %lu", UL(g_sc.last[at].samples));
    }
    O2N_INFO_LONG("frame pacing: the %u newest sample counts, oldest request first: %s", count,
                  buf);
    memset(&g_sc.now, 0, sizeof(g_sc.now));
}

/* The present gate, or fps_limit alone. */
static void fp_gate_log(void)
{
    if (!nvn_pgate_on()) {
        if (g_o2n_gfx.fps_limit) {
            O2N_INFO("frame pacing: fps_limit %u holds the game thread up before a present until "
                     "1/%u s has passed since the last; the times above contain that",
                     g_o2n_gfx.fps_limit, g_o2n_gfx.fps_limit);
        }
        return;
    }
    static uint64_t unshown_last, dropped_last, recs_last, full_last, held_last, sent_last;
    const NvnGateCounts gate = nvn_pgate_counts();
    O2N_INFO_LONG("frame pacing: present gate: it now shows 1 frame in %u (for fps_limit %u: from "
                  "1 in %u to 1 in %u; raised %lu times so far, lowered %lu, %lu hitches not "
                  "counted). Shown frames that ended a group of 1: %lu, of 2: %lu, of 3: %lu, of "
                  "4: %lu. Frames not shown made %lu submits, and %lu of their records were left "
                  "out",
                  __atomic_load_n(&g_nvn_gate.k, __ATOMIC_RELAXED), g_o2n_gfx.fps_limit,
                  o2n_pgate_k_min(g_o2n_gfx.fps_limit, g_nvn_gate.k_max), g_nvn_gate.k_max,
                  UL(g_pg.ctl.ups), UL(g_pg.ctl.downs), UL(g_pg.ctl.hitches), UL(g_pg.groups[1]),
                  UL(g_pg.groups[2]), UL(g_pg.groups[3]), UL(g_pg.groups[4]),
                  UL(grown(&unshown_last, g_pg.unshown_submits)),
                  UL(grown(&dropped_last, g_pg.dropped_records)));
    memset(g_pg.groups, 0, sizeof(g_pg.groups));
    /* In two lines: a log line holds O2N_LOG_LINE_MAX. */
#define PART(p) UL(g_un_work[p].ran), UL(g_un_work[p].left_out)
    O2N_INFO_LONG("frame pacing: present gate: work of frames not shown, run / left out: passes "
                  "%lu / %lu, dispatches %lu / %lu, clears of textures %lu / %lu and of buffers "
                  "%lu / %lu, resolves %lu / %lu",
                  PART(UN_PASS), PART(UN_CS), PART(UN_CLEAR), PART(UN_BUF), PART(UN_RESOLVE));
#undef PART
    const char *const rule =
        g_nvn_gate.nkeep ? "the shaders of present_gate_keep, and new work (it is among the passes "
                           "and texture clears above)"
                         : "all that not each of the last 30 shown frames did";
    O2N_INFO("frame pacing: present gate: what runs is %s (%lu kept draws). So far %lu frames had "
             "to wait for one the game shows itself, and %lu were shown for the gate alone",
             rule, UL(g_un_work[UN_DRAW].ran), UL(gate.waited), UL(gate.forced));
    const uint64_t recs = grown(&recs_last, g_rp[1].recs), full = grown(&full_last, g_un_recs.full);
    const uint64_t quick = recs > full ? recs - full : 0;
    O2N_INFO("frame pacing: present gate: of the %lu records of frames not shown %lu only passed "
             "by (state, bindings and draws left out); %lu state records were held back, and %lu "
             "of the values in them sent later",
             UL(recs), UL(quick), UL(grown(&held_last, g_un_recs.held)),
             UL(grown(&sent_last, g_un_recs.sent)));
    /* These two tables are never set back: a line once there was one. */
    const uint64_t too_many = g_un_new.past, lost = g_shown_did.lost;
    if (too_many) {
        O2N_INFO("frame pacing: present gate: a group of frames not shown had more than %u new "
                 "keys %lu times so far, and those past that were new only once",
                 UN_NEW_KEYS, UL(too_many));
    }
    if (lost) {
        O2N_INFO("frame pacing: present gate: the table of what shown frames did was full, and "
                 "lost %lu keys since the start", UL(lost));
    }
    memset(g_un_work, 0, sizeof(g_un_work));
}

/* Presents by swap interval, and the game's own frame steps. */
static void fp_steps_log(void)
{
    enum { INTERVALS = 5 }; /* 0 to 3 refreshes, and more */
    static uint64_t interval_last[INTERVALS], changes_last;
    uint64_t by_interval[INTERVALS];
    (void)all_grown(interval_last, g_sc_intervals.by, by_interval, INTERVALS);
    O2N_INFO("frame pacing: presents shown for 1 refresh: %lu, for 2: %lu, for 3: %lu, for 4 or "
             "more: %lu; the interval changed %lu times",
             UL(by_interval[1]), UL(by_interval[2]), UL(by_interval[3]), UL(by_interval[4]),
             UL(grown(&changes_last, g_sc_intervals.changes)));
    if (!nvn_steps_on()) {
        return;
    }
    static uint64_t steps_last[O2N_PGATE_KMAX + 1], gaps_last;
    const NvnStepCounts now = nvn_steps_counts();
    uint64_t steps[O2N_PGATE_KMAX + 1];
    for (uint32_t i = 0; i <= O2N_PGATE_KMAX; i++) {
        steps[i] = grown(&steps_last[i], now.by_k[i]);
    }
    O2N_INFO("frame pacing: frame steps: %lu frames of one step of the game, %lu of two, %lu of "
             "three, %lu of four (fps_limit %u: from %u to %u steps, a frame held for %u "
             "refresh(es)); after a gap %lu began anew",
             UL(steps[1]), UL(steps[2]), UL(steps[3]), UL(steps[4]), g_o2n_gfx.fps_limit,
             now.k_min, now.k_max, now.k_min, UL(grown(&gaps_last, now.gaps)));
    enum { PLACES = 8 }; /* that the line has room for */
    NvnOneStep one;
    nvn_steps_one_take(&one);
    char buf[PLACES * 24 + 1];
    Text t = text_in(buf, sizeof(buf));
    uint32_t places = 0;
    for (uint32_t i = 0; i < NVN_STEP_PLACES && places < PLACES; i++) {
        if (one.count[i]) {
            text_add(&t, "%s0x%x %u", places++ ? ", " : "", one.place[i], one.count[i]);
        }
    }
    if (!places && !one.none && !one.other && !one.hidden) {
        return;
    }
    O2N_INFO_LONG("frame pacing: frame steps: where the frames of one step come from, as an offset "
                  "the profile's code gives: %s%sno place %u, places past these %u; the present "
                  "gate had begun %u of the frames as not shown",
                  buf, places ? "; " : "", one.none, one.other, one.hidden);
}

/* The scene's GPU time (sgt_frame) and the runtime's own scene size. */
static void fp_scene_log(void)
{
    if (g_nvn_gpu_time.fps) {
        const uint32_t fps = sgt_fps_now();
        const uint64_t reads = __atomic_load_n(&g_nvn_gpu_time.reads, __ATOMIC_RELAXED);
        const uint64_t frames = g_sgt.now.n ? g_sgt.now.n : 1;
        O2N_INFO_LONG("frame pacing: scene GPU time for the %s resolution controller: %lu shown "
                      "frames were timed, with %lu.%lu ms on the GPU on average and %lu.%lu ms at "
                      "most, where %u fps leave %lu.%lu ms. %lu.%lu ms on average came on top for "
                      "the time the GPU does not run (from the %lu frames that were late). Not "
                      "timed: %lu hitches, and %lu frames with too many timestamps. The controller "
                      "read the figure %lu times. Holds so far: %lu for frames over the budget, "
                      "%lu under it",
                      g_nvn_live.on ? "runtime's" : "game's", UL(g_sgt.now.n),
                      TENTHS(g_sgt.now.sum_us / frames / 100), TENTHS(g_sgt.now.max_us / 100), fps,
                      TENTHS(1000000u / fps / 100), TENTHS(g_sgt.now.rest_us / frames / 100),
                      UL(g_sgt.now.late), UL(g_sgt.now.hitches), UL(g_sgt.now.full),
                      UL(grown(&g_sgt.reads_before, reads)),
                      UL(__atomic_load_n(&g_nvn_gpu_time.holds[0], __ATOMIC_RELAXED)),
                      UL(__atomic_load_n(&g_nvn_gpu_time.holds[1], __ATOMIC_RELAXED)));
        memset(&g_sgt.now, 0, sizeof(g_sgt.now));
    }
    if (g_nvn_live.on) {
        const uint64_t size = __atomic_load_n(&g_nvn_live.size, __ATOMIC_ACQUIRE);
        O2N_INFO("frame pacing: the live scene size is %ux%u, after %lu steps down and %lu up",
                 (unsigned)(uint32_t)size, (unsigned)(size >> 32),
                 UL(__atomic_load_n(&g_nvn_live.moves[0], __ATOMIC_RELAXED)),
                 UL(__atomic_load_n(&g_nvn_live.moves[1], __ATOMIC_RELAXED)));
    }
}

static ReplaySum replay_grown(ReplaySum *last, const ReplaySum *total)
{
    const ReplaySum before = *last;
    *last = *total;
    return (ReplaySum){.n = total->n - before.n,
                       .ticks = total->ticks - before.ticks,
                       .recs = total->recs - before.recs};
}

/* The replay of the game's submits, the lists it sent early, and the gaps
   the GPU had between them. */
static void fp_replay_log(uint64_t n)
{
    static uint64_t lists_last, lists_un_last, dry_last, skipped_last, waited_last;
    const uint64_t lists = grown(&lists_last, g_split_lists);
    const uint64_t lists_un = grown(&lists_un_last, g_split_lists_un);
    const uint64_t dry = grown(&dry_last, g_split_dry);
    O2N_INFO_LONG("frame pacing: early lists (the replay of a submit gives the GPU what it has "
                  "after 0.5 ms and then each 1.5 ms, or after 0.3 ms if the GPU has run dry): "
                  "%lu.%lu a frame, of which %lu.%lu in frames not shown and %lu.%lu sent early "
                  "for a dry GPU",
                  TENTHS(lists * 10 / n), TENTHS(lists_un * 10 / n), TENTHS(dry * 10 / n));
    static ReplaySum rp_last[2]; /* frames shown, and not shown */
    const ReplaySum shown = replay_grown(&rp_last[0], &g_rp[0]);
    const ReplaySum hidden = replay_grown(&rp_last[1], &g_rp[1]);
    const uint64_t skipped = grown(&skipped_last, g_passed_told.by_report);
    const uint64_t waited = grown(&waited_last, g_passed_told.by_fence);
    /* At 19.2 MHz 1920 ticks are a tenth of a millisecond, and 12 are 625 ns. */
#define SIDE(s)                                                                                    \
    TENTHS((s).n * 10 / n), TENTHS((s).ticks / 1920 / n), UL((s).recs / n),                        \
        UL((s).recs ? (s).ticks * 625 / 12 / (s).recs : 0)
    O2N_INFO_LONG("frame pacing: replay of the game's submits, in a frame: %lu.%lu submits took "
                  "%lu.%lu ms with %lu records (each %lu ns) for frames shown, %lu.%lu submits "
                  "%lu.%lu ms with %lu records (each %lu ns) for frames not shown. Of the waits "
                  "for fences %lu.%lu were known to be over by the lists' progress reports, and "
                  "%lu.%lu were made",
                  SIDE(shown), SIDE(hidden), TENTHS(skipped * 10 / n), TENTHS(waited * 10 / n));
#undef SIDE
    const FpWindow *w = &g_fp.w;
    const uint64_t gaps = w->gap_n ? w->gap_n : 1, edges = w->edge_n ? w->edge_n : 1;
    /* scripts/pacing.py reads the first figure. */
    O2N_INFO_LONG("frame pacing: GPU gaps, ms a frame without timed work on the queue that "
                  "presents: %lu.%lu from a frame's end to the next one's first submit, %lu.%lu "
                  "between submits, %lu.%lu between a submit's early lists, as the replay was "
                  "behind the GPU (%lu.%lu of that in frames not shown). Work of other queues, the "
                  "present's copy and waits for fences are in them too (%lu and %lu frames read)",
                  TENTHS(gpu_ms10(w->gap_edge, edges)),
                  TENTHS(gpu_ms10(w->gap_submit, gaps)),
                  TENTHS(gpu_ms10(w->gap_split, gaps)),
                  TENTHS(gpu_ms10(w->gap_split_un, gaps)), UL(w->edge_n), UL(w->gap_n));
}

/* How busy the GPU and the service thread were, and the GPU's clock. */
static void fp_busy_log(uint64_t n)
{
    const FpWindow *w = &g_fp.w;
    const uint64_t *op_ns = &w->tot[TOT_NC];
    uint64_t service = 0;
    for (const uint64_t *ns = op_ns; ns < op_ns + NC_OPS; ns++) {
        service += *ns;
    }
    /* The kinds that took the most of it. */
    uint32_t most[3];
    fp_top_ops(op_ns, most, 3);
#define KIND(i)                                                                                    \
    call_name(most[i], "none"), TENTHS(most[i] < NC_OPS ? ns_ms10(op_ns[most[i]], n) : 0)
    const uint64_t read = n - w->late;
    O2N_INFO_LONG("frame pacing: GPU busy %lu.%lu %s a frame (at %lu GPU ticks per ms; not read: "
                  "%lu frames, not timed: %lu submits); the service thread worked %lu.%lu ms a "
                  "frame, the most of it on %s %lu.%lu, %s %lu.%lu and %s %lu.%lu",
                  TENTHS(read ? gpu_ms10(w->busy, read) : 0), g_fp.tpm ? "ms" : "kticks",
                  UL(g_fp.tpm), UL(w->late), UL(w->untimed), TENTHS(ns_ms10(service, n)),
                  KIND(0), KIND(1), KIND(2));
#undef KIND
    if (w->behind.frames) {
        const int64_t lo = w->behind.least / 100000, hi = w->behind.most / 100000;
        /* Up to the ms read by scripts/pacing.py. */
        O2N_INFO("frame pacing: GPU clock: on the CPU's clock the GPU ended a frame %s%ld.%ld to "
                 "%s%ld.%ld ms after its present (%lu frames; near 0 when the two clocks began "
                 "together)",
                 lo < 0 ? "-" : "", labs((long)lo) / 10, labs((long)lo) % 10, hi < 0 ? "-" : "",
                 labs((long)hi) / 10, labs((long)hi) % 10, UL(w->behind.frames));
    }
}

/* What the threads waited for. */
static void fp_waits_log(uint64_t n)
{
    const uint64_t *t = g_fp.w.tot;
    if (g_serial.mode) { /* in any of its modes */
        O2N_INFO("frame pacing: gpu_serialize, in a frame: %lu.%lu waits of %lu.%lu ms together "
                 "for queues with work since the wait before, %lu.%lu of %lu.%lu ms for queues "
                 "without",
                 TENTHS(t[TOT_SER_SENT_N] * 10 / n), TENTHS(ms10(t[TOT_SER_SENT], n)),
                 TENTHS(t[TOT_SER_IDLE_N] * 10 / n), TENTHS(ms10(t[TOT_SER_IDLE], n)));
    }
    const uint64_t present_ns = t[TOT_NC + NC_PRESENT];
    /* Two lines, each whole for scripts/pacing.py. */
    O2N_INFO("frame pacing: lazy memory: %lu blocks mapped for the GPU, %lu faults, %lu pauses to "
             "reclaim, %lu chunks unpacked (%lu.%lu ms a frame), %lu pauses because memory had run "
             "out",
             UL(t[TOT_BLOCKS]), UL(t[TOT_FAULTS]), UL(t[TOT_PAUSES]), UL(t[TOT_ZBACK]),
             TENTHS(ns_ms10(t[TOT_ZBACK_NS], n)), UL(t[TOT_RELIEF]));
    O2N_INFO("frame pacing: the game's threads waited %lu.%lu ms a frame for service calls and "
             "%lu.%lu ms for the GPU or the screen (of the service's time %lu.%lu went to "
             "presents, %lu.%lu to sync polls)",
             TENTHS(ms10(t[TOT_WAIT_RPC], n)), TENTHS(ms10(t[TOT_WAIT_GPU], n)),
             TENTHS(ns_ms10(present_ns, n)), TENTHS(ns_ms10(t[TOT_NC + NC_SYNC_POLL], n)));
    if (g_nvn_present_game) {
        const uint64_t aside = t[TOT_PP_N];
        /* scripts/pacing.py reads the first figure. */
        O2N_INFO("frame pacing:   included there: %lu.%lu ms a frame until a window texture was "
                 "free (gpu_present_wait game, %lu.%lu waits); %lu.%lu presents a frame found no "
                 "swapchain image and went behind later work, for %lu.%lu ms each",
                 TENTHS(ms10(t[TOT_WIN_TICKS], n)), TENTHS(t[TOT_WIN_N] * 10 / n),
                 TENTHS(aside * 10 / n), TENTHS(aside ? ms10(t[TOT_PP_TICKS], aside) : 0));
    }
    O2N_INFO_LONG("frame pacing: a present took %lu.%lu ms a frame in the service: %lu.%lu for a "
                  "free swapchain image (there are %u), %lu.%lu for command memory, %lu.%lu in "
                  "dkQueuePresentImage, and the copy. Other submits waited %lu.%lu ms a frame for "
                  "command memory. A frame uses %lu KiB of it, from a ring of %u KiB on the first "
                  "queue and %u KiB on the others",
                  TENTHS(ns_ms10(present_ns, n)), TENTHS(ms10(t[TOT_ACQUIRE], n)), g_pres.images,
                  TENTHS(ms10(t[TOT_PRING], n)), TENTHS(ms10(t[TOT_QPRESENT], n)),
                  TENTHS(ms10(t[TOT_RINGWAIT] - t[TOT_PRING], n)),
                  UL(t[TOT_RING] * (RING_SLICE >> 10) / n), RING_MAIN * RING_SLICE >> 10,
             RING_OTHER * RING_SLICE >> 10);
    O2N_INFO("frame pacing: each frame %lu.%lu ms went to reads of the RomFS, %lu.%lu ms to pauses "
             "for reclaims and %lu.%lu ms to the sleep of fps_limit",
             TENTHS(ms10(t[TOT_ROMFS], n)), TENTHS(ns_ms10(t[TOT_PAUSE_NS], n)),
             TENTHS(ms10(t[TOT_LIMIT], n)));
    if (o2n_nvn_present_pacing()) {
        static uint64_t ticks_last, presents_last;
        const uint64_t slept = grown_at(&ticks_last, &g_o2n_gfx.pace_ticks);
        const uint64_t paced = grown_at(&presents_last, &g_o2n_gfx.pace_presents);
        O2N_INFO("frame pacing: present pacing: %lu.%lu ms of that sleep a frame, behind %lu of "
                 "%lu presents; it is at %lu.%lu ms now, and was halved %lu times since the start",
                 TENTHS(ms10(slept, n)), UL(paced), UL(n),
                 TENTHS(__atomic_load_n(&g_o2n_gfx.pace_now_us, __ATOMIC_RELAXED) / 100u),
                 UL(__atomic_load_n(&g_o2n_gfx.pace_backoffs, __ATOMIC_RELAXED)));
    }
}

/* The game's recorder and the memory it asks the game for. Game threads add
   these up. */
static void fp_recorder_log(uint64_t n)
{
    const uint64_t *t = g_fp.w.tot;
    const O2nNvnCbStats *s = &g_o2n_nvn_rec.stats;
    O2N_INFO("frame pacing: on the CPU the game's presenting thread needed %lu.%lu ms a frame, for "
             "everything between two presents but waits and the sleep of fps_limit",
             TENTHS(ms10(t[TOT_PCPU], n)));
    O2N_INFO_LONG("frame pacing: the game, in a frame: %lu.%lu SVC calls (of them ArbitrateLock "
                  "%lu.%lu, ArbitrateUnlock %lu.%lu, WaitForAddress %lu.%lu, SignalToAddress "
                  "%lu.%lu, SleepThread %lu.%lu), %lu.%lu recordings ended with %lu KiB of "
                  "records, and %lu.%lu calls of its memory callbacks (%lu.%lu more for control "
                  "memory) that took %lu.%lu ms, all threads together, the longest %lu.%lu ms",
                  TENTHS(t[TOT_SVC_ALL] * 10 / n), TENTHS(t[TOT_SVC + FP_SVC_LOCK] * 10 / n),
                  TENTHS(t[TOT_SVC + FP_SVC_UNLOCK] * 10 / n), TENTHS(t[TOT_SVC + FP_SVC_WAIT] * 10 / n),
                  TENTHS(t[TOT_SVC + FP_SVC_SIGNAL] * 10 / n), TENTHS(t[TOT_SVC + FP_SVC_SLEEP] * 10 / n),
                  TENTHS(t[TOT_RECS] * 10 / n), UL((t[TOT_REC_BYTES] >> 10) / n),
                  TENTHS(t[TOT_CB_CMD] * 10 / n), TENTHS(t[TOT_CB_CTL] * 10 / n),
                  TENTHS(ms10(t[TOT_CB_TICKS], n)), TENTHS(ms10(g_fp.w.cb_max, 1)));
    if (g_o2n_nvn_rec.remember) {
        static uint64_t raised_last, bytes_last;
        const uint64_t raised = grown_at(&raised_last, &s->raised);
        const uint64_t bytes = grown_at(&bytes_last, &s->raised_bytes);
        O2N_INFO("frame pacing: nvn_command_ask remember: %lu.%lu times a frame the first request "
                 "for command memory was for as much as the last round used, %lu bytes on average",
                 TENTHS(raised * 10 / n), UL(raised ? bytes / raised : 0));
    }
    const bool spills_now = __atomic_load_n(&g_o2n_nvn_rec.spill, __ATOMIC_RELAXED);
    if (spills_now || g_o2n_nvn_rec.spill_alt) {
        static uint64_t spills_last, bytes_last, fails_last;
        const uint64_t spills = grown_at(&spills_last, &s->spills);
        const uint64_t bytes = grown_at(&bytes_last, &s->spill_bytes);
        const uint64_t fails = grown_at(&fails_last, &s->spill_fails);
        const uint32_t held = RLX(g_spill.now);
        const uint32_t held_most = RLX(g_spill.most);
        O2N_INFO_LONG("frame pacing: command memory (nvn_command_ask %s, %s in these frames): "
                      "%lu.%lu times a frame the runtime gave a block of its own and did not call "
                      "the game's memory callback, for %lu KiB of records a frame; %lu.%lu times "
                      "it had none. It holds %u blocks now, and held %u at most",
                      g_o2n_nvn_rec.spill_alt ? "alternate" : "spill", spills_now ? "on" : "off",
                      TENTHS(spills * 10 / n), UL((bytes >> 10) / n), TENTHS(fails * 10 / n),
                      held, held_most);
    }
    static uint64_t bad_last, zero_last;
    const uint64_t bad = grown_at(&bad_last, &s->call_fails);
    const uint64_t zero = grown_at(&zero_last, &s->call_zero);
    if (bad) {
        O2N_INFO("frame pacing: %lu times in these frames the game called or copied a command list "
                 "that does not exist, %lu times by handle 0, which stands for a recording without "
                 "an end",
                 UL(bad), UL(zero));
    }
    const uint64_t alone = g_fp.w.scpu_n;
    if (alone) {
        O2N_INFO_LONG("frame pacing: present gate: the presenting thread ran %lu.%lu ms for a "
                      "shown frame alone, which is one step of the game and its draw, from the "
                      "gate to the present (%lu groups). For %u groups in a row one frame fewer "
                      "would have fit in the refreshes with a quarter to spare; it takes %u",
                      TENTHS(ms10(g_fp.w.scpu, alone)), UL(alone), g_pg.ctl.spare,
                      g_pg.ctl.spare_need);
    }
}

/* Queued queue work (NvnPost). */
static void fp_post_log(uint64_t n)
{
    static uint64_t posts_last[5], sync_last, long_last, broken_last, ring_last, full_last,
        present_last, early_last, made_last, deferred_last, waited_last[NC_OPS];
    uint64_t posts[5];
    for (uint32_t i = 0; i < 5; i++) {
        posts[i] = grown_at(&posts_last[i], &g_nvn_post.stat.queued[i]) * 10 / n;
    }
    char buf[160];
    Text t = text_in(buf, sizeof(buf));
    uint64_t waited[NC_OPS];
    (void)all_grown(waited_last, g_post_waited, waited, NC_OPS);
    for (uint32_t op = 0; op < NC_OPS && text_room(&t, 40); op++) {
        if (waited[op]) {
            text_add(&t, " %s %lu", call_name(op, "other"), UL(waited[op]));
        }
    }
    const bool posting = __atomic_load_n(&g_nvn_post.on, __ATOMIC_RELAXED);
    const uint64_t early = grown(&early_last, g_post_early);
    const uint64_t made = grown(&made_last, g_post_early_made);
    const uint64_t deferred = grown(&deferred_last, g_post_deferred);
    const uint32_t queued_most =
        __atomic_exchange_n(&g_nvn_post.stat.presents_most, 0u, __ATOMIC_RELAXED);
    const uint32_t list_most = __atomic_exchange_n(&g_nvn_post.stat.longest, 0u, __ATOMIC_RELAXED);
    const uint64_t sync = grown_at(&sync_last, &g_nvn_post.stat.not_queued);
    const uint64_t too_long = grown_at(&long_last, &g_nvn_post.stat.too_long);
    const uint64_t broken = grown_at(&broken_last, &g_nvn_post.stat.broken);
    const uint64_t no_room = grown_at(&ring_last, &g_nvn_post.stat.no_room);
    const uint64_t full = grown_at(&full_last, &g_nvn_post.stat.full_waits);
    const uint64_t behind = grown_at(&present_last, &g_nvn_post.stat.present_waits);
    O2N_INFO_LONG("frame pacing: queue work the game does not wait for is %s: %lu.%lu submits, "
                  "%lu.%lu fences, %lu.%lu queue waits, %lu.%lu presents and %lu.%lu finalizes a "
                  "frame. The game did wait for %lu: %lu had a control list too long to copy, %lu "
                  "one that does not read as a list, %lu no room in the copy ring (the longest "
                  "copied has %u pieces). %lu waited for a free place. At most %u presents were "
                  "queued at once, %lu waited for one before. Answered ahead of the queue, in a "
                  "frame: %lu.%lu sync waits, %lu.%lu pool ranges and textures. %lu.%lu sync "
                  "waits a frame let later work run before the GPU passed their fence. Service "
                  "calls that waited for the queue:%s",
                  posting ? "on" : "off",
                  TENTHS(posts[0]), TENTHS(posts[1]), TENTHS(posts[2]), TENTHS(posts[3]),
                  TENTHS(posts[4]), UL(sync), UL(too_long), UL(broken), UL(no_room), list_most,
                  UL(full), queued_most, UL(behind), TENTHS(early * 10 / n), TENTHS(made * 10 / n),
                  TENTHS(deferred * 10 / n), t.len ? buf : " none");
}

/* The thread that reads shaders ahead (g_pf), and how much time it has. */
static void fp_prefetch_log(void)
{
    O2N_INFO_LONG("frame pacing: shaders read ahead since the start: %lu, and %lu reads that "
                  "failed; %lu loads had theirs ready, %lu waited for it (%lu ms in all), %lu "
                  "read it themselves. Not used: %lu dropped, %lu evicted, and %lu not read as "
                  "the runtime's heap was short",
                  UL(g_pf.asked), UL(g_pf.failed_reads), UL(g_pf.found), UL(g_pf.waited),
                  fp_ms(g_pf.wait_ticks), UL(g_pf.own), UL(g_pf.dropped), UL(g_pf.evicted),
                  UL(g_pf.heap_skips));
    if (g_pf.reads) {
        const uint64_t queued = armTicksToNs(g_pf.queue_ticks) / g_pf.reads / 1000u;
        const uint64_t reading = armTicksToNs(g_pf.read_ticks) / g_pf.reads / 1000u;
        const uint64_t unpack = armTicksToNs(g_pf.unpack_ticks) / g_pf.reads / 1000u;
        O2N_INFO("frame pacing: the thread that reads ahead has read %lu shaders since the start; "
                 "on average one waited %lu.%03lu ms for its turn, and its read took %lu.%03lu ms, "
                 "%lu.%03lu of them to unpack it. Loads that read themselves unpacked for %lu ms",
                 UL(g_pf.reads), UL(queued / 1000), UL(queued % 1000), UL(reading / 1000),
                 UL(reading % 1000), UL(unpack / 1000), UL(unpack % 1000),
                 fp_ms(g_loads.unpack_ticks));
    }
    O2N_INFO("frame pacing: how long before its first load a shader was registered: %lu under 50 "
             "ms, %lu under 1 s, %lu under 10 s, %lu longer, and %lu not at all",
             UL(g_gap[0]), UL(g_gap[1]), UL(g_gap[2]), UL(g_gap[3]), UL(g_gap[4]));
}

/* Shader loads. */
static void fp_loads_log(uint64_t n)
{
    const uint64_t *t = g_fp.w.tot;
    O2N_INFO("frame pacing: %lu shaders were loaded, in %lu.%lu ms a frame, of which %lu.%lu went "
             "to reading the shader pack; %lu GPU blocks were made, in %lu.%lu ms a frame. Since "
             "the start %lu of %lu loads found theirs loaded before (%u kept)",
             UL(t[TOT_LOAD_N]), TENTHS(ms10(t[TOT_LOAD], n)), TENTHS(ms10(t[TOT_LOAD_READ], n)),
             UL(t[TOT_BLOCKS]), TENTHS(ms10(t[TOT_BLOCK_TICKS], n)), UL(g_loads.reused), UL(g_loads.n),
             g_kept.n);
    /* Its thread counts under the lock. The three lines belong together. */
    if (!g_pf.up) {
        fp_prefetch_log();
        return;
    }
    mutexLock(&g_pf.lock);
    fp_prefetch_log();
    mutexUnlock(&g_pf.lock);
}

/* The settings on "alternate" change, one at a time in a fixed order: the k-th
   of them every 2^k summaries, so that with several every combination of them
   has summaries of its own. This is at a present, so whole frames have one
   value. */
static void fp_alternate(uint32_t windows)
{
    const struct {
        bool alternates;
        bool *on;
    } s[] = {
        {g_barrier_l2.mode == O2N_BARRIER_L2_ALTERNATE, &g_barrier_l2.on},
        {g_cs.option.mode == O2N_CLEAR_SKIP_ALTERNATE, &g_cs.option.on},
        {g_target_barrier.mode == O2N_TARGET_BARRIER_ALTERNATE, &g_target_barrier.on},
        {g_sa.mode == O2N_SYNC_AHEAD_ALTERNATE, &g_sa.on},
        {g_rc.mode == O2N_RENDER_COND_ALTERNATE, &g_rc.left_out},
        /* Game threads read these: in the gate at a lock wait, in the
           recorder when a command buffer is out of memory. */
        {g_o2n_lock_spin.mode == O2N_LOCK_SPIN_ALTERNATE, &g_o2n_lock_spin.on},
        {g_o2n_nvn_rec.spill_alt, &g_o2n_nvn_rec.spill},
    };
    uint32_t every = 1;
    for (uint32_t i = 0; i < sizeof(s) / sizeof(s[0]); i++) {
        if (!s[i].alternates) {
            continue;
        }
        if (windows % every == 0) {
            __atomic_store_n(s[i].on, !*s[i].on, __ATOMIC_RELAXED);
            if (s[i].on == &g_cs.option.on) {
                /* It would leave a clear out by what was before. */
                cs_drop();
            }
        }
        every *= 2;
    }
    if (g_o2n_share3.alternates) {
        if (windows % every == 0) {
            o2n_gate_share3(!g_o2n_share3.on);
        }
        every *= 2;
    }
    if (g_fg_turns.mode == O2N_FG_TURNS_ALTERNATE) {
        if (windows % every == 0) {
            g_fg_turns.now = (g_fg_turns.now + 1) % O2N_FG_TURNS_ALTERNATE;
        }
        every *= 2;
    }
    /* And this at a frame fence. */
    if (g_fa.mode == O2N_FRAME_AHEAD_ALTERNATE && windows % every == 0) {
        __atomic_store_n(&g_nvn_fa.on, !g_nvn_fa.on, __ATOMIC_RELAXED);
    }
}

/* The next window starts: counts at 0. */
static void fp_window_next(void)
{
    static uint32_t windows;
    memset(&g_fp.w, 0, sizeof(g_fp.w));
    /* compute work and barriers, clears left out, vertex state, conditions */
    memset(&g_sum, 0, sizeof(g_sum));
    g_cs.skipped = g_rc.sets = 0;
    memset(g_cs.disarmed, 0, sizeof(g_cs.disarmed));
    /* gpu_sync_ahead, gpu_frame_ahead */
    g_sa.answers = g_sa.settles = g_sa.ticks = 0;
    g_nvn_fa.settles = g_nvn_fa.settle_ticks = 0;
    memset(g_fa.by_op, 0, sizeof(g_fa.by_op));
    __atomic_store_n(&g_nvn_fa.later, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa.answers, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa.prev_waits, 0, __ATOMIC_RELAXED);
    fp_alternate(++windows);
}

/* The end of a window that the log does not want to hear of. gpu_frame_ahead
   still learns from it which sync is the game's frame sync: at the second
   window at the earliest, as with a log (fp_cpu_log only takes its starting
   values at the first). */
static void fp_window_untold(void)
{
    if (g_fp.untold) {
        uint64_t most;
        (void)o2n_nvn_feed_pick(&most);
    }
    g_fp.untold = true;
}

/* The summary of the window. Tools parse these lines. */
static void fp_window_log(void)
{
    const FpWindow *w = &g_fp.w;
    const uint64_t n = w->frames;
    if (g_fp.untold) { /* the log came on during the run */
        g_fp.untold = false;
        O2N_INFO("frame pacing: this is the first summary of a run that began without a log: what "
                 "it counts from the summary before is counted from the start of the game here");
    }
    char lows[96];
    o2n_ft_text(&w->ft, lows, sizeof(lows));
    O2N_INFO("frame pacing: frames %lu-%lu: %lu.%lu ms between presents on average; under 20 ms "
             "%lu, 20-34 %lu, 34-50 %lu, 50-67 %lu, 67-100 %lu, 100-200 %lu, 200 or more %lu; %s",
             UL(w->first), UL(w->first + n + w->pauses - 1), TENTHS(ms10(w->cpu, n)),
             UL(w->hist[0]), UL(w->hist[1]), UL(w->hist[2]), UL(w->hist[3]), UL(w->hist[4]),
             UL(w->hist[5]), UL(w->hist[6]), lows);
    if (w->pauses) {
        O2N_INFO("frame pacing: %lu of these frames took %u s or more, as when the console sleeps: "
                 "left out of all figures here and of the run's frame times",
                 UL(w->pauses), (unsigned)FP_PAUSE_MS / 1000u);
    }
    const SceneSummary scene = scene_summary_take();
    if (scene.frames) {
        O2N_INFO("frame pacing: scene size (the viewport most draws went to) in %u frames: smallest "
                 "%ux%u, largest %ux%u, last %ux%u",
                 scene.frames, scene.min.w, scene.min.h, scene.max.w, scene.max.h, scene.last.w,
                 scene.last.h);
    }
    if (g_ts.mode == O2N_TS_NS) {
        static uint64_t done_last, lost_last, nocpu_last;
        const uint64_t done = grown(&done_last, g_ts.done);
        const uint64_t lost = grown(&lost_last, g_ts.lost);
        const uint64_t nocpu = grown(&nocpu_last, g_ts.nocpu);
        if (done || lost || nocpu) {
            O2N_INFO("frame pacing: %lu timestamps of GPU reports were turned into nanoseconds for "
                     "the game; %lu stayed as they were as the CPU cannot reach them, %lu as the "
                     "GPU was late",
                     UL(done), UL(nocpu), UL(lost));
        }
    }
    if (g_frame_gen_on && g_fg_turns.mode != O2N_FG_TURNS_OFF) {
        o2n_fgpace_turns_log(g_fg_turns.now);
    }
    o2n_fgpace_log(g_pic_timing);
    fp_samples_log();
    fp_gate_log();
    fp_steps_log();
    fp_scene_log();
    fp_replay_log(n);
    fp_busy_log(n);
    fp_waits_log(n);
    fp_recorder_log(n);
    fp_cpu_log(n);
    fp_post_log(n);
    uint32_t mhz[3];
    clocks_read(mhz);
    if (mhz[0] || mhz[1] || mhz[2]) {
        O2N_INFO("frame pacing: clock speeds at the moment: CPU %u MHz, GPU %u MHz, memory %u MHz "
                 "(chosen by the system or a clock tool; two runs compare only if these agree)",
                 mhz[0], mhz[1], mhz[2]);
    }
    fp_loads_log(n);
    o2n_up_window_log(n);
    fp_pass_log(n);
    oq_window_log();
    fp_texel_sites_log(n);
}

/* The window is over. Its summary only goes to the log, and takes a tour of
   the cores, requests to the system and questions about each game thread:
   without info lines in the log it is not made. */
static void fp_window_end(void)
{
    const FpWindow *w = &g_fp.w;
    const uint64_t wall_ns = armTicksToNs(w->tick1 - w->tick0);
    if (w->gpu1 > w->gpu0 && wall_ns >= 1000000u) {
        g_fp.tpm = (w->gpu1 - w->gpu0) * 1000000u / wall_ns;
    }
    if (log_keeps(O2N_LOG_INFO)) {
        fp_window_log();
    } else {
        fp_window_untold();
    }
    fp_window_next();
}
