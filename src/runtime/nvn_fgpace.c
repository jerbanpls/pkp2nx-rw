/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/*
 * When pictures reach the screen (o2n/fgpace.h), measured on the console while
 * frame generation runs, and with picture_timing for the game's pictures too:
 *  - a small thread notes when the display's refreshes are;
 *  - the GPU writes a timestamp behind each picture's copy, and with
 *    picture_timing one behind the game's own frame;
 *  - every second game frame the display queue is asked for its history, which
 *    has the time each picture was shown at. Its meaning on a real console was
 *    not known when this was written: the first replies are logged as they are.
 * All but the thread runs on the NVN service thread. With frame_gen_turns that
 * thread also hands over the game's picture, see below.
 */

#include <stdlib.h>
#include <string.h>

#include <switch.h>

#include "o2n/config.h"
#include "o2n/fgpace.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/log.h"
#include "o2n/passtime.h"
#include "o2n/util.h"
#include "nvn_priv.h"

#define TICK_STACK 0x5000 /* nwindowQueueBuffer has two parcels on it */
#define TICK_PRIORITY 0x1B /* above the game's threads: it only notes the time */
#define TICK_WAIT_NS 200000000ull
#define GET_BUFFER_HISTORY 17u
#define RAW_REPLIES 3u

typedef struct {
    uint64_t value, ts;
} Mark; /* what the GPU writes for a counter report */

static struct {
    bool started, broken;
    Thread thread;
    Handle vsync;
    bool ticking;             /* the thread runs */
    O2nFgpTicks ticks;
    O2nFgpace pace;
    volatile Mark *mark;      /* one for each remembered picture, then for each frame */
    DkGpuAddr mark_gpu;
    uint64_t asked;
    uint64_t frame_at;        /* `asked` of the present with the newest of them */
    uint64_t frames;          /* game's frames with a timestamp behind them */
    uint64_t frame_of[O2N_FGP_PICS]; /* the picture's, counted from 1; 0: none */
    uint32_t reals, raw, answers, refusals, unread, unmatched;
    Result last_rc;
} g;

static uint64_t now_ns(void)
{
    return armTicksToNs(armGetSystemTick());
}

/* --- frame_gen_turns -----------------------------------------------------------------
 * The two pictures of a frame go to the display within about a millisecond, both
 * for one refresh. Told times say that it often takes both at the same one, and
 * then nobody sees the generated picture. So the game's picture stays here: its
 * image is made and its fence known, but libnx's call that queues it is put off
 * until the display has taken the generated one. The thread below makes that
 * call, just after the refresh, so the service thread goes on with other work.
 * Only one image can be out of libnx's window at a time: before the next one is
 * taken, the service thread waits for that call, up to a deadline. */

#define TAKEN_AFTER_NS 2000000ull   /* the display takes its pictures just after a refresh */
#define TAKEN_DONE_NS 1000000ull    /* the GPU has to be done so long before it */
#define HOLD_LONGEST_NS 85000000ull /* 5 refreshes: then it goes, whatever is known */
#define HAND_OVER_NS 20000000ull    /* the next present waits no longer */

enum { BY_REFRESH, BY_THREAD_LATE, BY_PRESENT, HAND_OVERS };

static struct {
    Mutex lock;            /* for the ones up to `at` */
    bool held;             /* also read without it */
    NWindow *window;
    s32 slot;
    NvMultiFence fence;
    uint64_t since, at;    /* kept from; handed over at, 0: not yet */
    volatile Mark *before; /* the generated picture's */
    uint32_t ways[HAND_OVERS], failed;
    uint64_t kept_ns;
    Result last_rc;
    /* the service thread's */
    bool next;             /* the next image is to be kept */
    bool open;             /* picture `number` has no time yet */
    uint64_t number;
    uint32_t waits;
    uint64_t wait_ns;
} h;

