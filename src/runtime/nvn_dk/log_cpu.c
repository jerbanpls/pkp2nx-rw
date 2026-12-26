/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* The CPU, GPU and memory clocks (clkrst, 8.0.0 and later). The system sets
   them, or a tool such as sys-clk; the runtime only chooses the handheld
   performance configuration at boot (boot.c handheld_clocks). Runs at other
   clocks do not compare, so summaries tell them. Opened at boot, as long as
   the runtime has its sm session, and kept: a reading is three requests. */
typedef struct Clocks {
    ClkrstSession of[3]; /* CPU, GPU, memory */
    uint32_t open;       /* of these sessions: all, or none */
} Clocks;
static Clocks g_clocks;

/* In MHz, 0 for what cannot be read. */
static void clocks_read(uint32_t mhz[3])
{
    for (uint32_t i = 0; i < 3; i++) {
        u32 hz = 0;
        const bool read = i < g_clocks.open && R_SUCCEEDED(clkrstGetClockRate(&g_clocks.of[i], &hz));
        mhz[i] = read ? (hz + 500000u) / 1000000u : 0;
    }
}

/* Opens a session for each clock, or leaves none open and the service closed. */
static Result clocks_start(Clocks *c)
{
    static const PcvModuleId k_modules[3] = {PcvModuleId_CpuBus, PcvModuleId_GPU,
                                             PcvModuleId_EMC};
    Result rc = clkrstInitialize();
    if (R_FAILED(rc)) {
        return rc;
    }
    while (c->open < 3) {
        rc = clkrstOpenSession(&c->of[c->open], k_modules[c->open], 3);
        if (R_FAILED(rc)) {
            break;
        }
        c->open++;
    }
    if (R_FAILED(rc)) {
        for (; c->open; c->open--) {
            clkrstCloseSession(&c->of[c->open - 1]);
        }
        clkrstExit();
    }
    return rc;
}

/* At boot, on the launcher's thread: long before the first summary. */
void o2n_nvn_clocks_open(void)
{
    const Result rc = clocks_start(&g_clocks);
    if (R_FAILED(rc)) {
        O2N_ERR("clocks: the frame pacing summaries leave them out, as clkrst failed (0x%x)", rc);
        return;
    }
    uint32_t at_boot[3];
    clocks_read(at_boot);
    O2N_INFO("clocks at boot: CPU %u MHz, GPU %u MHz, memory %u MHz (asked for by the system or a "
             "clock tool, not by the runtime)",
             at_boot[0], at_boot[1], at_boot[2]);
}

/* The CPU's part of a summary (o2n/cpuload.h). */
#define FP_CPU_GROUPS 16u

/* The CPU ticks thread h has run; false if the kernel does not say. */
static bool thread_ticks(Handle h, uint64_t *ticks)
{
    u64 t = 0;
    if (R_FAILED(svcGetInfo(&t, InfoType_ThreadTickCount, h, UINT64_MAX))) {
        return false;
    }
    *ticks = t;
    return true;
}

/* Core c's idle ticks, which the kernel tells only on the core itself: this
   thread goes there and stays. */
static Result core_idle(uint32_t c, uint64_t *ticks)
{
    const Result there = svcSetThreadCoreMask(CUR_THREAD_HANDLE, (s32)c, 1u << c);
    return R_FAILED(there) ? there
                           : svcGetInfo(ticks, InfoType_IdleTickCount, INVALID_HANDLE, c);
}

/* Each core's idle ticks. Core 3 is open to this thread only if the title's
   NPDM says so: *has3. */
static Result cores_idle(uint64_t idle[4], bool *has3)
{
    s32 home = 0;
    u64 mask = 0;
    *has3 = false;
    Result rc = svcGetThreadCoreMask(&home, &mask, CUR_THREAD_HANDLE);
    if (R_FAILED(rc)) {
        return rc;
    }
    for (uint32_t c = 0; c < 3 && R_SUCCEEDED(rc); c++) {
        rc = core_idle(c, &idle[c]);
    }
    *has3 = R_SUCCEEDED(rc) && R_SUCCEEDED(core_idle(3, &idle[3]));
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, home, (u32)mask);
    return rc;
}

/* Where a thread may run: which of the console's cores, and the core the game
   wanted for it (-1 stands for more than one). */
typedef struct {
    uint64_t cores; /* a mask */
    int32_t wanted;
} Affinity;

