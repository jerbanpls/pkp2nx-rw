/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- copies ---------------------------------------------------------------------------------------------- */

/* game_buf_addr for n bytes that the GPU will write: they may be where data
   lies that the CPU tiled, or that is watched. */
static uint64_t written_addr(uint64_t a, uint64_t n, const char *what, bool *noted)
{
    const uint64_t gpu = game_buf_addr(a, n, what, noted);
    watch_copied(gpu, n);
    tiled_copied(gpu, n);
    return gpu;
}

static void nvnCommandBufferCopyBufferToBuffer(O2nNvnCmd *c, uint64_t src, uint64_t dst, size_t n,
                                               int flags)
{
    const uint64_t from = BUF_ADDR(src, n, "CopyBufferToBuffer source");
    const uint64_t to = NOTED(written_addr, dst, n, "CopyBufferToBuffer destination");
    RECORD(c, OP_COPY_BUF, RecCopyBuf, .src = from, .dst = to, .size = n,
           .flags = (uint32_t)flags);
}

static void nvnCommandBufferClearBuffer(O2nNvnCmd *c, uint64_t dst, size_t n, uint32_t value)
{
    const uint64_t to = NOTED(written_addr, dst, n, "ClearBuffer destination");
    RECORD(c, OP_CLEAR_BUF, RecClearBuf, .dst = to, .size = n, .value = value);
}

/* The bytes of a buffer that a copy to or from region r of t covers, with the
   copy strides or packed; 0 if they cannot be told. */
static uint64_t region_bytes(const O2nNvnCmd *c, const NvnTex *t, const NvnCopyRegion *r)
{
    uint32_t bw = 0, bh = 0, block = 0;
    const O2nNvnFormat *f = t && t->magic == NVN_TEX_MAGIC ? o2n_nvn_format(t->format) : NULL;
    if (f) {
        block = o2n_dk_format_block(f->image, &bw, &bh);
    }
    return r ? o2n_copy_extent(r->width, r->height, r->depth, bw, bh, block, c->copy_row,
                               c->copy_image)
             : 0;
}

static void nvnCommandBufferCopyBufferToTexture(O2nNvnCmd *c, uint64_t src, const NvnTex *t,
                                                const NvnView *v, const NvnCopyRegion *region,
                                                int flags)
{
    const uint64_t from =
        BUF_ADDR(src, region_bytes(c, t, region), "CopyBufferToTexture source");
    tex_gpu_written(t, "a GPU buffer-to-texture copy");
    RECORD(c, OP_COPY_B2T, RecCopyB2T, .src = from, .row = c->copy_row, .image = c->copy_image,
           .dst = target(t, v), .r = *region, .flags = (uint32_t)flags);
}

static void nvnCommandBufferCopyTextureToBuffer(O2nNvnCmd *c, const NvnTex *t, const NvnView *v,
                                                const NvnCopyRegion *region, uint64_t dst,
                                                int flags)
{
    const uint64_t n = region_bytes(c, t, region); /* 0: not known, so nothing to look for */
    const uint64_t to =
        NOTED((n ? written_addr : game_buf_addr), dst, n, "CopyTextureToBuffer destination");
    RECORD(c, OP_COPY_T2B, RecCopyT2B, .src = target(t, v), .r = *region,
           .flags = (uint32_t)flags, .dst = to, .row = c->copy_row, .image = c->copy_image);
}

/* One side of a copy between textures: is it one whole level, *level? */
static bool whole_level(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                        uint32_t *level)
{
    *level = v->set & NVN_VIEW_LEVELS ? v->base_level : 0;
    return !(v->set & NVN_VIEW_FORMAT) && t->width > 0 && t->height > 0 && !r->x && !r->y &&
           (uint32_t)r->width == o2n_ls_side((uint32_t)t->width, *level) &&
           (uint32_t)r->height == o2n_ls_side((uint32_t)t->height, *level);
}