Result __real_nwindowQueueBuffer(NWindow *nw, s32 slot, const NvMultiFence *fence);
Result __wrap_nwindowQueueBuffer(NWindow *nw, s32 slot, const NvMultiFence *fence);
Result __wrap_nwindowQueueBuffer(NWindow *nw, s32 slot, const NvMultiFence *fence)
{
    if (!h.next || nw != g_o2n_gfx.window || !fence) {
        return __real_nwindowQueueBuffer(nw, slot, fence);
    }
    h.next = false;
    h.open = true;
    mutexLock(&h.lock);
    h.window = nw;
    h.slot = slot;
    h.fence = *fence;
    h.since = now_ns();
    h.at = 0;
    __atomic_store_n(&h.held, true, __ATOMIC_RELEASE);
    mutexUnlock(&h.lock);
    return 0;
}

static bool holds(void)
{
    return __atomic_load_n(&h.held, __ATOMIC_ACQUIRE);
}

static void hand_over(uint32_t way)
{
    mutexLock(&h.lock);
    if (h.held) {
        const Result rc = __real_nwindowQueueBuffer(h.window, h.slot, &h.fence);
        h.at = now_ns();
        h.kept_ns += h.at - h.since;
        h.ways[way]++;
        if (R_FAILED(rc)) {
            h.failed++;
            h.last_rc = rc;
        }
        __atomic_store_n(&h.held, false, __ATOMIC_RELEASE);
    }
    mutexUnlock(&h.lock);
}

/* What the display queue says of its newest pictures. */
static Result history_get(Parcel *ask, Parcel *reply)
{
    parcelCreate(ask);
    parcelCreate(reply);
    parcelWriteInterfaceToken(ask, "android.gui.IGraphicBufferProducer");
    parcelWriteInt32(ask, (s32)O2N_FGP_HISTORY);
    NWindow *const window = g_o2n_gfx.window;
    return parcelTransact(&window->bq, GET_BUFFER_HISTORY, ask, reply);
}

/* After the refresh at `at`: has the display taken the generated picture? It is
   the newest one it has. Without an answer, or when that says no although the
   GPU was done a whole refresh earlier, the GPU's end decides. */
static void hold_step(uint64_t at)
{
    static Parcel ask, reply; /* this thread's */
    if (!holds()) {
        return;
    }
    svcSleepThread((s64)TAKEN_AFTER_NS);
    O2nFgpHistory told[O2N_FGP_HISTORY];
    uint32_t n = 0;
    const bool known = R_SUCCEEDED(history_get(&ask, &reply)) &&
                       o2n_fgp_history_read(reply.payload, reply.payload_size, told, &n);
    const uint64_t ts = h.before->ts;
    const uint64_t more = known ? __atomic_load_n(&g.ticks.period, __ATOMIC_ACQUIRE) : 0;
    const bool due = ts && o2n_gpu_ticks_to_ns(ts) + TAKEN_DONE_NS + more < at;
    if ((known && told[0].shown > 0) || due) {
        hand_over(BY_REFRESH);
    } else if (now_ns() - h.since > HOLD_LONGEST_NS) {
        hand_over(BY_THREAD_LATE);
    }
}

static void tick_main(void *arg)
{
    while (__atomic_load_n(&g.ticking, __ATOMIC_ACQUIRE)) {
        const Result rc = svcWaitSynchronizationSingle(g.vsync, TICK_WAIT_NS);
        const uint64_t at = now_ns();
        if (__atomic_load_n(&g_o2n_gfx_vsync_game, __ATOMIC_ACQUIRE)) {
            break; /* the event is the game's now: clearing it would take refreshes from it */
        }
        if (R_SUCCEEDED(rc)) {
            svcResetSignal(g.vsync);
            const uint64_t n = g.ticks.n;
            o2n_fgp_tick(&g.ticks, at);
            if (g.ticks.n == n) {
                svcSleepThread(1000000); /* still set: not a loop without a wait */
            } else {
                hold_step(at);
            }
        } else if (R_VALUE(rc) != KERNELRESULT(TimedOut)) {
            break;
        } else {
            hand_over(BY_THREAD_LATE); /* no refreshes: the console sleeps, or the like */
        }
    }
    __atomic_store_n(&g.ticking, false, __ATOMIC_RELEASE);
    hand_over(BY_THREAD_LATE);
}

