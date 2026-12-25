/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- frame trace (diagnostics) -------------------------------------------------------------------
 *
 * With diagnostics on: every queue and sync call of the game with its time,
 * over six frames of the present gate, and over six frames of several steps,
 * some rounds of each in a run (FtSeries). This shows what a sync wait
 * stands between, that is, what it protects (gpu_sync_ahead ends some of them
 * early). Begun and ended recordings and flushed ranges come too often: only
 * their number between two other calls is kept. The service thread adds when
 * it was done with each submit and when each present got its image, since a
 * present that waits for one holds up the submits behind it. */
#define FT_EVENTS 512u
#define FT_GATES 7u /* gate calls in a round: six frames, and the start of the next */

/* Counts of the calls that are not kept one by one: by other threads [0] and
   by the gate's [1]. */
typedef uint32_t FtCounts[FT_COUNTED][2];

typedef struct {
    uint64_t tick, tls;
    uint32_t kind, a, b;
    FtCounts counted;           /* before this call and after the one before */
    uint64_t counted_from, counted_to; /* the ticks of the first and last of them */
} FtEvent;
static FtEvent g_ft[FT_EVENTS];
static uint32_t g_ft_n; /* calls so far, more than FT_EVENTS if the table was full */
static uint32_t g_ft_on;
static FtCounts g_ft_counted;
static uint64_t g_ft_from, g_ft_to;

/* The rounds over one kind of frame: each begins after so many of them. From
   here on to the round only the gate's thread uses it. */
typedef struct {
    const uint32_t after[4], rounds;
    uint32_t done;
} FtSeries;
static FtSeries g_ft_gated = {.after = {3000, 5000, 8000, 12000}, .rounds = 4};
static FtSeries g_ft_stepped = {.after = {1500, 4000}, .rounds = 2};
static uint32_t g_ft_step_frames; /* frames of several steps so far */
static struct {
    FtSeries *of;
    uint32_t gates; /* gate calls in it */
} g_ft_round;

static bool ft_running(void)
{
    return __atomic_load_n(&g_ft_on, __ATOMIC_ACQUIRE) != 0;
}

/* Counts a call for the next event, and widens the time its counts span. */
static void ft_count(uint32_t kind)
{
    if (ft_running()) {
        const uint64_t now = armGetSystemTick();
        uint64_t unset = 0;
        __atomic_compare_exchange_n(&g_ft_from, &unset, now, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE);
        __atomic_store_n(&g_ft_to, now, __ATOMIC_RELEASE);
        COUNT(g_ft_counted[kind][pgate_mine()], 1);
    }
}

/* One event of the trace, with what was only counted since the last one. */
static void ft_ev(uint32_t kind, uint32_t a, uint32_t b)
{
    if (!ft_running()) {
        return;
    }
    const uint32_t at = __atomic_fetch_add(&g_ft_n, 1, __ATOMIC_ACQ_REL);
    FtEvent *const e = at < FT_EVENTS ? &g_ft[at] : NULL;
    if (e == NULL) {
        return; /* full until it is printed */
    }
    e->tick = armGetSystemTick();
    e->tls = tls_self();
    e->kind = kind;
    e->a = a;
    e->b = b;
    e->counted_from = __atomic_exchange_n(&g_ft_from, 0, __ATOMIC_ACQ_REL);
    e->counted_to = __atomic_load_n(&g_ft_to, __ATOMIC_ACQUIRE);
    for (uint32_t k = 0; k < FT_COUNTED * 2; k++) {
        e->counted[k / 2][k % 2] =
            __atomic_exchange_n(&g_ft_counted[k / 2][k % 2], 0, __ATOMIC_ACQ_REL);
    }
}

/* Two arguments for "%u.%03u ms", from microseconds; and for "%lu.%03lu ms",
   the time of a tick from the round's start (a counted call of another thread
   can be a little before it). */
#define FT_MS(us) (us) / 1000u, (us) % 1000u
#define FT_AT(tick) FT_MS(ft_us(t0, (tick)))

static unsigned long ft_us(uint64_t t0, uint64_t tick)
{
    return tick > t0 ? (unsigned long)(armTicksToNs(tick - t0) / 1000u) : 0;
}