/* Of two textures with the same compressed blocks, one is some levels larger
   than the other (texture_size), and the game copies a whole level to the
   level of the same number: it has to go to the level of the same size
   (o2n/levelshift.h). The answer: O2N_LS_ASIS, the copy is right as it is;
   O2N_LS_DROP, there is no such level; else it goes *up levels on from
   *level. */
static int copy_shift(const NvnTex *s, const NvnTex *d, const RecCopyT2T *copy, uint32_t *level,
                      uint32_t *up)
{
    const uint32_t block = format_block(s->format);
    uint32_t dst_level;
    if (!copy->src.tex || !copy->dst.tex || copy->sr.depth != copy->dr.depth || block == 0x11 ||
        block != format_block(d->format) || !whole_level(s, &copy->src.view, &copy->sr, level) ||
        !whole_level(d, &copy->dst.view, &copy->dr, &dst_level) || *level != dst_level) {
        return O2N_LS_ASIS;
    }
    return o2n_level_shift((uint32_t)s->width, (uint32_t)s->height, at_least_one(s->levels),
                           (uint32_t)d->width, (uint32_t)d->height, at_least_one(d->levels),
                           *level, up);
}

/* Records a copy between textures; d is the one it writes. */
static void put_t2t(O2nNvnCmd *c, const NvnTex *d, const RecCopyT2T *copy)
{
    tex_gpu_written(d, "a GPU texture-to-texture copy");
    RecCopyT2T *r = o2n_nvn_cmd_put(c, OP_COPY_T2T, sizeof(*r));
    if (r) {
        *r = *copy;
    }
}

static void nvnCommandBufferCopyTextureToTexture(O2nNvnCmd *c, const NvnTex *s, const NvnView *sv,
                                                 const NvnCopyRegion *sr, const NvnTex *d,
                                                 const NvnView *dv, const NvnCopyRegion *dr,
                                                 int flags)
{
    RecCopyT2T copy = {.src = target(s, sv), .dst = target(d, dv), .sr = *sr, .dr = *dr,
                       .flags = (uint32_t)flags, .mark = REC_T2T_COPY};
    uint32_t level = 0, up = 0;
    const int shift = copy_shift(s, d, &copy, &level, &up);
    if (shift == O2N_LS_DROP) {
        return;
    }
    if (shift != O2N_LS_ASIS) {
        copy.dst.view.set |= NVN_VIEW_LEVELS;
        copy.dst.view.base_level = (uint8_t)(level + up);
        copy.dst.view.nlevels = 1;
        copy.dr.width = sr->width;
        copy.dr.height = sr->height;
        tex_skip(d, up);
    }
    put_t2t(c, d, &copy);
}

/* The Tiled ones too: on the console they do the same within its tiled
   cache; here it is done after the pass. */
static void nvnCommandBufferDownsampleTextureView(O2nNvnCmd *c, const NvnTex *s, const NvnView *sv,
                                                  const NvnTex *d, const NvnView *dv)
{
    tex_gpu_written(d, "a multisample resolve");
    RECORD(c, OP_RESOLVE, RecResolve, target(s, sv), target(d, dv));
}
CMD(Downsample, (const NvnTex *s, const NvnTex *d),
    nvnCommandBufferDownsampleTextureView(c, s, NULL, d, NULL))

/* Writes into a uniform buffer in order with the draws, in several records if
   it is much: deko3d takes at most 0x7FFC bytes at once. */
/* New data for a uniform buffer, in order with the draws: it goes into the
   recording. */