static bool tick_start(void)
{
    if (__atomic_load_n(&g_o2n_gfx_vsync_game, __ATOMIC_ACQUIRE)) {
        O2N_INFO("NVN: frame gen pace: the game waits for the display's refreshes itself; they are "
                 "not noted");
        return false;
    }
    if (R_FAILED(o2n_gfx_vsync_handle(&g.vsync))) {
        return false; /* logged there */
    }
    const int core = g_o2n_gate.service3 ? 3 : 2;
    Result rc = threadCreate(&g.thread, tick_main, NULL, NULL, TICK_STACK, TICK_PRIORITY, core);
    if (R_SUCCEEDED(rc)) {
        g.ticking = true;
        rc = threadStart(&g.thread);
        if (R_FAILED(rc)) {
            g.ticking = false;
            threadClose(&g.thread);
        }
    }
    O2N_INFO("NVN: frame gen pace: a thread notes the display's refreshes on core %d: 0x%x", core, rc);
    return R_SUCCEEDED(rc);
}

void o2n_fgpace_start(DkDevice dev)
{
    if (g.started) {
        return;
    }
    g.started = true;
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, dev, DK_MEMBLOCK_ALIGNMENT);
    maker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    _Static_assert(2 * O2N_FGP_PICS * sizeof(Mark) <= DK_MEMBLOCK_ALIGNMENT, "marks");
    const DkMemBlock mem = dkMemBlockCreate(&maker);
    if (!mem) {
        O2N_ERR("NVN: frame gen pace: no memory for its timestamps; it is not measured");
        g.broken = true;
        return;
    }
    g.mark = dkMemBlockGetCpuAddr(mem);
    g.mark_gpu = dkMemBlockGetGpuAddr(mem);
    memset((void *)(uintptr_t)g.mark, 0, 2 * O2N_FGP_PICS * sizeof(Mark));
    (void)tick_start();
}

static bool runs(void)
{
    return g.started && !g.broken;
}

void o2n_fgpace_images(uint32_t n)
{
    g.pace.images = n;
}

static uint32_t frame_mark(uint64_t frame)
{
    return O2N_FGP_PICS + (uint32_t)(frame % O2N_FGP_PICS);
}

void o2n_fgpace_drawn(DkCmdBuf cb)
{
    if (runs()) {
        const uint32_t at = frame_mark(++g.frames);
        g.frame_at = g.asked;
        g.mark[at].ts = 0;
        dkCmdBufReportCounter(cb, DkCounter_Timestamp, g.mark_gpu + at * sizeof(Mark));
    }
}

void o2n_fgpace_asked(void)
{
    g.asked = now_ns();
}

static void marks_read(void)
{
    const uint64_t made = g.pace.made;
    for (uint64_t back = 1; back <= O2N_FGP_PICS && back <= made; back++) {
        O2nFgpPic *x = o2n_fgp_pic(&g.pace, made - back);
        const uint32_t at = (uint32_t)((made - back) % O2N_FGP_PICS);
        const uint64_t frame = g.frame_of[at], ts = g.mark[at].ts;
        if (x && x->asked && !x->drawn && frame && g.frames - frame < O2N_FGP_PICS) {
            const uint64_t drawn = g.mark[frame_mark(frame)].ts;
            x->drawn = drawn ? o2n_gpu_ticks_to_ns(drawn) : 0;
        }
        if (x && x->asked && !x->done && ts) {
            x->done = o2n_gpu_ticks_to_ns(ts);
        }
    }
}

void o2n_fgpace_picture(DkCmdBuf cb, bool generated)
{
    const O2nFgpPic *const last = g.pace.made ? o2n_fgp_pic(&g.pace, g.pace.made - 1) : NULL;
    if (!runs() || (last && last->asked == g.asked && !last->generated)) {
        return; /* this present has its picture */
    }
    const uint32_t at = (uint32_t)(g.pace.made % O2N_FGP_PICS);
    g.frame_of[at] = g.frame_at == g.asked ? g.frames : 0;
    o2n_fgp_begin(&g.pace, generated, g.asked);
    g.mark[at].ts = 0;
    dkCmdBufReportCounter(cb, DkCounter_Timestamp, g.mark_gpu + at * sizeof(Mark));
}

