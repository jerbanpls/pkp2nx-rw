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
 * the game reads it, for the frame pacing summary (sc_done): a wrong count
 * steers what the game draws and no picture shows it.
 *
 * All of it on the service thread. */
#define TS_PENDING 256u

/* The NVNcounterType values that matter here. */
enum { TS_TYPE_TIMESTAMP = 0, TS_TYPE_SAMPLES = 1, TS_TYPE_TIMESTAMP_TOP = 16 };

/* A report on its way. */
typedef struct {
    uint64_t gpu;    /* where it goes; 0: dealt with */
    DkFence *fence;  /* passed after its submit; NULL while the list is open */
    uint64_t old_ts; /* a sample count's time word before the GPU's write */
    uint32_t queue, seq; /* the list it is in, for list_passed */
    uint32_t gen;    /* g_shown_gen when it was recorded */
    bool prog;       /* that list writes a progress report */
    bool ns, count;  /* to be rewritten; a sample count */
    bool old_ok;     /* old_ts could be read */
} TsPending;

/* Entries tail to head - 1, oldest first; the indices wrap at 32 bits. */
static TsPending g_ts[TS_PENDING];
static uint32_t g_ts_head, g_ts_tail;
static uint32_t g_ts_mode; /* O2N_TS_* */
static uint64_t g_ts_done, g_ts_lost, g_ts_nocpu;
static uint32_t g_shown_gen; /* presents so far */

/* Sample counts read since the last frame pacing summary, and the last
   SC_LAST of them with the present count they were recorded at. */
#define SC_LAST 24u
static struct {
    uint64_t n, zero;      /* counts read, and those that were 0 */
    uint64_t min, max;
    uint64_t same_ts;      /* time word unchanged: the GPU's write is not visible */
    uint64_t nocpu, lost;  /* no CPU address; pushed out of the ring */
    uint32_t lag_max;      /* most presents between recording and reading one */
    uint32_t nlast;        /* counts ever put into last[] */
    uint64_t last[SC_LAST];
    uint32_t last_gen[SC_LAST];
} g_sc;

/* For any thread: the mode is set once at boot. */
uint32_t o2n_nvn_ts_mode(void)
{
    return g_ts_mode;
}

BOOT_OPTION(o2n_nvn_set_timestamps, uint32_t, g_ts_mode)

static bool fence_passed(DkFence *f);

/* A pool in use whose memory the CPU can reach. */
static inline bool pool_cpu_readable(const NvnPoolHost *h)
{
    return h->used && h->cpu && !(h->flags & (NVN_POOL_CPU_NO_ACCESS | NVN_POOL_VIRTUAL));
}

/* Where the CPU has n bytes at gpu if one partial block of pool h holds them
   all; else NULL. */
static uint8_t *pool_part_cpu(const NvnPoolHost *h, uint64_t gpu, uint64_t n)
{
    for (const NvnRange *r = h->part.list; r; r = r->next) {
        const uint64_t at = gpu - r->gpu, len = r->hi - r->lo;
        if (gpu >= r->gpu && at + n <= len) {
            return h->cpu + r->lo + at;
        }
    }
    return NULL;
}

/* Where the CPU finds the n bytes at gpu, NULL if it cannot: looks through
   each pool's whole block and partial blocks. */
static uint8_t *ts_cpu(uint64_t gpu, uint64_t n)
{
    const uint32_t top = nvn_pools_top();
    uint8_t *cpu = NULL;
    for (uint32_t i = 0; i < top && !cpu; i++) {
        const NvnPoolHost *h = &g_nvn.pools[i];
        if (!pool_cpu_readable(h)) {
            continue;
        }
        const bool whole = __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 1;
        cpu = whole && gpu >= h->gpu && gpu - h->gpu + n <= h->size ? h->cpu + (gpu - h->gpu)
                                                                    : pool_part_cpu(h, gpu, n);
    }
    return cpu;
}

/* GPU addresses lo to hi, memory of the game's that the CPU has at cpu. */
typedef struct {
    uint64_t lo, hi; /* hi: behind the last */
    const uint8_t *cpu;
} GpuCpuSpan;

/* Asks the index of GPU blocks, which stays quick with thousands of pools,
   for the block that holds the size bytes at gpu: 1 if it is *o, of pool *in,
   0 if there is none with memory the CPU has, -1 if the index does not know
   and only a walk through the pools can tell. */
