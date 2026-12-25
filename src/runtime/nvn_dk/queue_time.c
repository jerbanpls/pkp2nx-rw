/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- report timestamps in nanoseconds (gpu_timestamps) -----------------------------
 *
 * A counter report the game asks for goes from the GPU straight into the
 * game's memory: 64 bits of counter, then 64 bits of time. On Switch 1 that
 * time counts ticks (614.4 a microsecond), but an NVN 2 title reads
 * nanoseconds; one that turns it into seconds to steer its dynamic
 * resolution would see 0.61 of the GPU time it really used. So the service
 * thread remembers where each report goes and rewrites its time word once
 * the submit that wrote it is over. It checks at every submit and present,
 * oldest report first: a game that reads right away still finds ticks, one
 * that reads a frame later finds nanoseconds. Only the two timestamp
 * counters are rewritten; the time word of any other report stays in ticks.
 *
 * Sample counts (the game's occlusion queries) are remembered in every mode
 * but never changed. After their submit the value is read back from where
 * the game reads it, for the frame pacing summary (samples_read): a wrong
 * count steers what the game draws and no picture shows it.
 *
 * All of it on the service thread. */

/* The NVNcounterType values that matter here. */
enum { TS_TYPE_TIMESTAMP = 0, TS_TYPE_SAMPLES = 1, TS_TYPE_TIMESTAMP_TOP = 16 };

/* What is done with a report after its submit. */
enum { TS_NOTHING, TS_REWRITE, TS_COUNT };

typedef struct {
    uint64_t gpu;    /* where it goes; 0: dealt with */
    DkFence *fence;  /* passed after its submit; NULL while the list is open */
    uint64_t old_ts; /* a sample count's time word before the GPU's write */
    uint32_t seq;    /* the number of its list */
    uint32_t gen;    /* g_shown_gen when it was recorded */
    uint8_t queue, use;
    bool prog;       /* its list writes a progress report */
    bool old_ok;     /* old_ts could be read */
} TsPending;

/* More than a few frames ask for: only a stuck queue fills it. */
#define TS_RING 256u

static struct {
    uint32_t mode;       /* gpu_timestamps: O2N_TS_* */
    uint32_t head, tail; /* tail to head - 1 are on their way, oldest first */
    /* Times rewritten, those that stayed in ticks as the ring was full, and
       those the CPU has no address for. */
    uint64_t done, lost, nocpu;
    TsPending ring[TS_RING]; /* by index % TS_RING; the indices wrap */
} g_ts;

static uint32_t g_shown_gen; /* presents so far */

/* Sample counts. */
#define SC_LAST 24u /* fit into the summary's line */
static struct {
    struct { /* since the last frame pacing summary */
        uint64_t n, zero;     /* counts read, and those that were 0 */
        uint64_t min, max;
        uint64_t same_ts;     /* time word unchanged: the GPU's write is not visible */
        uint64_t nocpu, lost; /* no CPU address; no room in the ring */
        uint32_t lag_max;     /* most presents between recording and reading one */
    } now;
    uint32_t nlast; /* counts ever put into last[], a ring */
    struct {
        uint64_t samples;
        uint32_t gen; /* the present count it was recorded at */
    } last[SC_LAST];
} g_sc;

BOOT_OPTION(o2n_nvn_set_timestamps, uint32_t, g_ts.mode)

/* For any thread: the mode is set once at boot. */
uint32_t o2n_nvn_ts_mode(void)
{
    return g_ts.mode;
}

/* The reports on their way are nobody's any more (device_reset): they name
   fences of queues that are gone. */
static void ts_forget(void)
{
    g_ts.tail = g_ts.head;
}

/* --- where the CPU has GPU memory */

/* The partial block of pool h that holds the n bytes at gpu, or NULL. */
static const NvnRange *pool_part(const NvnPoolHost *h, uint64_t gpu, uint64_t n)
{
    const NvnRange *r = h->part.list;
    while (r && !(gpu >= r->gpu && gpu - r->gpu + n <= r->hi - r->lo)) {
        r = r->next;
    }
    return r;
}

static uint8_t *pool_part_cpu(const NvnPoolHost *h, uint64_t gpu, uint64_t n)
{
    const NvnRange *const r = pool_part(h, gpu, n);
    return r ? h->cpu + r->lo + (gpu - r->gpu) : NULL;
}

/* A GPU block with memory the CPU has: GPU addresses lo to hi (behind the
   last), at cpu. */
typedef struct {
    uint64_t lo, hi;
    uint8_t *cpu;
    uint32_t flags; /* its pool's, NVN_POOL_* */
} GpuCpuSpan;

/* The block of pool h that holds the n bytes at gpu: the one over the whole
   pool, or a partial one. */
static bool pool_span(const NvnPoolHost *h, uint64_t gpu, uint64_t n, GpuCpuSpan *o)
{
    const bool whole = __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 1;
    if (whole && gpu >= h->gpu && gpu - h->gpu + n <= h->size) {
        *o = (GpuCpuSpan){h->gpu, h->gpu + h->size, h->cpu, h->flags};
        return true;
    }
    const NvnRange *const r = pool_part(h, gpu, n);
    if (r) {
        *o = (GpuCpuSpan){r->gpu, r->gpu + (r->hi - r->lo), h->cpu + r->lo, h->flags};
    }
    return r != NULL;
}

/* Looks through the blocks of every pool that has none of the flags `without`.
   The lists of partial blocks are the service thread's. */
static bool span_walk(uint64_t gpu, uint64_t n, uint32_t without, GpuCpuSpan *o)
{
    const NvnPoolHost *h = g_nvn.pools, *const end = h + nvn_pools_top();
    while (h < end && !(h->used && h->cpu && !(h->flags & without) && pool_span(h, gpu, n, o))) {
        h++;
    }
    return h < end;
}

/* Asks the index of GPU blocks, which stays quick with thousands of pools. */
typedef enum { SPAN_NONE, SPAN_FOUND, SPAN_UNKNOWN } SpanAnswer;
static inline SpanAnswer span_indexed(uint64_t gpu, uint64_t n, GpuCpuSpan *o)
{
    const O2nSpanAnswer held = o2n_spanset_find(&g_nvn_gpu_spans, gpu);
    if (held.found <= 0) {
        return held.found ? SPAN_UNKNOWN : SPAN_NONE;
    }
    const O2nSpan at = held.span;
    if (at.aux == SPAN_OFF_NONE) {
        return SPAN_UNKNOWN;
    }
    if (at.tag - 1u >= NVN_MAX_POOLS || at.hi - gpu < n) {
        return SPAN_NONE;
    }
    const NvnPoolHost *h = &g_nvn.pools[at.tag - 1];
    const uint64_t start = (uint64_t)at.aux << 12, len = at.hi - at.lo;
    if (!h->used || !h->cpu || start > h->size || h->size - start < len) {
        return SPAN_NONE;
    }
    *o = (GpuCpuSpan){at.lo, at.hi, h->cpu + start, h->flags};
    return SPAN_FOUND;
}

/* Finds the pool block or partial block that holds the size bytes at gpu.
   False: there is none, or the CPU does not have its memory. */
static bool gpu_cpu_span(uint64_t gpu, uint64_t size, GpuCpuSpan *o)
{
    const SpanAnswer indexed = span_indexed(gpu, size, o);
    return indexed == SPAN_UNKNOWN ? span_walk(gpu, size, 0, o) : indexed == SPAN_FOUND;
}

/* Pools whose memory the game's threads cannot look at. */
#define POOLS_NOT_READ (NVN_POOL_CPU_NO_ACCESS | NVN_POOL_VIRTUAL)

/* Where the game's threads read the time word of a report, NULL if they
   cannot. */
static uint8_t *time_cpu(uint64_t gpu)
{
    GpuCpuSpan s;
    return span_walk(gpu, sizeof(uint64_t), POOLS_NOT_READ, &s) ? s.cpu + (gpu - s.lo) : NULL;
}

/* The same for a whole sample count. A game has thousands of these, so the
   index is asked first. */
static const uint8_t *samples_cpu(uint64_t gpu)
{
    GpuCpuSpan s;
    const SpanAnswer indexed = span_indexed(gpu, sizeof(ProgSlot), &s);
    if (indexed == SPAN_NONE || (indexed == SPAN_FOUND && (s.flags & POOLS_NOT_READ)) ||
        (indexed == SPAN_UNKNOWN && !span_walk(gpu, sizeof(ProgSlot), POOLS_NOT_READ, &s))) {
        return NULL;
    }
    return s.cpu + (gpu - s.lo);
}

/* --- the reports on their way */

static uint8_t ts_use(uint32_t type)
{
    switch (type) {
    case TS_TYPE_SAMPLES:
        return TS_COUNT;
    case TS_TYPE_TIMESTAMP:
    case TS_TYPE_TIMESTAMP_TOP:
        return g_ts.mode == O2N_TS_NS ? TS_REWRITE : TS_NOTHING;
    default:
        return TS_NOTHING;
    }
}

/* A queue is stuck. Its oldest report goes: a time stays in ticks, a count
   is never read. */
static void ts_push_out(void)
{
    const TsPending *const old = &g_ts.ring[g_ts.tail++ % TS_RING];
    if (old->gpu) {
        *(old->use == TS_COUNT ? &g_sc.now.lost : &g_ts.lost) += 1;
    }
}

/* Notes a report of an NVN counter type that q's open list writes to gpu. */
static void ts_note(const NvnQueueHost *q, uint64_t gpu, uint32_t type)
{
    const uint8_t use = gpu ? ts_use(type) : TS_NOTHING;
    if (use == TS_NOTHING) {
        return;
    }
    if (g_ts.head - g_ts.tail >= TS_RING) {
        if (use == TS_COUNT) {
            /* Wanted for the summary only: not worth a timestamp that still
               has to be rewritten. */
            g_sc.now.lost++;
            return;
        }
        ts_push_out();
    }
    TsPending *const e = &g_ts.ring[g_ts.head++ % TS_RING];
    *e = (TsPending){
        .gpu = gpu, .gen = g_shown_gen, .queue = (uint8_t)queue_index(q), .use = use};
    if (use == TS_COUNT) {
        /* The GPU's report will bring a later time than what is there now. */
        const uint8_t *const now = samples_cpu(gpu);
        e->old_ok = now != NULL;
        if (now) {
            memcpy(&e->old_ts, now + offsetof(ProgSlot, ts), sizeof(e->old_ts));
        }
    }
}

/* Reads a sample count whose submit is over. Without a cache flush, on
   purpose: this is the value a game thread gets. */
static void samples_read(const TsPending *e)
{
    const uint8_t *const at = samples_cpu(e->gpu);
    if (!at) {
        g_sc.now.nocpu++;
        return;
    }
    ProgSlot got;
    memcpy(&got, at, sizeof(got));
    const bool first = !g_sc.now.n++;
    if (first || got.value < g_sc.now.min) {
        g_sc.now.min = got.value;
    }
    if (first || got.value > g_sc.now.max) {
        g_sc.now.max = got.value;
    }
    g_sc.now.zero += !got.value;
    g_sc.now.same_ts += e->old_ok && got.ts == e->old_ts;
    const uint32_t lag = g_shown_gen - e->gen;
    if (lag > g_sc.now.lag_max) {
        g_sc.now.lag_max = lag;
    }
    const uint32_t k = g_sc.nlast++ % SC_LAST;
    g_sc.last[k].samples = got.value;
    g_sc.last[k].gen = e->gen;
}

/* q's open list ends as number seq, with f behind it, and with a progress
   report if prog: the reports noted in it can now be asked after. They are
   the queue's newest: behind the first one that has a fence there are none. */
static void ts_list_ends(const NvnQueueHost *q, DkFence *f, uint32_t seq, bool prog)
{
    const uint32_t qi = queue_index(q);
    for (uint32_t i = g_ts.head; i != g_ts.tail;) {
        TsPending *const e = &g_ts.ring[--i % TS_RING];
        if (e->queue != qi) {
            continue;
        }
        if (e->fence) {
            return;
        }
        e->fence = f;
        e->seq = seq;
        e->prog = prog;
    }
}

/* Whether the GPU is past the list of e, a submitted report. */
static bool ts_done(const TsPending *e)
{
    const ListState told = e->prog ? list_passed(&g_rings[e->queue], e->seq) : LIST_UNTOLD;
    if (told != LIST_UNTOLD) {
        g_passed_told.by_report++;
        return told == LIST_PASSED;
    }
    g_passed_told.by_fence++;
    return fence_passed(e->fence);
}

/* Whether a report after entry i (whose list is over) went to the same
   place and is there already. Then the memory holds the later one's time,
   and it alone may rewrite it, or it would be converted twice. */
static bool ts_overwritten(uint32_t i)
{
    const TsPending *e = &g_ts.ring[i % TS_RING];
    while (++i != g_ts.head) {
        const TsPending *later = &g_ts.ring[i % TS_RING];
        if (later->gpu != e->gpu || !later->fence) {
            continue;
        }
        const bool same_list = later->queue == e->queue && later->seq == e->seq;
        if (same_list || ts_done(later)) {
            return true;
        }
    }
    return false;
}

/* Rewrites the time word at gpu from ticks to nanoseconds. */
static void ts_convert(uint64_t gpu)
{
    uint8_t *const at = time_cpu(gpu);
    if (!at) {
        g_ts.nocpu++;
        return;
    }
    /* The GPU wrote behind the CPU's cache: a stale line goes first. After
       that the result goes to memory, for a game that invalidates its cache
       before it reads. */
    uint64_t word;
    armDCacheFlush(at, sizeof(word));
    memcpy(&word, at, sizeof(word));
    const uint64_t ns = o2n_gpu_ticks_to_ns(word);
    memcpy(at, &ns, sizeof(ns));
    armDCacheFlush(at, sizeof(ns));
    g_ts.done++;
}

/* The list of entry i is over: what its report left in memory is used. */
static void ts_take(uint32_t i)
{
    const TsPending *e = &g_ts.ring[i % TS_RING];
    if (ts_overwritten(i)) {
        return;
    }
    if (e->use == TS_COUNT) {
        samples_read(e);
    } else {
        ts_convert(e->gpu + offsetof(ProgSlot, ts));
    }
}

/* Deals with every noted report whose list is over. A queue's reports arrive
   in their order: past its first open one that is not there yet, the queue
   is not asked about again. */
static void ts_poll(void)
{
    uint32_t waiting = 0; /* a bit for each such queue */
    for (uint32_t i = g_ts.tail; i != g_ts.head; i++) {
        TsPending *e = &g_ts.ring[i % TS_RING];
        const uint32_t queue = 1u << e->queue;
        if (e->gpu && !(waiting & queue)) {
            if (e->fence && ts_done(e)) {
                ts_take(i);
                e->gpu = 0;
            } else {
                waiting |= queue;
            }
        }
        /* The tail goes along while all before it are dealt with. */
        g_ts.tail += i == g_ts.tail && !e->gpu;
    }
}