/* The replies' words, before anything is made of them. */
static void raw_log(const Parcel *reply)
{
    char text[224];
    size_t len = 0;
    text[0] = 0;
    const uint32_t words = reply->payload_size / 4;
    for (uint32_t i = 0; i < words && i < 26 && len + 10 < sizeof(text); i++) {
        uint32_t v;
        memcpy(&v, reply->payload + i * 4, 4);
        len += (size_t)o2n_snprintf(text + len, sizeof(text) - len, " %x", v);
    }
    O2N_INFO_LONG("NVN: frame gen pace: display queue history, reply %u: %u bytes, now %lu ns:%s",
                  g.raw, reply->payload_size, (unsigned long)now_ns(), text);
}

static void history_ask(void)
{
    static Parcel ask, reply; /* too big for a stack; this thread only */
    if (!g_o2n_gfx.window || (g.refusals > 8 && !g.answers)) {
        return; /* it does not know the question */
    }
    const Result rc = history_get(&ask, &reply);
    if (R_FAILED(rc)) {
        g.last_rc = rc;
        g.refusals++;
        return;
    }
    O2nFgpHistory h[O2N_FGP_HISTORY];
    uint32_t n;
    const bool read = o2n_fgp_history_read(reply.payload, reply.payload_size, h, &n);
    /* The first ones it cannot read, as it soon stops asking then; else later
       ones, which have a few pictures of ours. */
    if (g.raw < RAW_REPLIES && (!read || g.reals > 60)) {
        g.raw++;
        raw_log(&reply);
    }
    if (!read) {
        g.unread++;
        g.refusals++;
        return;
    }
    g.answers++;
    g.unmatched += !o2n_fgp_history_take(&g.pace, h, n);
}

void o2n_fgpace_hold(void)
{
    const uint64_t made = g.pace.made;
    const O2nFgpPic *const x = made > 1 ? o2n_fgp_pic(&g.pace, made - 1) : NULL;
    const O2nFgpPic *const gen = x ? o2n_fgp_pic(&g.pace, made - 2) : NULL;
    if (!runs() || !gen || !gen->generated || x->generated || x->first ||
        !__atomic_load_n(&g.ticking, __ATOMIC_ACQUIRE)) {
        return;
    }
    h.before = &g.mark[(made - 2) % O2N_FGP_PICS];
    h.number = made - 1;
    h.next = true;
}

void o2n_fgpace_hand_over(void)
{
    if (!h.open) {
        return;
    }
    if (holds()) {
        const uint64_t from = now_ns();
        while (holds() && now_ns() - from < HAND_OVER_NS) {
            (void)o2n_nvn_serve_early();
            svcSleepThread(250000);
        }
        hand_over(BY_PRESENT); /* nothing, if the thread did it */
        h.waits++;
        h.wait_ns += now_ns() - from;
    }
    h.open = false;
    O2nFgpPic *const x = o2n_fgp_pic(&g.pace, h.number);
    if (x) {
        x->queued = h.at;
    }
}

/* --- frame_gen_turns times ------------------------------------------------------------
 * Each picture says when it is to be shown, and nobody here waits. The display
 * queue is Android's: it leaves a picture alone until the time it carries, in
 * nanoseconds of the system's clock, which is also the clock of the times that
 * the queue tells. Whether Nintendo's keeps to that is what the log shows.
 *   A frame's two pictures get neighbouring refreshes, and each frame begins
 * where the one before it ended. Only a frame that cannot be done by then
 * begins later, by whole refreshes. The time is half a refresh before the one
 * that is meant, so that a small error of the clock does not matter. */

#define TIMES_DROP 32u /* how slowly the guess of the GPU's time comes down */