static inline int block_indexed(uint64_t gpu, uint64_t size, GpuCpuSpan *o, const NvnPoolHost **in)
{
    O2nSpan at;
    const int known = o2n_spanset_find_span(&g_nvn_gpu_spans, gpu, &at);
    if (known != 1) {
        return known ? -1 : 0;
    }
    if (at.aux == SPAN_OFF_NONE) {
        return -1;
    }
    if (at.tag - 1u >= NVN_MAX_POOLS || at.hi - gpu < size) {
        return 0;
    }
    const NvnPoolHost *h = &g_nvn.pools[at.tag - 1];
    const uint64_t start = (uint64_t)at.aux << 12, len = at.hi - at.lo;
    if (!h->used || !h->cpu || start > h->size || h->size - start < len) {
        return 0;
    }
    *o = (GpuCpuSpan){at.lo, at.hi, h->cpu + start};
    *in = h;
    return 1;
}

/* ts_cpu for the 16 bytes of a sample count, without its walk if possible. */
static const uint8_t *sc_cpu(uint64_t gpu)
{
    GpuCpuSpan block;
    const NvnPoolHost *h;
    switch (block_indexed(gpu, 16, &block, &h)) {
    case 0:
        return NULL;
    case 1:
        return pool_cpu_readable(h) ? block.cpu + (gpu - block.lo) : NULL;
    default:
        return ts_cpu(gpu, 16);
    }
}

/* Notes a report of an NVN counter type that q's open list writes to gpu. */
static void ts_note(const NvnQueueHost *q, uint64_t gpu, uint32_t type)
{
    const bool count = type == TS_TYPE_SAMPLES;
    const bool ns = (type == TS_TYPE_TIMESTAMP || type == TS_TYPE_TIMESTAMP_TOP) &&
                    g_ts_mode == O2N_TS_NS;
    if (!gpu || !(ns || count)) {
        return;
    }
    if (g_ts_head - g_ts_tail >= TS_PENDING) {
        if (!ns) {
            /* Wanted for the summary only: not worth a timestamp that still
               has to be rewritten. */
            g_sc.lost++;
            return;
        }
        /* A queue is stuck. Its oldest report goes: a time stays in ticks, a
           count is never read. */
        const TsPending *old = &g_ts[g_ts_tail++ % TS_PENDING];
        if (old->gpu) {
            g_ts_lost += old->ns;
            g_sc.lost += old->count;
        }
    }
    TsPending *e = &g_ts[g_ts_head++ % TS_PENDING];
    *e = (TsPending){.gpu = gpu, .queue = queue_index(q), .gen = g_shown_gen, .ns = ns,
                     .count = count};
    /* The GPU's report will bring a later time than what is there now. */
    const uint8_t *now = count ? sc_cpu(gpu) : NULL;
    if (now) {
        memcpy(&e->old_ts, now + 8, sizeof(e->old_ts));
        e->old_ok = true;
    }
}

/* Reads a sample count whose submit is over. Without a cache flush, on
   purpose: this is the value a game thread gets. */
static void sc_done(const TsPending *e)
{
    const uint8_t *at = sc_cpu(e->gpu);
    if (!at) {
        g_sc.nocpu++;
        return;
    }
    uint64_t rep[2]; /* the count, the time */
    memcpy(rep, at, sizeof(rep));
    if (!g_sc.n++) {
        g_sc.min = g_sc.max = rep[0];
    } else if (rep[0] < g_sc.min) {
        g_sc.min = rep[0];
    } else if (rep[0] > g_sc.max) {
        g_sc.max = rep[0];
    }
    if (!rep[0]) {
        g_sc.zero++;
    }
    if (e->old_ok && rep[1] == e->old_ts) {
        g_sc.same_ts++;
    }
    const uint32_t lag = g_shown_gen - e->gen;
    if (lag > g_sc.lag_max) {
        g_sc.lag_max = lag;
    }
    const uint32_t k = g_sc.nlast++ % SC_LAST;
    g_sc.last[k] = rep[0];
    g_sc.last_gen[k] = e->gen;
}

/* q's open list ends as number seq, with f behind it, and with a progress
   report if prog: the reports noted in it can now be asked after. */
static void ts_submitted(const NvnQueueHost *q, DkFence *f, uint32_t seq, bool prog)
{
    const uint32_t qi = queue_index(q);
    for (uint32_t i = g_ts_tail; i != g_ts_head; i++) {
        TsPending *e = &g_ts[i % TS_PENDING];
        if (!e->gpu || e->fence || e->queue != qi) {
            continue;
        }
        e->fence = f;
        e->seq = seq;
        e->prog = prog;
    }
}