/* Less than 0, 0 or more, as the order of the groups in a report. */
static int affinity_cmp(Affinity a, Affinity b)
{
    return a.cores != b.cores ? (a.cores < b.cores ? -1 : 1) : a.wanted - b.wanted;
}

/* What the game's threads ran since the last report; g_busiest has those that
   ran most. */
typedef struct {
    uint64_t ticks;
    uint32_t ran; /* threads that ran at all */
    uint32_t nby;
    struct {
        Affinity of;
        uint32_t threads;
        uint64_t ran; /* ticks */
    } by[FP_CPU_GROUPS]; /* sorted */
    uint32_t uncounted;
} GameCpu;

/* Adds d ticks of a thread to the group of those like it. A group past the
   last place is left out. */
static void game_cpu_group(GameCpu *g, Affinity a, uint64_t d)
{
    uint32_t at = 0;
    while (at < g->nby && affinity_cmp(g->by[at].of, a) < 0) {
        at++;
    }
    if (at == g->nby || affinity_cmp(g->by[at].of, a) != 0) {
        if (g->nby == FP_CPU_GROUPS) {
            return;
        }
        memmove(&g->by[at + 1], &g->by[at], (g->nby - at) * sizeof(g->by[0]));
        memset(&g->by[at], 0, sizeof(g->by[at]));
        g->by[at].of = a;
        g->nby++;
    }
    g->by[at].threads++;
    g->by[at].ran += d;
}

/* A thread that ended since is not in it. */
static void game_cpu_read(GameCpu *g)
{
    static O2nCpuTable seen;
    uint32_t threads[O2N_GATE_MAX_THREADS];
    const uint32_t n = o2n_gate_threads(threads, O2N_GATE_MAX_THREADS);
    g->ticks = 0;
    g->ran = g->nby = g_busiest.n = 0;
    o2n_cpu_begin(&seen);
    for (uint32_t i = 0; i < n; i++) {
        u64 id = 0;
        uint64_t total;
        if (R_FAILED(svcGetThreadId(&id, threads[i])) || !thread_ticks(threads[i], &total)) {
            continue;
        }
        const uint64_t d = o2n_cpu_delta(&seen, id, total);
        o2n_top_add(g_busiest.e, FP_BUSIEST, &g_busiest.n, (O2nTopItem){id, d, threads[i]});
        s32 ideal = 0;
        u64 mask = 0;
        if (!d) {
            continue;
        }
        g->ticks += d;
        g->ran++;
        if (R_SUCCEEDED(svcGetThreadCoreMask(&ideal, &mask, threads[i]))) {
            int32_t asked = o2n_gate_vcore_of(id);
            if (asked < 0) {
                asked = __builtin_popcountll(mask) == 1 ? __builtin_ctzll(mask) : -1;
            }
            game_cpu_group(g, (Affinity){mask, asked}, d);
        }
    }
    g->uncounted = seen.full;
}

/* The longest call of a kind of the presenting thread since the last report,
   with the code it came from. The gate writes at[] before the length, and
   starts again once that is 0. */
static uint64_t longest_take(uint64_t *length, const uint64_t *from, uint64_t at[O2N_FW_DEPTH])
{
    const uint64_t ticks = __atomic_load_n(length, __ATOMIC_ACQUIRE);
    for (uint32_t i = 0; i < O2N_FW_DEPTH; i++) {
        at[i] = from[i];
    }
    return ticks;
}

/* " A < B < C" for the return addresses in at. */
static void text_callers(Text *t, const uint64_t at[O2N_FW_DEPTH])
{
    for (uint32_t i = 0; i < O2N_FW_DEPTH && at[i]; i++) {
        char where[48];
        o2n_gate_describe(at[i], where, sizeof(where));
        text_add(t, "%s %s", i ? " <" : "", where);
    }
}

/* What n counters of other threads grew by since last, and the sum of that. All
   are brought up to date, printed or not. */
static uint64_t all_grown(uint64_t *last, const uint64_t *total, uint64_t *by, uint32_t n)
{
    uint64_t sum = 0;
    for (uint32_t i = 0; i < n; i++) {
        by[i] = grown_at(&last[i], &total[i]);
        sum += by[i];
    }
    return sum;
}

/* The game thread that fences frames: its CPU ticks since the last report,
   and the ticks of time that went by. False when they are not known, as at
   the first report about a thread. */