static struct {
    uint64_t next;       /* for the next image, 0: none */
    uint64_t last;       /* the refresh meant for the newest picture, 0: none */
    uint64_t need;       /* from the present of a generated picture to the GPU's end of it */
    uint64_t taken_from; /* pictures whose need is known */
    uint32_t n, late, unsure;
    uint64_t slack_ns;
} s;

Result __real_bqQueueBuffer(Binder *b, s32 buf, const BqBufferInput *in, BqBufferOutput *out);
Result __wrap_bqQueueBuffer(Binder *b, s32 buf, const BqBufferInput *in, BqBufferOutput *out);
Result __wrap_bqQueueBuffer(Binder *b, s32 buf, const BqBufferInput *in, BqBufferOutput *out)
{
    NWindow *const window = g_o2n_gfx.window;
    if (!s.next || !window || b != &window->bq) {
        return __real_bqQueueBuffer(b, buf, in, out);
    }
    BqBufferInput with = *in;
    with.timestamp = (s64)s.next;
    s.next = 0;
    return __real_bqQueueBuffer(b, buf, &with, out);
}

/* Up at once, down slowly. */
static void times_learn(void)
{
    const uint64_t made = g.pace.made;
    uint64_t i = s.taken_from;
    i = made > O2N_FGP_PICS && i < made - O2N_FGP_PICS ? made - O2N_FGP_PICS : i;
    for (; i < made; i++) {
        const O2nFgpPic *const x = o2n_fgp_pic(&g.pace, i);
        if (x && x->generated) {
            if (!x->done || !x->queued) {
                break;
            }
            const uint64_t took = x->done > x->queued ? x->done - x->queued : 0;
            s.need = took > s.need ? took : s.need - (s.need - took) / TIMES_DROP;
        }
    }
    s.taken_from = i;
}

void o2n_fgpace_time(void)
{
    const uint64_t made = g.pace.made;
    const O2nFgpPic *const x = runs() && made ? o2n_fgp_pic(&g.pace, made - 1) : NULL;
    const uint64_t n = __atomic_load_n(&g.ticks.n, __ATOMIC_ACQUIRE);
    const uint64_t period = __atomic_load_n(&g.ticks.period, __ATOMIC_ACQUIRE);
    s.next = 0;
    if (!x || !n || !period || !__atomic_load_n(&g.ticking, __ATOMIC_ACQUIRE)) {
        s.last = 0;
        s.unsure++;
        return;
    }
    const uint64_t tick = g.ticks.at[(n - 1) % O2N_FGP_TICKS];
    const uint64_t after = s.last ? s.last + period : 0; /* the one behind the last picture */
    uint64_t at = after;
    if (x->generated || !s.last) {
        times_learn();
        const uint64_t ready = now_ns() + s.need + TAKEN_DONE_NS;
        const uint64_t soonest = tick + (ready > tick ? (ready - tick + period - 1) / period : 0) * period;
        /* `after` was counted from an older refresh: a quarter is for that. */
        if (!s.last || soonest > after + period / 4 || after > soonest + 4 * period) {
            at = soonest;
            s.late += s.last != 0;
        } else {
            /* on today's grid */
            at = tick + (after > tick ? (after - tick + period / 2) / period : 0) * period;
            s.slack_ns += at - soonest < 8 * period ? at - soonest : 0;
        }
    }
    s.last = at;
    s.next = at - period / 2;
    s.n++;
}

static void times_log(void)
{
    O2N_INFO_LONG("NVN: frame gen turns: times: %u pictures got one, %u frames began later than "
                  "right behind the one before, %u had none; a generated picture is taken to need "
                  "%lu us after its present; %lu us to spare a frame",
                  s.n, s.late, s.unsure, (unsigned long)(s.need / 1000u),
                  (unsigned long)(s.slack_ns / 1000u / (s.n > 1 ? s.n / 2 : 1)));
    s.n = s.late = s.unsure = 0;
    s.slack_ns = 0;
}