/* A line about event e of the round that began at t0. */
#define FT_LINE(text, ...)                                                                         \
    O2N_INFO("frame trace: +%lu.%03lu ms " text, FT_AT(e->tick), ##__VA_ARGS__)

static void ft_print_counted(const FtEvent *e, uint64_t t0)
{
    uint32_t all[FT_COUNTED], any = 0;
    for (uint32_t k = 0; k < FT_COUNTED; k++) {
        all[k] = e->counted[k][0] + e->counted[k][1];
        any |= e->counted[k][0] | e->counted[k][1];
    }
    if (any) {
        O2N_INFO("frame trace:   from +%lu.%03lu to +%lu.%03lu ms: %u recordings began (%u by the "
                 "gate's thread) and %u ended (%u); %u mapped ranges were flushed (%u)",
                 FT_AT(e->counted_from ? e->counted_from : e->counted_to), FT_AT(e->counted_to),
                 all[FT_REC_BEGIN], e->counted[FT_REC_BEGIN][1], all[FT_REC_END],
                 e->counted[FT_REC_END][1], all[FT_FLUSH], e->counted[FT_FLUSH][1]);
    }
}

/* The events of the service thread. */
static void ft_print_service(const FtEvent *e, uint64_t t0)
{
    const uint32_t a = e->a, b = e->b;
    /* NVN_FT_NUS: a count above 24 bits of microseconds. */
    const uint32_t an = a >> 24, aus = a & 0xFFFFFFu, bn = b >> 24, bus = b & 0xFFFFFFu;
    switch (e->kind) {
    case FT_SV_FRAME:
        FT_LINE("service thread: GPU time of the frame presented %u.%03u ms ago: %u.%03u ms",
                FT_MS(b), FT_MS(a));
        break;
    case FT_SV_LOAD:
        FT_LINE("service thread: in it, %u shader(s) loaded: %u.%03u ms, of which the shader "
                "pack's file took %u.%03u ms",
                an, FT_MS(aus), FT_MS(b));
        break;
    case FT_SV_GPU:
        FT_LINE("service thread: in it, %u hand-over(s) to the GPU: %u.%03u ms, and %u new GPU "
                "block(s): %u.%03u ms",
                an, FT_MS(aus), bn, FT_MS(bus));
        break;
    case FT_SV_CPU:
        FT_LINE("service thread: in it, CPU time %u.%03u ms, waits for free command memory "
                "%u.%03u ms",
                FT_MS(a), FT_MS(b));
        break;
    case FT_SV_REPLAY:
        FT_LINE("service thread: a submit of %u list(s) replayed in %u.%03u ms", a, FT_MS(b));
        break;
    case FT_SV_ACQUIRE:
        FT_LINE("service thread: swapchain image %u for a present, after a wait of %u.%03u ms", b,
                FT_MS(a));
        break;
    default:
        break;
    }
}

/* who: a mark for calls of other threads than the gate's, or "". */
static void ft_print_event(const FtEvent *e, uint64_t t0, const char *who)
{
    static const char *const k_wait_end[] = {
        [NVN_SYNC_ALREADY_SIGNALED] = "already signalled",
        [NVN_SYNC_CONDITION_SATISFIED] = "signalled",
        [NVN_SYNC_TIMEOUT_EXPIRED] = "timed out",
        [NVN_SYNC_FAILED] = "failed",
    };
    const uint32_t a = e->a, b = e->b;
    switch (e->kind) {
    case FT_GATE: /* a: shown; b: the frame's number */
        FT_LINE("gate: frame %u %s%s", b,
                g_ft_round.of == &g_ft_stepped ? "starts, to make more than one step"
                : a                            ? "is shown"
                                               : "is not shown",
                who);
        break;
    case FT_STEPS: /* a: how many; b: us since the frame before began */
        FT_LINE("frame of %u step(s), begun %u.%03u ms after the one before it%s", a, FT_MS(b),
                who);
        break;
    case FT_FENCE:
        FT_LINE("fence for sync %u%s%s", a, b ? " (in a shown frame)" : "", who);
        break;
    case FT_WAIT: { /* b: ms << 16 | fences queued << 8 | flags */
        const uint32_t ms = b >> 16, queued = b >> 8 & 0xFF;
        FT_LINE("sync %u is waited for, %u ms at most; a %s fenced it last, and %u of its fences "
                "are queued but not run%s%s",
                a, ms, b & 2 ? "shown frame" : "frame not shown or another thread", queued,
                b & 1 ? "; a wait of a frame not shown" : "", who);
        break;
    }
    case FT_WAITED: /* a: the wait's result; b: us it took */
        FT_LINE("end of that wait: %s, %u.%03u ms after it began%s", k_wait_end[a & 3], FT_MS(b),
                who);
        break;
    case FT_QWAIT:
        FT_LINE("the queue waits for sync %u%s", a, who);
        break;
    case FT_SUBMIT:
        FT_LINE("submit of %u list(s)%s%s", a,
                b & NVN_SUBMIT_UNSHOWN ? ", frame not shown" : "", who);
        break;
    case FT_ACQUIRE:
        FT_LINE("the game has its window texture (sync %u)%s", a, who);
        break;
    case FT_PRESENT:
        FT_LINE("present%s", who);
        break;
    case FT_FINISH:
        FT_LINE("queue finish%s", who);
        break;
    default:
        ft_print_service(e, t0);
        break;
    }
}

/* Prints the round that has just ended. */
static void ft_print(void)
{
    const uint32_t calls = g_ft_n;
    const bool full = calls >= FT_EVENTS;
    const FtEvent *const end = &g_ft[full ? FT_EVENTS : calls];
    if (!calls) {
        return;
    }
    const uint64_t t0 = g_ft[0].tick, gate = __atomic_load_n(&g_pg_thread, __ATOMIC_ACQUIRE);
    O2N_INFO("frame trace %u: %u calls, the first in %s %u%s (ms count from there; a mark shows "
             "calls by other threads)",
             1 + g_ft_gated.done + g_ft_stepped.done, (uint32_t)(end - g_ft),
             g_ft_round.of == &g_ft_stepped ? "the frame of several steps" : "the gate's frame",
             g_ft[0].b, full ? "; the table was full" : "");
    for (const FtEvent *e = g_ft; e < end; e++) {
        ft_print_counted(e, t0);
        ft_print_event(e, t0, e->tls != gate ? " (another thread)" : "");
    }
}

static bool ft_due(const FtSeries *s, uint64_t frames)
{
    return s->done < s->rounds && frames >= s->after[s->done];
}

/* The series that has a round starting at this frame, NULL if there is none.
   One of the gate's frames starts at a frame that is not shown, so that it
   holds whole pairs; one of the others at the frame after such a frame (they
   are all shown). */
static FtSeries *ft_starts(bool show, bool steps)
{
    if (!show && ft_due(&g_ft_gated, g_pg_frames.frames)) {
        return &g_ft_gated;
    }
    return steps && ft_due(&g_ft_stepped, g_ft_step_frames) ? &g_ft_stepped : NULL;
}

/* From the present gate, at the start of each frame. steps: the frame before
   was one of several steps. */
static void ft_gate(bool show, bool steps)
{
    if (!g_o2n_gfx.diagnostics) {
        return;
    }
    g_ft_step_frames += steps;
    if (!g_ft_on) {
        FtSeries *const starts = ft_starts(show, steps);
        if (!starts) {
            return;
        }
        g_ft_round.of = starts;
        g_ft_round.gates = 0;
        g_ft_n = 0;
        __atomic_store_n(&g_ft_on, 1u, __ATOMIC_RELEASE);
    }
    const bool stepped = g_ft_round.of == &g_ft_stepped;
    ft_ev(FT_GATE, show, stepped ? g_ft_step_frames : (uint32_t)g_pg_frames.frames);
    if (++g_ft_round.gates < FT_GATES) {
        return;
    }
    __atomic_store_n(&g_ft_on, 0u, __ATOMIC_RELEASE);
    ft_print();
    g_ft_round.of->done++;
}

/* An event of the service thread, what: NVN_FT_SV_*. */
void nvn_ft_service(uint32_t what, uint32_t a, uint32_t b)
{
    _Static_assert(FT_SV_FRAME - FT_SV_ACQUIRE == NVN_FT_SV_FRAME - NVN_FT_SV_ACQUIRE &&
                       FT_SV_REPLAY - FT_SV_ACQUIRE == NVN_FT_SV_REPLAY - NVN_FT_SV_ACQUIRE &&
                       FT_SV_CPU - FT_SV_ACQUIRE == NVN_FT_SV_CPU - NVN_FT_SV_ACQUIRE &&
                       FT_SV_GPU - FT_SV_ACQUIRE == NVN_FT_SV_GPU - NVN_FT_SV_ACQUIRE &&
                       FT_SV_LOAD - FT_SV_ACQUIRE == NVN_FT_SV_LOAD - NVN_FT_SV_ACQUIRE,
                   "both lists have the same order");
    if (what >= NVN_FT_SV_ACQUIRE && what <= NVN_FT_SV_FRAME) {
        ft_ev(FT_SV_ACQUIRE + (what - NVN_FT_SV_ACQUIRE), a, b);
    }
}

bool nvn_ft_active(void)
{
    return __atomic_load_n(&g_ft_on, __ATOMIC_ACQUIRE);
}