static bool feed_cpu(uint64_t *ran, uint64_t *wall)
{
    static uint64_t last_id, last_ran, last_tick;
    const uint64_t now = armGetSystemTick();
    const uint64_t since = grown(&last_tick, now);
    const uint64_t feed = __atomic_load_n(&g_nvn_feed.fence.tid, __ATOMIC_RELAXED);
    uint32_t threads[O2N_GATE_MAX_THREADS];
    const uint32_t n = feed ? o2n_gate_threads(threads, O2N_GATE_MAX_THREADS) : 0;
    for (uint32_t i = 0; i < n; i++) {
        u64 id = 0;
        uint64_t total;
        if (R_FAILED(svcGetThreadId(&id, threads[i])) || id != feed ||
            !thread_ticks(threads[i], &total)) {
            continue;
        }
        const bool known = last_id == feed && total >= last_ran;
        *ran = total - last_ran;
        *wall = since;
        last_id = feed;
        last_ran = total;
        return known && since;
    }
    return false;
}

/* The hand-off from the thread that fences the frames to the one that waits
   for them (NvnFeedStat): the sync waited for longest in the frames before,
   how soon the next fence came after a wait, and what the fencing thread did
   meanwhile. */
static void fp_feed_log(uint64_t n)
{
    static NvnFeedStat last;
    static uint64_t fw_last[O2N_FW_KINDS];
    uint64_t gaps[6], win[6], ctl[8], fw[O2N_FW_KINDS];
    const uint64_t waits = grown_at(&last.wait.n, &g_nvn_feed.wait.n);
    const uint64_t wait_ticks = grown_at(&last.wait.ticks, &g_nvn_feed.wait.ticks);
    const uint64_t fences = grown_at(&last.fence.n, &g_nvn_feed.fence.n);
    const uint64_t gap_ticks = grown_at(&last.fence.gap_ticks, &g_nvn_feed.fence.gap_ticks);
    const uint64_t win_ticks = grown_at(&last.window.ticks, &g_nvn_feed.window.ticks);
    (void)all_grown(last.fence.gap_bins, g_nvn_feed.fence.gap_bins, gaps, 6);
    const uint64_t win_waits = all_grown(last.window.bins, g_nvn_feed.window.bins, win, 6);
    const uint64_t ctl_waits = all_grown(last.pair_bins, g_nvn_feed.pair_bins, ctl, 8);
    const uint64_t in_svcs = all_grown(fw_last, g_o2n_feed.waits.ticks, fw, O2N_FW_KINDS);
    uint64_t ran, wall;
    const bool ran_known = feed_cpu(&ran, &wall);
    if (waits) {
        const uint64_t waiter = __atomic_load_n(&g_nvn_feed.wait.tid, __ATOMIC_RELAXED);
        const uint64_t feeder = __atomic_load_n(&g_nvn_feed.fence.tid, __ATOMIC_RELAXED);
        O2N_INFO_LONG("frame pacing: frame hand-off: thread %lu waited for the frame fence for "
                      "%lu.%lu ms a frame (%lu waits), and thread %lu%s fenced it again after "
                      "%lu.%lu ms on average. By time: under 1 ms %lu, 1-3 %lu, 3-6 %lu, 6-10 "
                      "%lu, 10-20 %lu, more %lu",
                      UL(waiter), TENTHS(ms10(wait_ticks, n)), UL(waits), UL(feeder),
                      waiter == feeder ? " (the same)" : "",
                      TENTHS(fences ? ms10(gap_ticks, fences) : 0), UL(gaps[0]), UL(gaps[1]),
                      UL(gaps[2]), UL(gaps[3]), UL(gaps[4]), UL(gaps[5]));
#define FW(k) o2n_fw_kind_name(k), TENTHS(ms10(fw[k], n))
        O2N_INFO("frame pacing: SVCs by the thread that fences, ms a frame: %lu.%lu; %s %lu.%lu, "
                 "%s %lu.%lu, %s %lu.%lu, %s %lu.%lu, %s %lu.%lu, %s %lu.%lu, %s %lu.%lu",
                 TENTHS(ms10(in_svcs, n)), FW(O2N_FW_CONDVAR), FW(O2N_FW_LOCK), FW(O2N_FW_SYNC),
                 FW(O2N_FW_ADDRESS), FW(O2N_FW_SLEEP), FW(O2N_FW_IPC), FW(O2N_FW_OTHER));
#undef FW
        if (ran_known) {
            /* At least: the CPU time of its SVCs is in both figures. */
            const uint64_t ready = wall > ran + in_svcs ? wall - ran - in_svcs : 0;
            O2N_INFO("frame pacing: the thread that fences had %lu.%lu ms of CPU a frame (%lu.%lu "
                     "inside supervisor calls), and lacked a core for %lu.%lu or more though it "
                     "could run (pauses and runtime work outside those calls included)",
                     /* read by scripts/runlines.py */
                     TENTHS(ms10(ran, n)), TENTHS(ms10(in_svcs, n)), TENTHS(ms10(ready, n)));
        }
    }
    if (ctl_waits) {
        O2N_INFO_LONG("frame pacing: from the end of a thread's window texture wait to the end of "
                      "its next GPU wait, which a few games set their frame rate by: below 25 ms "
                      "%lu, 25-30 %lu, 30-32 %lu, 32-33 %lu, 33-34 %lu, 34-40 %lu, 40-50 %lu, "
                      "longer %lu",
                      UL(ctl[0]), UL(ctl[1]), UL(ctl[2]), UL(ctl[3]), UL(ctl[4]), UL(ctl[5]),
                      UL(ctl[6]), UL(ctl[7]));
    }
    if (win_waits) {
        /* Some games return from 20 to 30 frames a second only after a wait
           longer than a limit of theirs. */
        O2N_INFO("frame pacing: thread %lu waited %lu.%lu ms a frame for window textures; of %lu "
                 "waits took below 1 ms %lu, 1-3 %lu, 3-6 %lu, 6-10 %lu, 10-20 %lu, from 20 on %lu",
                 UL(__atomic_load_n(&g_nvn_feed.window.tid, __ATOMIC_RELAXED)),
                 TENTHS(ms10(win_ticks, n)), UL(win_waits), UL(win[0]), UL(win[1]), UL(win[2]),
                 UL(win[3]), UL(win[4]), UL(win[5]));
    }
    uint64_t most = 0;
    (void)o2n_nvn_feed_pick(&most); /* the sync that the next summary is about */
}

