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

/* Calls that are not kept one by one: how many by other threads [0] and by the
   gate's [1], and the ticks of the first and last of them. */
typedef struct {
    uint32_t n[FT_COUNTED][2];
    uint64_t from, to;
} FtCounts;

typedef struct {
    uint64_t tick, thread; /* its TLS address */
    FtCounts before;       /* after the event before this one */
    uint32_t kind, a, b;   /* FT_*, or NVN_FT_SV_* */
    bool service;          /* from the service thread */
} FtEvent;

static struct {
    uint32_t on;
    uint32_t calls;   /* so far, more than FT_EVENTS if the table was full */
    FtCounts pending; /* for the next event */
    FtEvent event[FT_EVENTS];
} g_ft;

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

/* Whether a round is running. All there is to do when none is, so also what the
   service thread asks before it measures anything. */
bool nvn_ft_active(void)
{
    return __atomic_load_n(&g_ft.on, __ATOMIC_ACQUIRE) != 0;
}

/* Counts a call for the next event, and widens the time its counts span. */
static void ft_count(uint32_t kind)
{
    if (nvn_ft_active()) {
        FtCounts *const to = &g_ft.pending;
        const uint64_t now = armGetSystemTick();
        uint64_t none = 0;
        __atomic_compare_exchange_n(&to->from, &none, now, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE);
        __atomic_store_n(&to->to, now, __ATOMIC_RELEASE);
        COUNT(to->n[kind][pgate_mine()], 1);
    }
}

/* An event of a round, with what was only counted since the last one. */
static void ft_keep(bool service, uint32_t kind, uint32_t a, uint32_t b)
{
    const uint32_t at = __atomic_fetch_add(&g_ft.calls, 1, __ATOMIC_ACQ_REL);
    if (at >= FT_EVENTS) {
        return; /* full until it is printed */
    }
    FtEvent *const e = &g_ft.event[at];
    e->tick = armGetSystemTick();
    e->thread = tls_self();
    e->service = service;
    e->kind = kind;
    e->a = a;
    e->b = b;
    e->before.from = __atomic_exchange_n(&g_ft.pending.from, 0, __ATOMIC_ACQ_REL);
    e->before.to = __atomic_load_n(&g_ft.pending.to, __ATOMIC_ACQUIRE);
    for (uint32_t k = 0; k < FT_COUNTED * 2; k++) {
        e->before.n[k / 2][k % 2] =
            __atomic_exchange_n(&g_ft.pending.n[k / 2][k % 2], 0, __ATOMIC_ACQ_REL);
    }
}

static void ft_ev(uint32_t kind, uint32_t a, uint32_t b)
{
    if (nvn_ft_active()) {
        ft_keep(false, kind, a, b);
    }
}