/* Whether the GPU is past the list of e, a submitted report. */
static bool ts_done(const TsPending *e)
{
    const int passed = e->prog ? list_passed(&g_rings[e->queue], e->seq) : -1;
    if (passed < 0) {
        g_prog_waited++;
        return fence_passed(e->fence);
    }
    g_prog_skipped++;
    return passed;
}

/* Whether a report after entry i (whose list is over) went to the same
   place and is there already. Then the memory holds the later one's time,
   and it alone may rewrite it, or it would be converted twice. */
static bool ts_overwritten(uint32_t i)
{
    const TsPending *e = &g_ts[i % TS_PENDING];
    while (++i != g_ts_head) {
        const TsPending *later = &g_ts[i % TS_PENDING];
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
    uint8_t *at = ts_cpu(gpu, 8);
    if (!at) {
        g_ts_nocpu++;
        return;
    }
    /* The GPU wrote behind the CPU's cache: the first flush drops a stale
       line, the second puts the result in memory for a reader that
       invalidates its cache. */
    uint64_t t;
    armDCacheFlush(at, sizeof(t));
    memcpy(&t, at, sizeof(t));
    t = o2n_gpu_ticks_to_ns(t);
    memcpy(at, &t, sizeof(t));
    armDCacheFlush(at, sizeof(t));
    g_ts_done++;
}

/* The list of entry i is over: what its report left in memory is used. */
static void ts_take(uint32_t i)
{
    const TsPending *e = &g_ts[i % TS_PENDING];
    if (ts_overwritten(i)) {
        return;
    }
    if (e->count) {
        sc_done(e);
    }
    if (e->ns) {
        ts_convert(e->gpu + 8);
    }
}

/* Deals with every noted report whose list is over. A queue's reports arrive
   in their order: past its first open one that is not there yet, the queue
   is not asked about again. */
static void ts_poll(void)
{
    uint32_t waiting = 0; /* a bit for each such queue */
    for (uint32_t i = g_ts_tail; i != g_ts_head; i++) {
        TsPending *e = &g_ts[i % TS_PENDING];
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
        g_ts_tail += i == g_ts_tail && !e->gpu;
    }
}

/* A block of at least size bytes for one queue; flags 0: deko3d's default. */
static DkMemBlock queue_mem(uint32_t size, uint32_t flags)
{
    const DkMemBlockMaker maker = block_maker(
        size, flags ? flags : DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    return memblock_create(&maker);
}

/* Frees what queue_init made besides the queue, which has to be gone, or was
   never made: the GPU may read none of it any more. */
static void queue_parts_free(NvnQueueHost *q, QueueRing *r)
{
    if (q->cb) {
        dkCmdBufDestroy(q->cb);
        q->cb = NULL;
    }
    block_free(&r->ring);
    block_free(&r->c0);
    q->rs.own.gpu = 0;
    /* The run watchdog reads the reports from its own thread: it must not
       find them once their block goes. */
    __atomic_store_n(&r->prog_cpu, NULL, __ATOMIC_RELEASE);
    block_free(&r->prog);
}

/* The state a deko3d queue starts with, where it is not all zero. */
static void replay_state_defaults(NvnReplayState *rs)
{
    dkRasterizerStateDefaults(&rs->rast.state);
    const uint32_t straight = DkSwizzle_PositiveX | DkSwizzle_PositiveY << 8 |
                              DkSwizzle_PositiveZ << 16 | (uint32_t)DkSwizzle_PositiveW << 24;
    for (uint32_t i = 0; i < 16; i++) {
        rs->view.port[i].far = 1.0f;
        rs->view.swizzle[i] = straight;
        rs->view.scissor[i] = (DkScissor){.width = 0xFFFF, .height = 0xFFFF};
    }
    memset(rs->depth.stencil_mask, 0xFF, sizeof(rs->depth.stencil_mask));
    memset(rs->depth.stencil_vmask, 0xFF, sizeof(rs->depth.stencil_vmask));
}

/* The block a queue's progress reports go to, all of them still to come. */
static void queue_reports_make(QueueRing *r, uint32_t slot)
{
    const uint32_t size = PROG_N * sizeof(ProgSlot);
    r->prog = queue_mem(size, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (!r->prog) {
        O2N_ERR("NVN: deko3d queue %u cannot report which list it finished (no memory): its "
                "command slices are freed by a fence each",
                slot);
        return;
    }
    r->prog_gpu = dkMemBlockGetGpuAddr(r->prog);
    r->prog_cpu = memset(dkMemBlockGetCpuAddr(r->prog), 0, size);
}

/* Banks 0 and 2 of the graphics stages: words nobody sets read 0. */
static void queue_banks_make(NvnReplayState *rs, const QueueRing *r, uint32_t slot)
{
    if (!r->c0) {
        O2N_ERR("NVN: deko3d queue %u has no block for the constant banks 0 and 2 of its graphics "
                "shaders; those that read them read nothing",
                slot);
        return;
    }
    memset(dkMemBlockGetCpuAddr(r->c0), 0, C0_GFX_BLOCK);
    rs->own.gpu = dkMemBlockGetGpuAddr(r->c0);
}

/* The game draws on the first queue it opens: that one gets the big ring,
   command memory and scratch while it is there. */
static bool queue_main_taken(void)
{
    const NvnQueueHost *q = g_nvn.queues, *const end = q + NVN_MAX_QUEUES;
    while (q < end && !(q->q && q->main)) {
        q++;
    }
    return q < end;
}

/* flags are the game's: deko3d's queues all do graphics, compute and copies.
   The slot is free, so it has no queue open. */
static uint32_t queue_init(uint32_t slot, uint32_t flags)
{
    (void)flags;
    if (make_device(g_nvn.origin, g_nvn.depth)) {
        return k_fail;
    }
    NvnQueueHost *const q = &g_nvn.queues[slot - 1];
    QueueRing *const r = &g_rings[slot - 1];
    q->q = NULL;
    q->cb = NULL;
    q->in_error = 0;
    memset(r, 0, sizeof(*r));
    memset(&q->rs, 0, sizeof(q->rs));
    const bool small = queue_main_taken();
    r->nslices = small ? RING_SLICES_SMALL : RING_SLICES;
    r->ring = queue_mem(r->nslices * RING_SLICE, 0);
    r->c0 = queue_mem(C0_GFX_BLOCK, 0);
    queue_reports_make(r, slot);
    queue_banks_make(&q->rs, r, slot);

    DkQueueMaker want;
    dkQueueMakerDefaults(&want, g_nvn.dev);
    want.perWarpScratchMemorySize = small ? SMALL_SCRATCH_PER_WARP : g_queue_scratch;
    want.commandMemorySize = small ? SMALL_QUEUE_CMDMEM : QUEUE_CMDMEM;
    want.flushThreshold = want.commandMemorySize; /* why: at QUEUE_CMDMEM */
    const bool no_zcull = g_zcull == 2 || (g_zcull == 1 && small);
    want.flags |= no_zcull ? DkQueueFlags_DisableZcull : 0;
    if (r->ring) {
        DkCmdBufMaker recorder;
        dkCmdBufMakerDefaults(&recorder, g_nvn.dev);
        recorder.cbAddMem = cb_add_mem;
        recorder.userData = q;
        q->cb = dkCmdBufCreate(&recorder);
    }
    if (q->cb) {
        q->q = dkQueueCreate(&want);
    }
    if (!q->q) {
        q->main = false;
        q->scratch = 0;
        O2N_ERR("NVN: deko3d did not make queue %u", slot);
        queue_parts_free(q, r);
        return k_fail;
    }
    q->main = !small;
    q->scratch = want.perWarpScratchMemorySize;
    replay_state_defaults(&q->rs);
    const uint32_t warps = (g_gpu_sms ? g_gpu_sms : 2) * (g_gpu_warps ? g_gpu_warps : 128);
    O2N_INFO("NVN: deko3d queue %u: scratch 0x%x per warp (%lu KiB), command ring %u KiB%s%s", slot,
             q->scratch, LU((uint64_t)q->scratch * warps >> 10), r->nslices * (RING_SLICE >> 10),
             small ? ", enough on the first queue for any shader" : "",
             no_zcull ? "; no zcull (gpu_zcull)" : "");
    return 0;
}

static uint32_t queue_fini(uint32_t slot)
{
    const uint32_t qi = slot - 1;
    NvnQueueHost *const q = &g_nvn.queues[qi];
    QueueRing *const r = &g_rings[qi];
    if (q->q) {
        dkQueueWaitIdle(q->q);
        /* Submits look for an error too, but not behind the very last one. */
        if (dkQueueIsInErrorState(q->q)) {
            O2N_ERR("NVN: the GPU channel of queue %u has failed; the queue is closed after %lu "
                    "submits",
                    slot, LU(q->submits));
        }
        dkQueueDestroy(q->q);
        q->q = NULL;
    }
    /* From here on the GPU reads none of its memory. */
    queue_parts_free(q, r);
    queue_block_free(&r->clr);
    queue_block_free(&r->stg);
    queue_block_free(&r->bsrc);
    queue_block_free(&r->bdst);
    r->clr_filled = false;
    for (uint32_t part = 0; part < C0_RING_PARTS; part++) {
        g_cs_state[part][qi] = 0;
    }
    q->scratch = 0;
    q->main = false;
    O2N_INFO("NVN: queue %u is closed after %lu submits with %lu records and %lu draws; %lu draws "
             "were skipped",
             slot, LU(q->submits), LU(q->records), LU(q->draws), LU(q->skipped_draws));
    __atomic_store_n(&q->used, 0, __ATOMIC_RELEASE); /* last: the slot can be taken now */
    return 0;
}

static void dd_kept(uint32_t slot, const NvnTexHost *h);

static uint32_t view_level(const NvnView *v)
{
    return (v->set & NVN_VIEW_LEVELS) ? v->base_level : 0;
}

/* Whether a view of a format has the memory layout of the image's own: as
   many bytes in blocks as large. Formats we do not know pass. */
static bool view_format_fits(uint32_t image, uint32_t view, char *why, size_t n)
{
    const O2nNvnFormat *fi = o2n_nvn_format(image), *fv = o2n_nvn_format(view);
    uint32_t iw = 1, ih = 1, vw = 1, vh = 1;
    const uint32_t ib = fi && fi->image ? o2n_dk_format_block(fi->image, &iw, &ih) : 0;
    const uint32_t vb = fv && fv->image ? o2n_dk_format_block(fv->image, &vw, &vh) : 0;
    if (!ib || !vb || (ib == vb && iw == vw && ih == vh)) {
        return true;
    }
    snprintf(why, n, "format 0x%x (%u bytes a %ux%u block, the image's %u a %ux%u)", view, vb, vw,
             vh, ib, iw, ih);
    return false;
}

/* What of a view is not inside the image of texture slot h, in why; true if
   something is. */
static bool view_outside(const NvnTexHost *h, const NvnView *view, char *why, size_t n)
{
    if ((view->set & NVN_VIEW_FORMAT) && !view_format_fits(h->format, view->format, why, n)) {
        return true;
    }
    /* The image starts at the game's level h->cut (texture_size). */
    if ((view->set & NVN_VIEW_LEVELS) && h->levels && view->base_level >= h->cut + h->levels) {
        snprintf(why, n, "level %u, past the %u the image has from its level %u up",
                 view->base_level, h->levels, h->cut);
        return true;
    }
    if ((view->set & NVN_VIEW_LAYERS) && h->layers && view->min_layer >= h->layers) {
        snprintf(why, n, "layer %u, past the %u of the image", view->min_layer, h->layers);
        return true;
    }
    return false;
}

/* Whether a target, clear or copy through view stays inside the image of
   texture slot h. deko3d checks views only in its debug build (dk_image.cpp
   ImageInfo::fromImageView). In the release build a format with more bytes
   a block makes the target wider in memory, and a level or layer that does
   not exist starts behind the image: the GPU writes over other textures or
   faults on unmapped space. Too many layers are no reason to refuse;
   target_view cuts them. */
static bool view_fits(uint32_t slot, const NvnTexHost *h, const NvnView *view)
{
    static uint32_t told;
    char why[96];
    if (!view_outside(h, view, why, sizeof(why))) {
        return true;
    }
    if (told < 16) {
        told++;
        O2N_ERR("NVN: texture %u (%ux%u format 0x%x, pool %u +0x%lx): a render target, clear or "
                "copy asks for a view with %s. deko3d would address memory past the image, so "
                "this is skipped",
                slot, h->width, h->height, h->format, h->pool, LU(h->poff), why);
    }
    return false;
}

/* texture_size left the target's level out of the image. */
static void target_cut_note(const RecTarget *t, const NvnTexHost *h)
{
    if (__atomic_fetch_add(&g_cut_refused, 1, __ATOMIC_RELAXED) < 4) {
        O2N_INFO("NVN: skipped: a copy or target use of level %u of texture %u, of which "
                 "texture_size keeps the levels from %u on",
                 view_level(&t->view), t->tex, h->cut);
    }
}

/* The game has finalized the target's texture. A few are told, which is
   enough: the self-test makes one at each start. */
static void target_kept_note(const RecTarget *t, const NvnTexHost *h)
{
    static uint32_t told;
    dd_kept(t->tex, h);
    if (told < 3) {
        told++;
        O2N_INFO("NVN: the game finalized render target texture %u (%ux%u, NVN format 0x%x) "
                 "before an earlier recorded command with it ran. Such commands still get its "
                 "image, as on the console, where a command holds the texture's address",
                 t->tex, h->width, h->height, h->format);
    }
}

/* The deko3d view of a render target or of one side of a copy or clear.
   False: there is nothing to draw into or copy, and the work is skipped. */
static bool target_view(const RecTarget *t, DkImageView *v)
{
    const NvnTexHost *const h = t->tex ? nvn_tex_host(t->tex) : NULL;
    if (!h || !h->ok) {
        return false;
    }
    if (view_level(&t->view) < h->cut) {
        target_cut_note(t, h);
        return false;
    }
    if (h->fini) {
        target_kept_note(t, h);
    }
    const NvnView *const asked = t->view.set ? &t->view : NULL;
    if (asked && !view_fits(t->tex, h, asked)) {
        return false;
    }
    if (!o2n_nvn_view(t->tex, asked, v)) {
        return false;
    }
    if (h->target == NVN_TARGET_3D) {
        /* Always the whole volume, typed as 3D. deko3d's release build takes
           a layer offset on a 3D target as whole volumes to skip (its debug
           build refuses one) and targets all slices anyway; typed as
           anything else, a step of one layer is again a whole volume. Clears
           per slice would land far behind the texture. The callers choose
           the slices: clear_texture by layer, copies by the region's z
           (view_slice). Registered textures and images do not come through
           here: a descriptor's address does not move with the layer of a 3D
           image. */
        v->type = DkImageType_None;
        v->layerOffset = v->layerCount = 0;
        return true;
    }
    const uint32_t end = v->layerOffset + (uint32_t)v->layerCount;
    if (v->layerCount && h->layers && end > h->layers) {
        v->layerCount = (uint16_t)(h->layers - v->layerOffset);
    }
    return true;
}

/* Logs and one-time work reached from the replay's per-draw code: kept out
   of line, away from the code every draw runs. */
#define SELDOM __attribute__((cold, noinline))

/* The first shader bindings with nothing behind them are logged, 8 of each
   kind. */
static uint32_t g_unbound_cbuf, g_unbound_sbuf;

/* For the frame pacing summary: bind calls, vertex attribute and stream
   states sent, and those not sent because the GPU had them. */
static uint64_t g_bc_calls;
static uint64_t g_vs_sent, g_vs_repeats;

/* Adds key to the list seen of *n keys (cap at most). False: it was there,
   or the list is full. */
static bool key_note(uint64_t *seen, uint32_t *n, uint32_t cap, uint64_t key)
{
    for (uint32_t i = 0; i < *n; i++) {
        if (seen[i] == key) {
            return false;
        }
    }
    if (*n >= cap) {
        return false;
    }
    seen[(*n)++] = key;
    return true;
}

/* --- work after compute jobs that no barrier waited for ---------------------
 *
 * NVN wants an order-primitives barrier between a dispatch and a draw that
 * needs its result. In deko3d that is a wait for idle of the 3D engine,
 * which waits for compute jobs too; its fragments and tiles barriers do not,
 * nor do cache invalidations alone. Whether the Switch 2 (driver or GPU)
 * orders a draw without the barrier is not known, so the runtime adds none:
 * it counts these draws for the frame pacing summary and names the shaders.
 *
 * A stretch of compute work (NvnQueueHost.compute) runs from a queue's first
 * dispatch to the next waiting barrier or draw. */
enum { CO_NONE, CO_CACHES, CO_FRAGMENTS }; /* the barriers since: k_co_gap */
static const char *const k_co_gap[] = {"no barrier", "cache invalidations only",
                                       "only an order-fragments or tiles barrier"};
static uint64_t g_co_open[3]; /* stretches a draw ended, by those barriers */
static uint64_t g_co_waited;  /* stretches a waiting barrier ended */
static uint64_t g_co_cs;      /* dispatches into an open stretch: they may overlap */
#define CO_KEYS 16u
static uint64_t g_co_key[CO_KEYS], g_co_cskey[CO_KEYS]; /* logged: before a draw, a dispatch */
static uint32_t g_co_nkey, g_co_ncskey;

static uint64_t prog_stage_key(const NvnProgHost *p, uint32_t stage);

static uint32_t compute_gap(const NvnQueueHost *q)
{
    if (!q->compute.bits) {
        return CO_NONE;
    }
    const uint32_t frag = NVN_BARRIER_ORDER_FRAGMENTS | NVN_BARRIER_ORDER_FRAGMENTS_TILED;
    return q->compute.bits & frag ? CO_FRAGMENTS : CO_CACHES;
}

/* q dispatches compute shader key: part of the open stretch, or a new one. */
static void compute_open(NvnQueueHost *q, uint64_t key)
{
    if (!q->compute.open) {
        q->compute.bits = q->compute.nkeys = 0;
    }
    q->compute.open = true;
    uint32_t n = q->compute.nkeys;
    if (key_note(q->compute.keys, &n, sizeof(q->compute.keys) / sizeof(q->compute.keys[0]), key)) {
        q->compute.nkeys = (uint8_t)n;
    }
}

/* q draws: ends an open stretch. Each of its shaders is logged once. */
static void compute_order(NvnQueueHost *q)
{
    if (!q->compute.open) {
        return;
    }
    q->compute.open = false; /* compute_gap reads the bits only */
    const uint32_t gap = compute_gap(q);
    const NvnProgHost *const vertex = nvn_prog_host(q->rs.prog.gfx[DkStage_Vertex]);
    g_co_open[gap]++;
    for (uint32_t j = 0; j < q->compute.nkeys; j++) {
        const uint64_t key = q->compute.keys[j];
        if (key_note(g_co_key, &g_co_nkey, CO_KEYS, key)) {
            O2N_INFO_LONG("NVN: queue %u: compute shader %016lx is followed by a draw (vertex "
                          "shader %016lx) with %s in between; it is number %u of the %u shaders "
                          "since the last barrier that waited for compute work (line %u of at "
                          "most %u about such shaders)",
                          queue_index(q) + 1, LU(key), LU(prog_stage_key(vertex, DkStage_Vertex)),
                          k_co_gap[gap], j + 1, (unsigned)q->compute.nkeys, g_co_nkey, CO_KEYS);
        }
    }
}

/* Ends an open stretch with a wait. For an event signal (other than at the
   top of the pipe), a sync's fence and a list's end, whose fences free
   memory the list reads. A release at the bottom of the 3D pipe does not
   wait for compute jobs, so another queue could read their result too
   early; deko3d documents that the 3D wait for idle covers them. The
   Switch 2 driver does as much: a compute wait for idle and a release on the
   compute engine. */
static void compute_wait(NvnQueueHost *q)
{
    if (!q->compute.open) {
        return;
    }
    dkCmdBufBarrier(q->cb, DkBarrier_Primitives, 0);
    q->compute.open = false;
}

/* q is about to dispatch compute shader key: counted in an open stretch, and
   logged once with the shader before it. */
static void compute_order_cs(NvnQueueHost *q, uint64_t key)
{
    if (!q->compute.open) {
        return;
    }
    g_co_cs++;
    if (!key_note(g_co_cskey, &g_co_ncskey, CO_KEYS, key)) {
        return;
    }
    const uint32_t n = q->compute.nkeys;
    O2N_INFO("NVN: queue %u: after compute shader %016lx (the last of %u since the last barrier "
             "that waited for compute work) comes compute shader %016lx, with %s in between "
             "(line %u of at most %u about such shaders)",
             queue_index(q) + 1, LU(n ? q->compute.keys[n - 1] : 0), n, LU(key),
             k_co_gap[compute_gap(q)], g_co_ncskey, CO_KEYS);
}

/* --- clears that repeat (gpu_clear_skip: o2n/config.h, o2n/clearskip.h) ------
 *
 * A clear equal to the armed one is not sent. One tracker does for every
 * queue: the service thread replays submits one after the other, and
 * nothing is armed where one starts or ends. A submit's clears count only
 * once it has bound targets and set scissor 0 itself; before that the GPU's
 * state may differ from the replay's. */
static O2nClearSkip g_cs;
_Static_assert(sizeof(RecRenderTargets) <= O2N_CS_TARGETS_MAX, "clear skip targets");
static uint32_t g_clear_skip_mode;
static bool g_clear_skip = true;
static bool g_cs_bound, g_cs_scissor; /* this submit has done each */

/* Since the last frame pacing summary: clears not sent, and what disarmed
   one: a record (its OP_*) or one of these reasons. */
enum { CS_WHY_BIND = OP_COUNT, CS_WHY_CLEAR, CS_WHY_SUBMIT, CS_WHY_NOBIND, CS_WHY_COUNT };
static const char *const k_cs_why[CS_WHY_COUNT - OP_COUNT] = {
    [CS_WHY_BIND - OP_COUNT] = "a bind of other targets",
    [CS_WHY_CLEAR - OP_COUNT] = "a clear that differs",
    [CS_WHY_SUBMIT - OP_COUNT] = "a submit's start or end",
    [CS_WHY_NOBIND - OP_COUNT] = "a clear whose submit set neither targets nor scissor 0",
};
static uint32_t g_cs_disarm[CS_WHY_COUNT];
static uint64_t g_cs_skipped;

/* async_submit: from here on queue work goes through the post thread. */
void o2n_nvn_set_async_submit(bool async)
{
    __atomic_store_n(&g_nvn_post.on, async, __ATOMIC_RELEASE);
}

void o2n_nvn_set_clear_skip(uint32_t mode)
{
    o2n_cs_reset(&g_cs);
    g_clear_skip = mode != O2N_CLEAR_SKIP_OFF;
    g_clear_skip_mode = mode;
}

/* Nothing more is armed; a clear that was counts for why. */
static void cs_disarm(uint32_t why)
{
    g_cs_disarm[why] += g_cs.armed;
    o2n_cs_reset(&g_cs);
}

/* The records an armed clear survives. They write no memory and set nothing
   a clear looks at: it ignores blending, the depth and stencil tests, the
   polygon state and the viewport, and scissor 0 is compared when the next
   clear comes. Target binds and clears are here because their own replay
   judges them. Not here, among others: rasterizer discard, multisample and
   the small dynamic state. */
static const bool k_cs_keeps[OP_COUNT] = {
    [OP_RENDER_TARGETS] = true, [OP_CLEAR_COLOR] = true,   [OP_CLEAR_DS] = true,
    [OP_VIEWPORTS] = true,      [OP_DEPTH_RANGES] = true,  [OP_SCISSORS] = true,
    [OP_BLEND] = true,          [OP_DEPTH_STENCIL] = true, [OP_DEPTH_BOUNDS] = true,
    [OP_POLYGON] = true,        [OP_POLY_OFFSET] = true,   [OP_PRIM_RESTART] = true,
    [OP_PATCH_SIZE] = true,     [OP_BARRIER] = true,
};

static bool cs_keeps(uint32_t op)
{
    if (op == OP_COLOR || op == OP_CHMASK) {
        /* The logic op and the channel mask matter to colour clears only.
           The values start with their kind; 2 is OP_CLEAR_DS's. */
        uint32_t kind;
        if (!g_cs.armed || g_cs.values_size < sizeof(kind)) {
            return false;
        }
        memcpy(&kind, g_cs.values, sizeof(kind));
        return kind == 2;
    }
    return op < OP_COUNT && k_cs_keeps[op];
}

/* A submit starts or ends. */
static void cs_submit_edge(void)
{
    cs_disarm(CS_WHY_SUBMIT);
    g_cs_bound = g_cs_scissor = false;
}

/* A target with nothing but what it is: o2n_cs_* compares bytes. */
static inline RecTarget cs_target(const RecTarget *t)
{
    _Static_assert(sizeof(RecTarget) == 8 + sizeof(NvnView) && sizeof(NvnView) == 16,
                   "no padding, which would hold chance bytes");
    return (RecTarget){.tex = t->tex, .view = t->view};
}

/* The targets of r that are in use; all else in *t is 0. */
static void cs_targets(const RecRenderTargets *r, RecRenderTargets *t)
{
    const uint32_t n = r->ncolor < 8 ? r->ncolor : 8;
    t->ncolor = n;
    t->reserved = 0;
    t->depth = cs_target(&r->depth);
    for (uint32_t i = 0; i < 8; i++) {
        t->color[i] = i < n ? cs_target(&r->color[i]) : (RecTarget){0};
    }
}

/* Whether a clear of the bound targets can be left out as a repeat. values:
   its n words, the kind first. If not, it is the armed one from now on. */
static bool cs_repeat(const NvnReplayState *rs, const uint32_t *values, uint32_t n)
{
    if (!g_clear_skip) {
        return false;
    }
    if (!(g_cs_bound && g_cs_scissor && rs->rt.set && rs->view.scissor0_set)) {
        cs_disarm(CS_WHY_NOBIND);
        return false;
    }
    RecRenderTargets targets;
    cs_targets(&rs->rt.last, &targets);
    const bool had_one = g_cs.armed;
    const DkScissor *sc = &rs->view.scissor0;
    const bool same = o2n_cs_clear(&g_cs, &targets, sizeof(targets), values, n * sizeof(*values),
                                   true, sc->x, sc->y, sc->width, sc->height);
    if (same) {
        g_cs_skipped++;
    } else {
        g_cs_disarm[CS_WHY_CLEAR] += had_one;
    }
    return same;
}