static void nvnCommandBufferUpdateUniformBuffer(O2nNvnCmd *c, uint64_t ubo, size_t ubo_size,
                                                int64_t off, size_t n, const void *data)
{
    enum { UBO_MAX = 0x10000, PIECE = 0x7000 }; /* deko3d takes 0x7FFC bytes at once */
    const bool inside = off >= 0 && ubo_size <= UBO_MAX && (uint64_t)off <= ubo_size &&
                        n <= ubo_size - (uint64_t)off;
    if (!data || !inside) {
        ONCE("NVN: a uniform buffer of 0x%lx bytes gets an update of 0x%lx bytes at 0x%lx, which "
             "does not lie in it; left out",
             (unsigned long)ubo_size, (unsigned long)n, (unsigned long)off);
        return;
    }
    const uint8_t *src = data;
    RecUpdateUbo part = {.ubo = BUF_ADDR(ubo, ubo_size, "UpdateUniformBuffer's buffer"),
                         .ubo_size = (uint32_t)ubo_size,
                         .off = (uint32_t)off};
    for (const uint8_t *const end = src + n; src < end; src += part.size, part.off += part.size) {
        const size_t left = (size_t)(end - src);
        part.size = left < PIECE ? (uint32_t)left : PIECE;
        RecUpdateUbo *const r = o2n_nvn_cmd_put(c, OP_UPDATE_UBO, sizeof(*r) + part.size);
        if (!r) {
            return;
        }
        *r = part;
        o2n_memcpy(r->data, src, part.size);
    }
}

/* --- barriers, syncs, counters and events ---------------------------------------------------------------- */

CMD(Barrier, (int bits), put1(c, OP_BARRIER, (uint32_t)bits))

/* The condition and flags do not matter here. */
static void nvnCommandBufferFenceSync(O2nNvnCmd *c, NvnSync *s)
{
    const uint32_t slot = sync_slot(s);
    if (put1(c, OP_FENCE, slot) && slot) {
        /* From now on a wait for it has to wait for queued work, as the
           submit of this may be queued (NvnSyncHost). */
        __atomic_store_n(&g_nvn.syncs[slot - 1].cmd_fenced, 1u, __ATOMIC_RELEASE);
        sync_fenced(slot);
    }
}

static void nvnCommandBufferWaitSync(O2nNvnCmd *c, const NvnSync *s)
{
    const uint32_t slot = sync_slot(s);
    if (slot) {
        /* State 3: of a window texture that a queued present will free
           (gpu_present_wait = game). The replay cannot run a present in the
           middle of a submit, so the wait is here. */
        NvnSyncHost *h = &g_nvn.syncs[slot - 1];
        if (__atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 3) {
            (void)present_sync_wait(h, UINT64_MAX);
        }
    }
    put1(c, OP_WAIT, slot);
}

/* slot 1 instead of 0: reset the counter. */
static void nvnCommandBufferReportCounter(O2nNvnCmd *c, int type, uint64_t a)
{
    RECORD(c, OP_COUNTER, RecBuffer, .stage = (uint32_t)type,
           .addr = BUF_ADDR(a, 16, "ReportCounter destination"));
}
CMD(ResetCounter, (int type), RECORD(c, OP_COUNTER, RecBuffer, .stage = (uint32_t)type, .slot = 1))

static void nvnCommandBufferReportValue(O2nNvnCmd *c, uint32_t value, uint64_t a)
{
    RECORD(c, OP_REPORT_VALUE, RecBuffer, .slot = value,
           .addr = BUF_ADDR(a, 4, "ReportValue destination"), .size = 4);
}

/* Records what the GPU does with an event, a word in a pool; r has all but its
   address. Nothing if the event has none. */
static void put_event(O2nNvnCmd *c, const NvnEvent *e, RecEvent r)
{
    if (!e || e->magic != NVN_EVENT_MAGIC) {
        ONCE("NVN: the GPU is to signal or wait for an event that was never initialized; left "
             "out");
        return;
    }
    r.gpu = pool_addr(e->pool, e->off, sizeof(uint32_t), NVN_RANGE_DATA);
    if (!r.gpu) {
        ONCE("NVN: the GPU does not see the memory of an event: nothing signals it and nothing "
             "waits for it");
        return;
    }
    RECORD(c, OP_EVENT, RecEvent, r.gpu, r.wait, r.mode, r.loc, r.value);
}