/* The runtime's own threads by name, and the game's yields and sleeps. */
static void fp_own_threads_log(uint64_t n, uint32_t count, const char *const *names,
                               const uint64_t *ran, const O2nGateSleeps *s)
{
    char buf[O2N_LOG_LONG_MAX - 256];
    Text t = text_in(buf, sizeof(buf));
    for (uint32_t i = 0; i < count && text_room(&t, 32); i++) {
        if (ran[i] != UINT64_MAX) {
            text_add(&t, "%s%s %lu.%lu", t.len ? ", " : "", names[i], TENTHS(ms10(ran[i], n)));
        }
    }
    const uint64_t slept = s->sleeps ? s->sleep_ns / s->sleeps / 100ull : 0;
    O2N_INFO_LONG("frame pacing:   threads of the runtime, ms a frame: %s; the game yielded "
                  "%lu.%lu times a frame, which became sleeps of %u us, and slept %lu.%lu times a "
                  "frame by itself, %lu.%lu us on average",
                  count ? buf : "none", TENTHS(s->yields * 10 / n),
                  (unsigned)(O2N_GATE_YIELD_SLEEP_NS / 1000ull), TENTHS(s->sleeps * 10 / n),
                  TENTHS(slept));
}

/* The busiest game threads, over n frames. One may have ended since: then its
   priority reads -1 and its cores 0. */
static void fp_busiest_log(uint64_t n, uint32_t uncounted)
{
    char list[O2N_LOG_LINE_MAX];
    Text t = text_in(list, sizeof(list));
    text_add(&t, "frame pacing: the game's threads that ran most (id, priority, cores, ms a "
                 "frame):");
    const O2nTopItem *thread;
    for (uint32_t i = 0; (thread = busiest(i)) != NULL; i++) {
        const Handle h = thread->extra;
        s32 priority = -1, core = 0;
        u64 mask = 0;
        svcGetThreadPriority(&priority, h);
        svcGetThreadCoreMask(&core, &mask, h);
        text_add(&t, "%s %lu %d 0x%lx %lu.%lu", i ? "," : "", UL(thread->id), priority, UL(mask),
                 TENTHS(ms10(thread->value, n)));
    }
    if (uncounted) {
        text_add(&t, "; %u threads not counted (table full)", uncounted);
    }
    O2N_INFO("%s", list);
}