void nvn_ft_service(uint32_t event, uint32_t a, uint32_t b)
{
    if (event >= NVN_FT_SV_ACQUIRE && event <= NVN_FT_SV_FRAME && nvn_ft_active()) {
        ft_keep(true, event, a, b);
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

static void ft_print_counted(const FtCounts *c, uint64_t t0)
{
    uint32_t all[FT_COUNTED], any = 0;
    for (uint32_t k = 0; k < FT_COUNTED; k++) {
        all[k] = c->n[k][0] + c->n[k][1];
        any |= c->n[k][0] | c->n[k][1];
    }
    if (any) {
        O2N_INFO("frame trace:   from +%lu.%03lu to +%lu.%03lu ms: %u recordings began (%u by the "
                 "gate's thread) and %u ended (%u); %u mapped ranges were flushed (%u)",
                 FT_AT(c->from ? c->from : c->to), FT_AT(c->to), all[FT_REC_BEGIN],
                 c->n[FT_REC_BEGIN][1], all[FT_REC_END], c->n[FT_REC_END][1], all[FT_FLUSH],
                 c->n[FT_FLUSH][1]);
    }
}

/* The events of the service thread. */
static void ft_print_service(const FtEvent *e, uint64_t t0)
{
    const uint32_t a = e->a, b = e->b;
    /* NVN_FT_NUS: a count above 24 bits of microseconds. */
    const uint32_t an = a >> 24, aus = a & 0xFFFFFFu, bn = b >> 24, bus = b & 0xFFFFFFu;
    switch (e->kind) {
    case NVN_FT_SV_FRAME:
        FT_LINE("service thread: GPU time of the frame presented %u.%03u ms ago: %u.%03u ms",
                FT_MS(b), FT_MS(a));
        break;
    case NVN_FT_SV_LOAD:
        FT_LINE("service thread: in it, %u shader(s) loaded: %u.%03u ms, of which the shader "
                "pack's file took %u.%03u ms",
                an, FT_MS(aus), FT_MS(b));
        break;
    case NVN_FT_SV_GPU:
        FT_LINE("service thread: in it, %u hand-over(s) to the GPU: %u.%03u ms, and %u new GPU "
                "block(s): %u.%03u ms",
                an, FT_MS(aus), bn, FT_MS(bus));
        break;
    case NVN_FT_SV_CPU:
        FT_LINE("service thread: in it, CPU time %u.%03u ms, waits for free command memory "
                "%u.%03u ms",
                FT_MS(a), FT_MS(b));
        break;
    case NVN_FT_SV_REPLAY:
        FT_LINE("service thread: a submit of %u list(s) replayed in %u.%03u ms", a, FT_MS(b));
        break;
    case NVN_FT_SV_ACQUIRE:
        FT_LINE("service thread: swapchain image %u for a present, after a wait of %u.%03u ms", b,
                FT_MS(a));
        break;
    default:
        break;
    }
}

/* Calls of which there is no more to say than a number: a line of the form
   "start a end note", the note if b has one of the bits. */
typedef struct {
    const char *start;
    bool number;
    const char *end, *note;
    uint32_t bits;
} FtText;

static void ft_print_call(const FtEvent *e, uint64_t t0, const char *who)
{
    static const FtText k_texts[] = {
        [FT_FENCE] = {"fence for sync ", true, "", " (in a shown frame)", ~0u},
        [FT_QWAIT] = {"the queue waits for sync ", true, "", "", 0},
        [FT_SUBMIT] = {"submit of ", true, " list(s)", ", frame not shown", NVN_SUBMIT_UNSHOWN},
        [FT_ACQUIRE] = {"the game has its window texture (sync ", true, ")", "", 0},
        [FT_PRESENT] = {"present", false, "", "", 0},
        [FT_FINISH] = {"queue finish", false, "", "", 0},
    };
    const FtText *const text = &k_texts[e->kind];
    char number[12] = "";
    if (text->number) {
        o2n_snprintf(number, sizeof(number), "%u", e->a);
    }
    FT_LINE("%s%s%s%s%s", text->start, number, text->end, e->b & text->bits ? text->note : "",
            who);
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
    default:
        ft_print_call(e, t0, who);
        break;
    }
}

/* Prints the round that has just ended. */
static void ft_print(void)
{
    const uint32_t calls = g_ft.calls;
    const bool full = calls >= FT_EVENTS;
    const FtEvent *const first = g_ft.event, *const end = first + (full ? FT_EVENTS : calls);
    if (!calls) {
        return;
    }
    const uint64_t t0 = first->tick, gate = __atomic_load_n(&g_gate.thread, __ATOMIC_ACQUIRE);
    O2N_INFO("frame trace %u: %u calls, the first in %s %u%s (ms count from there; a mark shows "
             "calls by other threads)",
             1 + g_ft_gated.done + g_ft_stepped.done, (uint32_t)(end - first),
             g_ft_round.of == &g_ft_stepped ? "the frame of several steps" : "the gate's frame",
             first->b, full ? "; the table was full" : "");
    for (const FtEvent *e = first; e < end; e++) {
        ft_print_counted(&e->before, t0);
        if (e->service) {
            ft_print_service(e, t0);
        } else {
            ft_print_event(e, t0, e->thread != gate ? " (another thread)" : "");
        }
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
    if (!show && ft_due(&g_ft_gated, g_gate.frames.frames)) {
        return &g_ft_gated;
    }
    return steps && ft_due(&g_ft_stepped, g_ft_step_frames) ? &g_ft_stepped : NULL;
}

/* Whether a round runs from this frame on. */
static bool ft_start(bool show, bool steps)
{
    FtSeries *const of = ft_starts(show, steps);
    if (of) {
        g_ft_round.of = of;
        g_ft_round.gates = 0;
        g_ft.calls = 0;
        __atomic_store_n(&g_ft.on, 1, __ATOMIC_RELEASE);
    }
    return of != NULL;
}

/* The round's next gate call. After the last one it is printed; what another
   thread is just writing then may come out half. */
static void ft_round_gate(bool show)
{
    const bool stepped = g_ft_round.of == &g_ft_stepped;
    ft_ev(FT_GATE, show, stepped ? g_ft_step_frames : (uint32_t)g_gate.frames.frames);
    if (++g_ft_round.gates == FT_GATES) {
        __atomic_store_n(&g_ft.on, 0, __ATOMIC_RELEASE);
        ft_print();
        g_ft_round.of->done++;
    }
}

/* From the present gate, at the start of each frame. steps: the frame before
   was one of several steps. */
static void ft_gate(bool show, bool steps)
{
    if (g_o2n_gfx.diagnostics) {
        g_ft_step_frames += steps;
        if (g_ft.on || ft_start(show, steps)) {
            ft_round_gate(show);
        }
    }
}