static void nvnCommandBufferSignalEvent(O2nNvnCmd *c, const NvnEvent *e, int mode, int where,
                                        int flags, uint32_t value)
{
    put_event(c, e, (RecEvent){.mode = (uint32_t)mode, .loc = (uint32_t)where, .value = value});
}

/* With the game's mode: 0 is this very value and not "this or later", as on
   the Switch 2 (GPFIFO acquire 0x1001). A game may set its events to
   0xFFFFFFFF each frame before it counts 0, 1, 2 from one queue to another:
   the last frame's values must not do. */
static void nvnCommandBufferWaitEvent(O2nNvnCmd *c, const NvnEvent *e, int mode, uint32_t value)
{
    put_event(c, e, (RecEvent){.wait = 1, .mode = (uint32_t)mode, .value = value});
}

/* --- device, queue and pool: the rest ---------------------------------------------------------- */

/* The sampler's half of nvnDeviceGetTextureHandle: the game puts the texture's
   to it, which is the number itself (nvnDeviceGetImageHandle). */
static uint64_t nvnDeviceGetSeparateSamplerHandle(const NvnDev *d, int id)
{
    enum { TEXTURE_BITS = 20 };
    const uint64_t sampler = (uint32_t)id;
    return sampler << TEXTURE_BITS;
}

/* The CPU cannot read the GPU's timer here, so this is its own clock, which
   may have another start. */
static uint64_t nvnDeviceGetCurrentTimestampInNanoseconds(const NvnDev *d)
{
    const uint64_t now = armGetSystemTick();
    return armTicksToNs(now);
}

/* NVNcounterData, what the GPU writes for a ReportCounter. */
typedef struct {
    uint64_t counter, timestamp;
} NvnCounterData;

/* The timestamp is in ns already, unless gpu_timestamps = raw: then it counts
   at 614.4 MHz, 384 times in 625 ns. */
static uint64_t nvnDeviceGetTimestampInNanoseconds(const NvnDev *d, const NvnCounterData *report)
{
    enum { COUNTS = 384, NS = 625 };
    uint64_t t = report ? report->timestamp : 0;
    if (t && o2n_nvn_ts_mode() == O2N_TS_RAW) {
        t = t / COUNTS * NS + t % COUNTS * NS / COUNTS; /* in two parts: no overflow */
    }
    return t;
}

static void nvnDeviceInstallDebugCallback(NvnDev *d)
{
    NOTE_ONCE("NVN: the game gave a callback for debug messages; the runtime has none to send");
}

static void nvnDeviceWalkDebugDatabase(const NvnDev *d)
{
    NOTE_ONCE("NVN: WalkDebugDatabase: the runtime keeps no such database, so the game's callback "
              "gets nothing");
}

static int nvnDeviceGenerateDebugDomainId(const NvnDev *d, const char *name)
{
    static int ids;
    return COUNT(ids, 1);
}

static bool nvnDeviceIsExternalDebuggerAttached(const NvnDev *d)
{
    return false;
}

/* All of nvnDeviceRegisterFastClear*. */
static bool fast_clear_none(NvnDev *d)
{
    NOTE_ONCE("NVN: RegisterFastClear* does nothing here; clears work with every value anyway");
    return false;
}

/* NVNqueueGetErrorResult: 0 none, 1 an unknown GPU error. info is left as it
   is, as its layout is not known. */
static int nvnQueueGetError(const NvnQueue *q, void *info)
{
    const uint32_t slot = queue_slot(q);
    return slot && __atomic_load_n(&g_nvn.queues[slot - 1].in_error, __ATOMIC_ACQUIRE);
}

/* nvnQueueGetTotal{Command,Compute,Control}MemoryUsed. */
static size_t queue_memory_used(NvnQueue *q)
{
    NOTE_ONCE("NVN: the game asks how much memory a queue uses: it gets 0, as the runtime's "
              "command rings are not the game's");
    return 0;
}

/* One call to the service thread: n requests, of which the first is number
   `first` of the game's. */