void o2n_fgpace_turns_log(uint32_t turns)
{
    static const char *const k_name[] = {"off", "hold", "times"};
    times_log();
    mutexLock(&h.lock);
    const uint32_t n = h.ways[BY_REFRESH] + h.ways[BY_THREAD_LATE] + h.ways[BY_PRESENT];
    O2N_INFO_LONG("NVN: frame gen turns: it was %s in these frames; game's pictures handed over "
                  "after the generated one's refresh %u, without knowing it %u, by the next present "
                  "%u; kept %lu us on average; %u failed (last 0x%x); %u presents waited for that, "
                  "%lu us in all",
                  k_name[turns < 3 ? turns : 0], h.ways[BY_REFRESH], h.ways[BY_THREAD_LATE], h.ways[BY_PRESENT],
                  (unsigned long)(h.kept_ns / (n ? n : 1) / 1000u), h.failed, h.last_rc, h.waits,
                  (unsigned long)(h.wait_ns / 1000u));
    memset(h.ways, 0, sizeof(h.ways));
    h.kept_ns = 0;
    h.failed = 0;
    mutexUnlock(&h.lock);
    h.waits = 0;
    h.wait_ns = 0;
}

/* The newest picture went to the display. */
void o2n_fgpace_queued(void)
{
    O2nFgpPic *x = runs() && g.pace.made ? o2n_fgp_pic(&g.pace, g.pace.made - 1) : NULL;
    h.next = false;
    s.next = 0;
    if (!x || !x->asked || x->queued) {
        return;
    }
    if (!h.open) {
        x->queued = now_ns();
    } /* else it is kept here, and its time comes with o2n_fgpace_hand_over */
    if (x->generated) {
        return; /* the game's picture follows at once */
    }
    marks_read();
    if (++g.reals % 2 == 0) {
        history_ask();
    }
    o2n_fgp_settle(&g.pace, &g.ticks);
}

void o2n_fgpace_break(void)
{
    s.last = 0;
    if (runs()) {
        o2n_fgp_break(&g.pace);
    }
}

static void counts_log(const char *way, const O2nFgpCounts *c)
{
    const uint32_t n = c->pairs ? c->pairs : 1;
    O2N_INFO_LONG("NVN: frame gen pace, %s: %u pairs, %u.%u %% even (each picture for one refresh); "
                  "generated picture not seen, the game's took its refresh, %u; game's picture not "
                  "seen %u; "
                  "generated picture for 2 refreshes or more %u, game's picture for 2 %u, for 3 or "
                  "more %u; %u game's pictures without a generated one, %u of them 2 refreshes "
                  "after the picture before, %u later",
                  way, c->pairs, c->even * 100 / n, c->even * 1000 / n % 10,
                  c->gen_unseen, c->real_unseen, c->gen_long,
                  c->real_two, c->real_more, c->alone, c->alone_two, c->alone_late);
}

static void split_log(const char *what, const O2nFgpSplit *s)
{
    if (!s->n) {
        return;
    }
    const int64_t n = s->n;
    O2N_INFO_LONG("NVN: picture timing, %s: %u pictures; from the present to the screen, us: %ld "
                  "until the GPU ends the game's frame, %ld more to the end of its first picture, "
                  "%ld to the end of the game's own, %ld to the next refresh, %ld behind other "
                  "pictures. The first picture could have come 0 refreshes earlier %u, 1 %u, 2 %u, "
                  "3 or more %u",
                  what, s->n, (long)(s->frame / n / 1000), (long)(s->made / n / 1000),
                  (long)(s->second / n / 1000), (long)(s->refresh / n / 1000),
                  (long)(s->order / n / 1000), s->spare[0], s->spare[1], s->spare[2], s->spare[3]);
}

static void told_log(const char *what, const O2nFgpToldSplit *s)
{
    if (!s->n) {
        return;
    }
    const int64_t n = s->n;
    O2N_INFO_LONG("NVN: picture timing, told, %s: %u pictures; from the present to the screen %ld "
                  "us: of it %ld from the GPU's end of the first picture to its time and %ld from "
                  "there to the game's own. The first picture could have come 0 refreshes earlier "
                  "%u, 1 %u, 2 %u, 3 or more %u",
                  what, s->n, (long)(s->delay / n / 1000), (long)(s->wait / n / 1000),
                  (long)(s->turn / n / 1000), s->spare[0], s->spare[1], s->spare[2], s->spare[3]);
}