/* CPU time in the last n frames: how busy the cores were and with what. The
   first call only takes the starting values. */
static void fp_cpu_log(uint64_t n)
{
    static uint64_t tick_last, idle_last[4], svc_last;
    uint64_t idle[4] = {0}, busy[4], ran = 0;
    bool has3;
    const Result idle_rc = cores_idle(idle, &has3);
    const bool first = !tick_last;
    const uint64_t wall = grown(&tick_last, armGetSystemTick());
    static GameCpu game;
    game_cpu_read(&game);
    (void)thread_ticks(CUR_THREAD_HANDLE, &ran);
    const uint64_t service = grown(&svc_last, ran);

    /* The presenting thread's SVCs, which the gate adds up. */
    static uint64_t fw_ticks_last[O2N_FW_KINDS], fw_calls_last[O2N_FW_KINDS];
    O2nFrameWaits *fw = &g_o2n_frame.waits;
    uint64_t fw_ticks[O2N_FW_KINDS], fw_calls[O2N_FW_KINDS];
    const uint64_t fw_all = all_grown(fw_ticks_last, fw->ticks, fw_ticks, O2N_FW_KINDS);
    const uint64_t fw_all_calls = all_grown(fw_calls_last, fw->calls, fw_calls, O2N_FW_KINDS);
    uint64_t call_at[O2N_FW_DEPTH], sleep_at[O2N_FW_DEPTH];
    const uint64_t longest = longest_take(&fw->any.ticks, fw->any.from, call_at);
    const uint32_t longest_svc = (uint32_t)fw->any.what;
    __atomic_store_n(&fw->any.ticks, 0, __ATOMIC_RELEASE);
    const uint64_t longest_sleep = longest_take(&fw->sleep.ticks, fw->sleep.from, sleep_at);
    const int64_t sleep_asked = (int64_t)fw->sleep.what;
    __atomic_store_n(&fw->sleep.ticks, 0, __ATOMIC_RELEASE);

    /* Core 3 counts with the others only if threads of the game's process are
       on it (fourth_core). */
    const bool use3 = has3 && g_o2n_gate.service3;
    uint64_t busy_all = 0;
    for (int c = 0; c < 4; c++) {
        const uint64_t idled = grown(&idle_last[c], idle[c]);
        busy[c] = wall > idled ? wall - idled : 0;
        if (c < 3 || use3) {
            busy_all += busy[c];
        }
    }

    static uint64_t own_last[O2N_GATE_OWN_MAX];
    const char *own_names[O2N_GATE_OWN_MAX];
    uint32_t own_threads[O2N_GATE_OWN_MAX];
    uint64_t own[O2N_GATE_OWN_MAX]; /* UINT64_MAX: not readable */
    const uint32_t nown = o2n_gate_own_threads(own_names, own_threads, O2N_GATE_OWN_MAX);
    for (uint32_t i = 0; i < nown; i++) {
        uint64_t total;
        own[i] = UINT64_MAX;
        if (thread_ticks(own_threads[i], &total)) {
            own[i] = total >= own_last[i] ? total - own_last[i] : 0;
            own_last[i] = total;
        }
    }
    static O2nGateSleeps sleeps_last;
    O2nGateSleeps sleeps;
    const O2nGateSleeps total = o2n_gate_sleeps();
    sleeps.yields = grown_at(&sleeps_last.yields, &total.yields);
    sleeps.sleeps = grown_at(&sleeps_last.sleeps, &total.sleeps);
    sleeps.sleep_ns = grown_at(&sleeps_last.sleep_ns, &total.sleep_ns);
    if (first || !n) {
        return;
    }

    if (R_FAILED(idle_rc)) {
        O2N_INFO("frame pacing: %lu.%lu ms of a frame on the CPU: %lu.%lu by the game (%u "
                 "threads), %lu.%lu by the service thread; the cores' idle times could not be read "
                 "(0x%x)",
                 TENTHS(ms10(wall, n)), TENTHS(ms10(game.ticks, n)), game.ran,
                 TENTHS(ms10(service, n)), idle_rc);
    } else {
        const uint64_t known = game.ticks + service;
        O2N_INFO("frame pacing: CPU a frame, of %lu.%lu ms: core 0 busy %lu.%lu, core 1 %lu.%lu, "
                 "core 2 %lu.%lu; that is %lu.%lu ms of game threads (%u ran), %lu.%lu of the "
                 "service thread and %lu.%lu of others (runtime, ended threads, other processes)",
                 TENTHS(ms10(wall, n)), TENTHS(ms10(busy[0], n)), TENTHS(ms10(busy[1], n)),
                 TENTHS(ms10(busy[2], n)), TENTHS(ms10(game.ticks, n)), game.ran,
                 TENTHS(ms10(service, n)), TENTHS(ms10(busy_all > known ? busy_all - known : 0, n)));
        if (has3) {
            const char *const whose =
                g_o2n_gate.core3 ? "and, in the figures above too, the graphics service thread "
                                   "and what the game pins to its core 3 (fourth_core on)"
                : g_o2n_share3.used ? "and, in the figures above too, the graphics service thread and "
                                      "the game's workers (fourth_core shared)"
                : use3 ? "and, in the figures above too, the graphics service thread (fourth_core "
                         "service)"
                       : "and nothing of the game's process (fourth_core off)";
            O2N_INFO("frame pacing:   work on core 3: %lu.%lu ms, by system services %s",
                     TENTHS(ms10(busy[3], n)), whose);
        }
    }
    {
        char buf[O2N_LOG_LONG_MAX - 256];
        Text t = text_in(buf, sizeof(buf));
        for (uint32_t i = 0; i < game.nby && text_room(&t, 48); i++) {
            text_add(&t, "%s0x%lx ", i ? ", " : "", UL(game.by[i].of.cores));
            if (game.by[i].of.wanted >= 0) {
                text_add(&t, "game core %d", (int)game.by[i].of.wanted);
            } else {
                text_add(&t, "several");
            }
            text_add(&t, " %lu.%lu (%u)", TENTHS(ms10(game.by[i].ran, n)), game.by[i].threads);
        }
        O2N_INFO_LONG("frame pacing:   the game's threads, by the console's cores and by the core "
                      "the game wanted, ms a frame (how many): %s",
                 game.nby ? buf : "none");
    }
    fp_own_threads_log(n, nown, own_names, own, &sleeps);
    fp_busiest_log(n, game.uncounted);
#define FW(k) o2n_fw_kind_name(k), TENTHS(ms10(fw_ticks[k], n)), TENTHS(fw_calls[k] * 10 / n)
    O2N_INFO("frame pacing: SVCs by the thread that presents, ms a frame (how many): %lu.%lu "
             "(%lu.%lu); %s %lu.%lu (%lu.%lu), %s %lu.%lu (%lu.%lu), %s %lu.%lu (%lu.%lu) ...",
             TENTHS(ms10(fw_all, n)), TENTHS(fw_all_calls * 10 / n), FW(O2N_FW_CONDVAR),
             FW(O2N_FW_LOCK), FW(O2N_FW_SYNC));
    O2N_INFO("frame pacing: ... %s %lu.%lu (%lu.%lu), %s %lu.%lu (%lu.%lu), %s %lu.%lu (%lu.%lu), "
             "%s %lu.%lu (%lu.%lu); at most %lu.%lu ms in one (%s), by:",
             FW(O2N_FW_ADDRESS), FW(O2N_FW_SLEEP), FW(O2N_FW_IPC), FW(O2N_FW_OTHER),
             TENTHS(ms10(longest, 1)), o2n_gate_svc_name(longest_svc));
#undef FW
    char line[O2N_LOG_LONG_MAX - 256];
    Text t = text_in(line, sizeof(line));
    text_add(&t, "frame pacing:  ");
    text_callers(&t, call_at);
    O2N_INFO_LONG("%s", line);
    if (longest_sleep) {
        /* What it asked for tells a sleep to a deadline (less when the frame
           took longer) from a fixed one (the frame's other waits come on top).
           0, -1 and -2 are yields. */
        t = text_in(line, sizeof(line));
        text_add(&t, "frame pacing: no sleep took longer than %lu.%lu ms (%ld us were wanted), "
                     "made by:",
                 TENTHS(ms10(longest_sleep, 1)),
                 (long)(sleep_asked > 0 ? sleep_asked / 1000 : sleep_asked));
        text_callers(&t, sleep_at);
        O2N_INFO_LONG("%s", line);
    }
    fp_feed_log(n);
}

/* Frame times of the whole run (the game's last-summary.txt). */
static O2nFrameHist g_ft_all;