enum { MAP_BATCH = 16 };
static bool map_batch(const NvnPool *p, const NvnMapRequest *req, uint32_t n, int first)
{
    NvnVmapReq batch[MAP_BATCH];
    for (uint32_t i = 0; i < n; i++) {
        const NvnPool *const phys = req[i].phys; /* NULL: unmap */
        if (phys && !pool_host(phys)) {
            ONCE("NVN: MapVirtual: there is no memory pool in request %d, so it fails",
                 first + (int)i);
            return false;
        }
        batch[i] = (NvnVmapReq){.pslot = phys ? phys->slot : 0,
                                .storage_class = req[i].storage_class,
                                .poff = req[i].poff,
                                .voff = req[i].voff,
                                .size = req[i].size};
    }
    NvnCall c = {.op = NC_VMAP, .a = {p->slot, n}, .p = {batch}};
    return rpc(&c) == 0;
}

/* Maps parts of memory pools into a virtual one. The service thread does it
   (nvn_vpool.c), some requests at a time; at the first that fails this stops,
   and those before it stay mapped. */
static bool nvnMemoryPoolMapVirtual(NvnPool *p, int n, const NvnMapRequest *req)
{
    FIRST_CALL();
    const bool mappable = pool_host(p) && (p->flags & NVN_POOL_VIRTUAL);
    if (!mappable || n < 0 || (n && !req)) {
        ONCE("NVN: MapVirtual with %d requests on pool %u (flags 0x%x): it needs a virtual memory "
             "pool and a list; nothing is mapped",
             n, p ? p->slot : 0, p ? p->flags : 0);
        return false;
    }
    for (uint32_t at = 0, all = (uint32_t)n; at < all; at += MAP_BATCH) {
        const uint32_t left = all - at;
        if (!map_batch(p, &req[at], left < MAP_BATCH ? left : MAP_BATCH, (int)at)) {
            return false;
        }
    }
    return true;
}

/* --- events: a word in a pool that the CPU and the GPU signal and read --------------------------- */

/* The word stays the game's own: no value is written, and nvnEventFinalize
   (unmark) leaves it as it is, too. */
static bool nvnEventInitialize(NvnEvent *e, const NvnEventBuilder *from)
{
    FIRST_CALL();
    const NvnPool *const p = from ? from->pool : NULL;
    if (!p || p->magic != NVN_POOL_MAGIC || !p->mem || from->off < 0 ||
        (uint64_t)from->off + sizeof(uint32_t) > p->size) {
        ONCE("NVN: an event needs a word in an initialized pool and got none; it does nothing");
        *e = (NvnEvent){0};
        return false;
    }
    *e = (NvnEvent){.magic = NVN_EVENT_MAGIC, .pool = p, .off = from->off};
    return true;
}

/* The CPU's side of an event: its word, NULL if there is none. */
static uint32_t *event_word(const NvnEvent *e)
{
    return e && e->magic == NVN_EVENT_MAGIC ? (uint32_t *)(void *)(e->pool->mem + e->off) : NULL;
}

/* What the CPU has cached of the word goes to memory, and is read there anew. */
static void event_flush(const NvnEvent *e)
{
    cache_flush(e->pool, e->off, sizeof(uint32_t));
}

static uint32_t nvnEventGetValue(const NvnEvent *e)
{
    const uint32_t *const word = event_word(e);
    uint32_t value = 0;
    if (word) {
        event_flush(e); /* the GPU may have written since */
        value = __atomic_load_n(word, __ATOMIC_ACQUIRE);
    }
    return value;
}

/* What the CPU wrote before has to be seen before the new value. */
static void nvnEventSignal(const NvnEvent *e, int mode, uint32_t value)
{
    enum { WRITE, ADD }; /* NVNeventSignalMode */
    uint32_t *const word = event_word(e);
    if (word) {
        if (mode == ADD) {
            __atomic_fetch_add(word, value, __ATOMIC_RELEASE);
        } else {
            __atomic_store_n(word, value, __ATOMIC_RELEASE);
        }
        event_flush(e); /* for the GPU */
    }
}