void o2n_fgpace_log(bool split)
{
    if (!runs()) {
        return;
    }
    O2nFgpWindow *w = &g.pace.w;
    if (w->gpu_n || w->lost || w->untold) {
        const uint64_t period = __atomic_load_n(&g.ticks.period, __ATOMIC_ACQUIRE);
        const uint64_t delay = w->delay_n ? w->delay_ns / w->delay_n / 1000u : 0;
        counts_log("worked out from refreshes and the GPU", &w->worked);
        counts_log("told by the display queue", &w->told);
        O2N_INFO_LONG("NVN: frame gen pace: both ways agree on %u pictures, differ on %u; not "
                      "known: %u worked out, %u told; %u told times not on a refresh; a refresh is "
                      "%lu.%03lu ms (%s, %lu put in, %lu pauses); history: %u replies, %u not "
                      "matched, %u unreadable, %u refused in all (last 0x%x)",
                      w->agree, w->differ, w->lost, w->untold, w->off_grid,
                      (unsigned long)(period / 1000000u), (unsigned long)(period / 1000u % 1000u),
                      __atomic_load_n(&g.ticking, __ATOMIC_RELAXED) ? "measured" : "not measured",
                      (unsigned long)g.ticks.filled, (unsigned long)g.ticks.restarts, g.answers,
                      g.unmatched, g.unread, g.refusals, g.last_rc);
        O2N_INFO_LONG("NVN: frame gen pace: by quarter of the refresh, from just after one to just "
                      "before the next: generated picture presented %u %u %u %u, ready %u %u %u %u; "
                      "game's picture presented %u %u %u %u, ready %u %u %u %u; from the game's "
                      "present to its picture on the screen %lu.%lu ms on average; GPU end minus "
                      "present %ld us at least",
                      w->queue_at[1][0], w->queue_at[1][1], w->queue_at[1][2], w->queue_at[1][3],
                      w->ready_at[1][0], w->ready_at[1][1], w->ready_at[1][2], w->ready_at[1][3],
                      w->queue_at[0][0], w->queue_at[0][1], w->queue_at[0][2], w->queue_at[0][3],
                      w->ready_at[0][0], w->ready_at[0][1], w->ready_at[0][2], w->ready_at[0][3],
                      (unsigned long)(delay / 1000u), (unsigned long)(delay / 100u % 10u),
                      (long)(w->gpu_least / 1000));
        if (w->told_n) {
            O2N_INFO_LONG("NVN: frame gen pace: told times of %u pictures: %ld us after a refresh on "
                          "average (%ld to %ld); %ld us after the GPU's end at least, before it %u. "
                          "Against the worked-out refresh: 2 or more earlier %u, 1 earlier %u, the "
                          "same %u, later %u",
                          w->told_n, (long)(w->phase / (int64_t)w->told_n / 1000),
                          (long)(w->phase_least / 1000), (long)(w->phase_most / 1000),
                          (long)(w->told_least / 1000), w->told_early, w->against[0],
                          w->against[1], w->against[2], w->against[3]);
        }
        if (split) {
            told_log("game's picture alone", &w->told_split[0]);
            told_log("behind a generated one", &w->told_split[1]);
            split_log("game's picture alone", &w->split[0]);
            split_log("behind a generated one", &w->split[1]);
            O2N_INFO("NVN: picture timing: a first picture takes %lu us alone and %lu us generated "
                     "at best; %u of %u pictures were done before their image was free as worked "
                     "out (%u images)",
                     (unsigned long)(g.pace.least[0] / 1000u),
                     (unsigned long)(g.pace.least[1] / 1000u), w->image_early, w->image_n,
                     g.pace.images);
        }
    }
    memset(w, 0, sizeof(*w));
}
