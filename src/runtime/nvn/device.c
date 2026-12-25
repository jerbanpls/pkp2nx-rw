/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- small builders ---------------------------------------------------------------- */

/* A function of the game's API that only stores one value in an object. The
   conversion to the field's type is part of it (int to unsigned, size_t to
   32 bits). */
#define SETTER(name, Object, Arg, field)                                                           \
    static void name(Object *o, Arg v)                                                             \
    {                                                                                              \
        o->field = v;                                                                              \
    }
/* One that only reads a value. */
#define GETTER(name, Object, Ret, value)                                                           \
    static Ret name(const Object *o)                                                               \
    {                                                                                              \
        return value;                                                                              \
    }
/* Zeroes a builder but for its device: games set that before the defaults. */
#define BUILDER_RESET(b)                                                                           \
    do {                                                                                           \
        void *dev_ = (b)->dev;                                                                     \
        o2n_memset((b), 0, sizeof(*(b)));                                                          \
        (b)->dev = dev_;                                                                           \
    } while (0)

/* --- device -------------------------------------------------------------------------- */

static void nvnDeviceBuilderSetDefaults(NvnDevBuilder *b)
{
    FIRST("nvnDeviceBuilderSetDefaults");
    b->flags = 0;
}
SETTER(nvnDeviceBuilderSetFlags, NvnDevBuilder, int, flags)

static bool nvnDeviceInitialize(NvnDev *dev, const NvnDevBuilder *b)
{
    FIRST("nvnDeviceInitialize");
    /* The recorder (o2n/nvn_cmd.h) times the game's memory callbacks. */
    g_o2n_nvn_cb_clock = armGetSystemTick;
    *dev = (NvnDev){.flags = b->flags, .magic = NVN_DEV_MAGIC};
    g_nvn.depth = dev->depth = NVN_DEPTH_NEAR_IS_MINUS_W;
    g_nvn.origin = dev->origin = NVN_ORIGIN_LOWER_LEFT;
    O2N_INFO("NVN: device flags 0x%x; deko3d's own device comes with the first call that needs "
             "it",
             b->flags);
    return true;
}

static void nvnDeviceFinalize(NvnDev *dev)
{
    FIRST("nvnDeviceFinalize");
    dev->magic = 0; /* the deko3d device stays for the next one */
}

static void nvnDeviceGetInteger(const NvnDev *dev, int what, int *out)
{
    (void)dev;
    int32_t v = 0;
    if (o2n_nvn_device_info((uint32_t)what, &v)) {
        O2N_DEBUG("NVN: nvnDeviceGetInteger 0x%x -> %d", what, v);
    } else {
        O2N_ERR("NVN: the game asks nvnDeviceGetInteger for item 0x%x, which the runtime does not "
                "know; it gets 0", what);
        v = 0;
    }
    if (out) {
        *out = v;
    }
}

/* deko3d takes the origin and depth modes when its device is made. Whether
   *mode, what it gets, may still become m. */
static bool device_mode(uint32_t *mode, uint32_t m)
{
    if (*mode != m && __atomic_load_n(&g_nvn.device_up, __ATOMIC_ACQUIRE)) {
        return false;
    }
    *mode = m;
    return true;
}

static void nvnDeviceSetWindowOriginMode(NvnDev *dev, int mode)
{
    FIRST("nvnDeviceSetWindowOriginMode");
    dev->origin = (uint32_t)mode;
    if (!device_mode(&g_nvn.origin, dev->origin)) {
        ONCE("NVN: the game sets window origin mode %d, but the deko3d device exists already; "
             "the mode it was made with stays",
             mode);
    }
}

static void nvnDeviceSetDepthMode(NvnDev *dev, int mode)
{
    FIRST("nvnDeviceSetDepthMode");
    dev->depth = (uint32_t)mode;
    if (!device_mode(&g_nvn.depth, dev->depth)) {
        ONCE("NVN: the game sets depth mode %d, but the deko3d device exists already; the mode it "
             "was made with stays",
             mode);
    }
}

/* The texture's id in bits 0 to 19, the sampler's above. */
static uint64_t nvnDeviceGetTextureHandle(const NvnDev *d, int tex, int samp)
{
    (void)d;
    return (uint32_t)tex | (uint64_t)(uint32_t)samp << 20;
}

static uint64_t nvnDeviceGetImageHandle(const NvnDev *d, int id)
{
    (void)d;
    return (uint32_t)id;
}

static void nvnDeviceFinalizeCommandHandle(NvnDev *d, uint64_t h)
{
    (void)d;
    (void)h;
    /* A submit has copied or replayed the list by the time it returns, so
       there is nothing a handle still holds. */
    NOTE_ONCE("NVN: FinalizeCommandHandle does nothing here, since no list is kept after its "
              "submit");
}

/* --- frame trace, as seen from here (see "frame trace" below) ------------------------- */

enum {
    FT_GATE,       /* a: 1 the frame is shown; b: the gate's frame number */
    FT_FENCE,      /* a: sync slot; b: 1 queued in a shown frame of the gate's thread */
    FT_WAIT,       /* a: sync slot; b: bit 0 gpu_sync_ahead may answer it, bit 1 the sync's
                      last fence came from a shown frame, bits 8..15 its fences queued and
                      not run, bits 16.. the timeout in ms */
    FT_WAITED,     /* a: NVN_SYNC_* result; b: microseconds waited */
    FT_QWAIT,      /* a: sync slot */
    FT_SUBMIT,     /* a: lists; b: NVN_SUBMIT_* flags */
    FT_ACQUIRE,    /* a: sync slot */
    FT_PRESENT,
    FT_FINISH,
    FT_STEPS,      /* a: the steps frame_steps gave; b: microseconds since the last such frame */
    /* From the service thread (NVN_FT_SV_*): */
    FT_SV_ACQUIRE, /* a: microseconds its image acquire waited; b: the image */
    FT_SV_REPLAY,  /* a: lists; b: microseconds the replay of a submit took */
    FT_SV_CPU,     /* the same replay: a: CPU time; b: ring waits */
    FT_SV_GPU,     /* a: hand-offs to the GPU; b: GPU blocks made (NVN_FT_NUS) */
    FT_SV_LOAD,    /* a: shader loads (NVN_FT_NUS); b: their shader pack reads */
    FT_SV_FRAME,   /* a frame's timestamps read: a: its GPU busy time; b: time since its present */
    FT_KINDS,
};
/* Too many to log one by one: only counted between the others. */
enum { FT_REC_BEGIN, FT_REC_END, FT_FLUSH, FT_COUNTED };
static void ft_ev(uint32_t kind, uint32_t a, uint32_t b);
static void ft_count(uint32_t kind);
static void ft_gate(bool show, bool steps);

static uint32_t pgate_frame(void);
static uint64_t pgate_submit_flags(void);

/* --- queues ---------------------------------------------------------------------------- */

static void nvnQueueBuilderSetDefaults(NvnQueueBuilder *b)
{
    FIRST("nvnQueueBuilderSetDefaults");
    BUILDER_RESET(b);
}
SETTER(nvnQueueBuilderSetDevice, NvnQueueBuilder, void *, dev)
SETTER(nvnQueueBuilderSetFlags, NvnQueueBuilder, int, flags)
SETTER(nvnQueueBuilderSetCommandMemorySize, NvnQueueBuilder, size_t, cmd_size)
SETTER(nvnQueueBuilderSetComputeMemorySize, NvnQueueBuilder, size_t, comp_size)
SETTER(nvnQueueBuilderSetControlMemorySize, NvnQueueBuilder, size_t, ctl_size)
SETTER(nvnQueueBuilderSetCommandFlushThreshold, NvnQueueBuilder, size_t, flush)
SETTER(nvnQueueBuilderSetPrimaryQueue, NvnQueueBuilder, void *, primary)

static bool nvnQueueInitialize(NvnQueue *q, const NvnQueueBuilder *b)
{
    FIRST("nvnQueueInitialize");
    *q = (NvnQueue){0};
    ensure_device();
    NvnQueueHost *hosts = g_nvn.queues;
    uint32_t slot = take_slot(&hosts->used, sizeof(*hosts), NVN_MAX_QUEUES);
    if (!slot) {
        O2N_ERR("NVN: the game makes more than %u queues", NVN_MAX_QUEUES);
        return false;
    }
    NvnCall up = {.op = NC_QUEUE_INIT, .a = {slot, b->flags}};
    if (rpc(&up) != 0) {
        hosts[slot - 1].used = 0; /* the service thread has logged why */
        return false;
    }
    O2N_INFO("NVN: queue %u up (flags 0x%x; memory for commands 0x%x, control 0x%x, compute "
             "0x%x)",
             slot, b->flags, b->cmd_size, b->ctl_size, b->comp_size);
    q->dev = b->dev;
    q->slot = slot;
    q->magic = NVN_QUEUE_MAGIC;
    return true;
}

/* The queue's slot, 0 if q is not a queue. */
static uint32_t queue_slot(const NvnQueue *q)
{
    return q && q->magic == NVN_QUEUE_MAGIC && q->slot <= NVN_MAX_QUEUES ? q->slot : 0;
}

static void nvnQueueFinalize(NvnQueue *q)
{
    FIRST("nvnQueueFinalize");
    uint32_t slot = queue_slot(q);
    if (slot) {
        NvnCall c = {.op = NC_QUEUE_FINI, .a = {slot}};
        rpc(&c);
        q->magic = 0;
    }
}

/* Queues c, or makes it at once if it cannot be queued. */
static void post_or_run(NvnCall *c, const uint64_t *h, uint32_t n, uint32_t kind)
{
    if (!post(c, h, n, kind)) {
        rpc(c);
    }
}

static bool g_defer_used; /* the game ever recorded a deferred bind or push */
static void defer_snapshot(uint64_t handle); /* state.c */

/* The first word of the list a handle leads to, if the runtime did not make
   that list; 0 if it did, or if there is nothing to read. */
static uint64_t foreign_word(uint64_t handle)
{
    if (!handle || (handle & 7)) {
        return 0;
    }
    const uint64_t word = *(const uint64_t *)(uintptr_t)handle;
    switch (word >> 62) {
    case O2N_NVN_CTL_PIECE:
    case O2N_NVN_CTL_LINK:
        return 0;
    default:
        return word;
    }
}

/* Names the caller of submits with handles that are not ours: the replay drops
   such a list as "list broken". */
static void submit_check(const NvnQueue *q, int n, const uint64_t *h, const void *caller)
{
    for (int i = 0; i < n; i++) {
        const uint64_t word = foreign_word(h[i]);
        if (word) {
            LOG_SOME(4, O2N_ERR,
                     "NVN: nvnQueueSubmitCommands(queue %u): handle %d of %d, 0x%lx, leads to word "
                     "0x%lx, and the runtime made no such list; caller 0x%lx",
                     q->slot, i, n, (unsigned long)h[i], (unsigned long)word,
                     (unsigned long)(uintptr_t)caller);
        }
    }
}

static void nvnQueueSubmitCommands(NvnQueue *q, int n, const uint64_t *h)
{
    FIRST("nvnQueueSubmitCommands");
    uint32_t slot = queue_slot(q);
    if (!slot || n <= 0 || !h) {
        return;
    }
    q->submits++;
    submit_check(q, n, h, __builtin_return_address(0));
    /* Commands recorded with a value to be read at the submit: read it now. */
    if (__atomic_load_n(&g_defer_used, __ATOMIC_RELAXED)) {
        for (const uint64_t *list = h; list < h + n; list++) {
            defer_snapshot(*list);
        }
    }
    uint64_t flags = pgate_submit_flags();
    ft_ev(FT_SUBMIT, (uint32_t)n, (uint32_t)flags);
    NvnCall c = {.op = NC_SUBMIT, .a = {slot, (uint64_t)n, flags}, .p = {h}};
    post_or_run(&c, h, (uint32_t)n, 0);
}

static void nvnQueueFlush(NvnQueue *q)
{
    (void)q; /* each submit reaches the GPU without it */
}

/* Returns when the GPU has run everything the queue got. */
static void nvnQueueFinish(NvnQueue *q)
{
    FIRST("nvnQueueFinish");
    enum { ASK_FENCE, ASK_WAIT, NOT_YET = 1 };
    const uint32_t slot = queue_slot(q);
    if (!slot) {
        return;
    }
    ft_ev(FT_FINISH, 0, 0);
    /* The first call queues a fence, the next ones wait for it a slice each,
       so other threads get the mailbox in between. */
    uint32_t answer, ask = ASK_FENCE;
    do {
        answer = rpc(&(NvnCall){.op = NC_QUEUE_FINISH, .a = {slot, ask}});
        ask = ASK_WAIT;
    } while (answer == NOT_YET);
}

/* The sync's slot, 0 if s is not a sync. */
static uint32_t sync_slot(const NvnSync *s)
{
    const bool good = s && s->magic == NVN_SYNC_MAGIC && s->slot <= NVN_MAX_SYNCS;
    return good ? s->slot : 0;
}

/* NvnSyncHost.state. The last one is for gpu_present_wait = game: the sync
   stands for a window texture, to be free once present present_at has run;
   then it is signalled. */
enum { SYNC_UNFENCED, SYNC_FENCED, SYNC_SIGNALLED, SYNC_PRESENT };

/* From SYNC_PRESENT to `to`, unless something else already changed it. */
static void sync_leave_present(NvnSyncHost *h, uint32_t to)
{
    uint32_t present = SYNC_PRESENT;
    __atomic_compare_exchange_n(&h->state, &present, to, false, __ATOMIC_ACQ_REL,
                                __ATOMIC_RELAXED);
}

/* The sync gets a fence, on a queue or in a command buffer: from now on a
   wait is for that, as on a sync never fenced before. */
static void sync_fenced(uint32_t slot)
{
    if (slot) {
        sync_leave_present(&g_nvn.syncs[slot - 1], SYNC_UNFENCED);
    }
}

/* Records the calling thread in *tls, and its id in *tid when it is another
   thread than last time. */
static void note_thread(uint64_t *tls, uint64_t *tid)
{
    uint64_t me = tls_self();
    if (__atomic_exchange_n(tls, me, __ATOMIC_RELAXED) != me) {
        uint64_t id = 0;
        svcGetThreadId(&id, CUR_THREAD_HANDLE);
        __atomic_store_n(tid, id, __ATOMIC_RELAXED);
    }
}

/* The class of a wait in NvnFeedStat's bins: up to 1, 3, 6, 10, 20 ms, more. */
static uint32_t wait_bin(uint64_t ticks)
{
    uint64_t ms = armTicksToNs(ticks) / 1000000u;
    return ms < 6 ? (ms >= 1) + (ms >= 3) : 3 + (ms >= 10) + (ms >= 20);
}

/* The followed sync is fenced (NvnFeedStat): by which thread, and how long
   after the last wait for it ended. */
static void feed_fenced(void)
{
    note_thread(&g_o2n_feed_tls, &g_nvn_feed.fence.tid);
    uint64_t since = __atomic_exchange_n(&g_followed.wait_ended, 0, __ATOMIC_ACQ_REL);
    if (since) {
        uint64_t gap = armGetSystemTick() - since;
        __atomic_add_fetch(&g_nvn_feed.fence.n, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_nvn_feed.fence.gap_ticks, gap, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_nvn_feed.fence.gap_bins[wait_bin(gap)], 1, __ATOMIC_RELAXED);
    }
}

static void nvnQueueFenceSync(NvnQueue *q, NvnSync *s, int cond, int flags)
{
    (void)cond;
    (void)flags;
    uint32_t queue = queue_slot(q), slot = sync_slot(s);
    if (!queue || !slot) {
        return;
    }
    sync_fenced(slot);
    if (slot == __atomic_load_n(&g_followed.slot, __ATOMIC_RELAXED)) {
        feed_fenced();
    }
    /* gpu_sync_ahead (nvn_dk.c sync_poll) asks whether a frame that the
       present gate shows queued the fence. */
    uint32_t shown = pgate_frame() == 1;
    __atomic_store_n(&g_nvn.syncs[slot - 1].ahead, shown, __ATOMIC_RELEASE);
    ft_ev(FT_FENCE, slot, shown);
    NvnCall c = {.op = NC_QUEUE_FENCE, .a = {queue, slot}};
    post_or_run(&c, NULL, 0, 1);
}

static bool nvnQueueWaitSync(NvnQueue *q, const NvnSync *s)
{
    uint32_t queue = queue_slot(q), slot = sync_slot(s);
    if (!queue || !slot) {
        return false;
    }
    ft_ev(FT_QWAIT, slot, 0);
    NvnCall c = {.op = NC_QUEUE_WAIT, .a = {queue, slot}};
    post_or_run(&c, NULL, 0, 2);
    return true;
}

/* --- syncs ------------------------------------------------------------------------------- */

/* A sync slot starts anew: nothing of the sync that had it before is left but
   the counts posted and done, which go on. The write to cmd_fenced comes
   last, for a wait that looks at it first (sync_wait_here). */
static void sync_reset(NvnSyncHost *h)
{
    h->state = SYNC_UNFENCED;
    h->present_at = 0;
    o2n_memset(&h->fence, 0, sizeof(h->fence));
    __atomic_store_n(&h->last.sem, NULL, __ATOMIC_RELAXED);
    __atomic_store_n(&h->before.sem, NULL, __ATOMIC_RELAXED);
    __atomic_store_n(&h->cmd_fenced, 0u, __ATOMIC_RELEASE);
}

static bool nvnSyncInitialize(NvnSync *s, void *d)
{
    (void)d;
    FIRST("nvnSyncInitialize");
    NvnSyncHost *hosts = g_nvn.syncs;
    const uint32_t slot = take_slot(&hosts->used, sizeof(*hosts), NVN_MAX_SYNCS);
    if (slot) {
        sync_reset(&hosts[slot - 1]);
        *s = (NvnSync){.magic = NVN_SYNC_MAGIC, .slot = slot};
    } else {
        ONCE("NVN: the game has made all %u syncs there can be", NVN_MAX_SYNCS);
    }
    return slot != 0;
}

static void clear_if(uint32_t *slot, uint32_t was)
{
    __atomic_compare_exchange_n(slot, &was, 0u, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

static void nvnSyncFinalize(NvnSync *s)
{
    const uint32_t slot = sync_slot(s);
    s->magic = 0;
    if (!slot) {
        return;
    }
    clear_if(&g_nvn_fa.slot, slot);
    clear_if(&g_followed.slot, slot);
    /* Queued fences and waits may name the slot: the service thread frees it
       after them, so no new sync gets it before. */
    if (!post(&(NvnCall){.op = NC_SYNC_FINI, .a = {slot}}, NULL, 0, 4)) {
        __atomic_store_n(&g_nvn.syncs[slot - 1].used, 0u, __ATOMIC_RELEASE);
    }
}

/* Sleeps until *word is no longer `seen`, at most `left` ns and 100 ms: the
   waker may miss a waiter that is on its way. */
static void wait_word(uint32_t *word, uint32_t seen, uint64_t left)
{
    svcWaitForAddress(word, ArbitrationType_WaitIfEqual, (s32)seen,
                      (s64)(left < 100000000ull ? left : 100000000ull));
}

/* One look at a sync in SYNC_PRESENT: the answer for the game, or one of
   these. *run: how many presents had run. */
enum {
    PRESENT_FENCED = -1, /* it got a fence meanwhile */
    PRESENT_TO_COME = -2
};
static int present_sync_look(NvnSyncHost *h, uint32_t at, bool slept, uint32_t *run)
{
    *run = __atomic_load_n(&g_nvn_post.presents_run, __ATOMIC_ACQUIRE);
    if ((int32_t)(*run - at) >= 0) {
        sync_leave_present(h, SYNC_SIGNALLED);
        return slept ? NVN_SYNC_CONDITION_SATISFIED : NVN_SYNC_ALREADY_SIGNALED;
    }
    if (__atomic_load_n(&h->state, __ATOMIC_ACQUIRE) != SYNC_PRESENT) {
        return PRESENT_FENCED;
    }
    return o2n_gfx_stuck() ? NVN_SYNC_FAILED : PRESENT_TO_COME;
}

/* A wait of the game with an end to it. */
typedef struct {
    uint64_t began, limit; /* ticks; ns */
} TimedWait;

static TimedWait wait_begin(uint64_t limit)
{
    return (TimedWait){.began = armGetSystemTick(), .limit = limit};
}

/* The ns it may still take, 0 if its time is up. */
static uint64_t wait_left(const TimedWait *w)
{
    const uint64_t spent = armTicksToNs(armGetSystemTick() - w->began);
    return spent < w->limit ? w->limit - spent : 0;
}

/* nvnSyncWait for a window texture (SYNC_PRESENT): until present present_at has
   run. Here in the game's thread, as the console's driver waits for the
   display, so that the mailbox is free for other threads. PRESENT_FENCED: the
   wait is for that fence now. */
static int present_sync_wait(NvnSyncHost *h, uint64_t timeout)
{
    const uint32_t at = __atomic_load_n(&h->present_at, __ATOMIC_RELAXED);
    const TimedWait w = wait_begin(timeout);
    uint32_t run;
    int result = present_sync_look(h, at, false, &run);
    if (result != PRESENT_TO_COME) {
        return result;
    }
    uint64_t left = wait_left(&w);
    if (!left) {
        return NVN_SYNC_TIMEOUT_EXPIRED;
    }
    do {
        o2n_gfx_kick();
        wait_word(&g_nvn_post.presents_run, run, left);
        result = present_sync_look(h, at, true, &run);
        if (result == PRESENT_TO_COME && !(left = wait_left(&w))) {
            result = NVN_SYNC_TIMEOUT_EXPIRED;
        }
    } while (result == PRESENT_TO_COME);
    const uint64_t took = armGetSystemTick() - w.began;
    __atomic_fetch_add(&g_nvn_waited.ticks[0], took, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_nvn_waited.window_ticks, took, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_nvn_waited.windows, 1, __ATOMIC_RELAXED);
    return result;
}

/* A GPU semaphore and the value it has once a fence has passed. */
typedef struct {
    volatile uint32_t *word;
    uint32_t value;
} GpuFence;

static bool gpu_passed(GpuFence f)
{
    return (int32_t)(*f.word - f.value) >= 0;
}

/* What the service thread published about a sync's last two fences. It
   writes under the sequence count point_seq (odd meanwhile). */
typedef struct {
    GpuFence last, prev;
    /* prev is older work on the same queue, and the queue has no newer fence
       of another sync than last. */
    bool in_row;
} SyncFences;

static GpuFence fence_seen(volatile uint32_t *const *word, const uint32_t *value)
{
    GpuFence f;
    f.word = __atomic_load_n(word, __ATOMIC_RELAXED);
    f.value = __atomic_load_n(value, __ATOMIC_RELAXED);
    return f;
}

/* One try at reading them. False if the service thread wrote meanwhile; then
   *f may be a mix of two states. */
static bool sync_fences_try(const NvnSyncHost *h, SyncFences *f)
{
    const uint32_t before = __atomic_load_n(&h->point_seq, __ATOMIC_ACQUIRE);
    if (before & 1u) {
        return false;
    }
    f->last = fence_seen(&h->last.sem, &h->last.value);
    f->prev = fence_seen(&h->before.sem, &h->before.value);
    const uint32_t number = __atomic_load_n(&h->last_number, __ATOMIC_RELAXED);
    const uint32_t last_on = __atomic_load_n(&h->last.queue, __ATOMIC_RELAXED);
    const uint32_t prev_on = __atomic_load_n(&h->before.queue, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_ACQUIRE); /* the values above, then the count again */
    if (__atomic_load_n(&h->point_seq, __ATOMIC_RELAXED) != before) {
        return false;
    }
    f->in_row = last_on < NVN_MAX_QUEUES && prev_on == last_on &&
                number == __atomic_load_n(&g_nvn.fences_published[last_on], __ATOMIC_ACQUIRE);
    return true;
}

/* False if they kept changing; then nothing is known. */
static bool sync_fences(const NvnSyncHost *h, SyncFences *f)
{
    uint32_t tries = 8;
    while (!sync_fences_try(h, f)) {
        if (--tries == 0) {
            return false;
        }
    }
    return true;
}

/* How a thread waits for the GPU, in ns: it spins at first, as most waits are
   short, and then looks from time to time. Seldom looks cost frame time at the
   frame's end, more spinning costs a core. */
enum { SYNC_SPIN_NS = 20000, SYNC_LOOK_NS = 100000 };

/* The game has the GPU's answer: the service thread first converts the
   timestamps it may read now, as it does for NC_SYNC_POLL
   (o2n_nvn_ts_serve). */
static void timestamps_wait(void)
{
    if (o2n_nvn_ts_mode() != O2N_TS_NS) {
        return;
    }
    uint32_t want = __atomic_add_fetch(&g_nvn_ts.want, 1u, __ATOMIC_ACQ_REL);
    o2n_gfx_kick();
    uint32_t done = __atomic_load_n(&g_nvn_ts.done, __ATOMIC_ACQUIRE);
    while ((int32_t)(done - want) < 0 && !o2n_gfx_stuck()) {
        wait_word(&g_nvn_ts.done, done, UINT64_MAX);
        done = __atomic_load_n(&g_nvn_ts.done, __ATOMIC_ACQUIRE);
    }
}

/* gpu_frame_ahead answered the wait on sync slot before its fence f passed.
   Service calls that could touch that work wait for f first (nvn_dk.c
   frame_ahead_settle). The game reads that frame's timestamps a frame
   later. */
static void frame_ahead_answered(uint32_t slot, GpuFence f)
{
    uint32_t seq = __atomic_load_n(&g_nvn_fa.seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa.seq, seq + 1u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_fa.sem, f.word, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa.value, f.value, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_fa.seq, seq + 2u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_fa.pending, slot, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_nvn_fa.answers, 1, __ATOMIC_RELAXED);
    o2n_gfx_kick();
}

/* What the game's own thread sees of a sync it waits for. */
typedef enum {
    FENCE_ELSEWHERE, /* a fence in a command buffer, none yet, a window texture */
    FENCE_QUEUED,    /* the service thread has yet to run it */
    FENCE_WITH_GPU,
    FENCE_PASSED,
    FENCE_NEXT /* with the GPU, and gpu_frame_ahead need not wait for it */
} FenceSeen;

/* One such wait. */
typedef struct {
    NvnSyncHost *h;
    /* gpu_frame_ahead: this is the frame sync's wait on the thread that takes
       the window textures. It ends once the fence is with the GPU and the one
       before it (the last frame's) has passed: the game then builds its next
       frame while the GPU draws this one, but is never more than one ahead. */
    bool may_lead;
    bool counted;  /* for the log: why it could not end sooner */
    uint32_t done; /* how many of the sync's queued fences had run */
    SyncFences f;
    int32_t boost; /* what o2n_gfx_unboost takes back, -1: nothing */
} FenceWait;

static FenceSeen fence_look(FenceWait *w)
{
    if (__atomic_load_n(&w->h->cmd_fenced, __ATOMIC_ACQUIRE)) {
        return FENCE_ELSEWHERE;
    }
    w->done = __atomic_load_n(&w->h->done, __ATOMIC_ACQUIRE);
    if ((int32_t)(__atomic_load_n(&w->h->posted, __ATOMIC_ACQUIRE) - w->done) > 0) {
        return FENCE_QUEUED;
    }
    if (__atomic_load_n(&w->h->state, __ATOMIC_ACQUIRE) != SYNC_FENCED || !sync_fences(w->h, &w->f) ||
        !w->f.last.word) {
        return FENCE_ELSEWHERE;
    }
    if (gpu_passed(w->f.last)) {
        return FENCE_PASSED;
    }
    if (!w->may_lead || !w->f.prev.word) {
        return FENCE_WITH_GPU;
    }
    if (w->f.in_row && gpu_passed(w->f.prev)) {
        return FENCE_NEXT;
    }
    if (!w->counted) {
        w->counted = true;
        __atomic_add_fetch(w->f.in_row ? &g_nvn_fa.prev_waits : &g_nvn_fa.later, 1,
                           __ATOMIC_RELAXED);
    }
    return FENCE_WITH_GPU;
}

/* The thread sleeps for a part of the `left` ns, after a look that saw the
   fence queued or with the GPU. From the first sleep of a wait on it runs one
   priority step up. */
static void fence_sleep(FenceWait *w, FenceSeen seen, uint64_t left)
{
    if (w->boost < 0) {
        w->boost = o2n_gfx_boost();
    }
    if (seen == FENCE_QUEUED) {
        o2n_gfx_kick();
        wait_word(&w->h->done, w->done, left);
    } else {
        svcSleepThread((s64)(left < SYNC_LOOK_NS ? left : SYNC_LOOK_NS));
    }
}

/* nvnSyncWait for a fence queued on a queue, in the game's own thread, as in
   the console's driver: a wait in the service thread would keep the mailbox,
   and with it the replay and every other thread's calls. First the fence has
   to be run by the service thread, which wakes us then; after that its
   GPU semaphore is looked at, one priority step up (o2n_gfx_boost).
   *waited: this thread had to wait. -1: not a sync for this, ask the service
   thread. */
static int sync_wait_here(uint32_t slot, uint64_t timeout, bool *waited)
{
    FenceWait w = {.h = &g_nvn.syncs[slot - 1], .boost = -1};
    w.may_lead = __atomic_load_n(&g_nvn_fa.on, __ATOMIC_RELAXED) &&
                 slot == __atomic_load_n(&g_nvn_fa.slot, __ATOMIC_RELAXED) &&
                 tls_self() == __atomic_load_n(&g_nvn_feed.window.tls, __ATOMIC_RELAXED);
    const TimedWait t = wait_begin(timeout);
    int result = -1;
    FenceSeen seen;
    while ((seen = fence_look(&w)) == FENCE_QUEUED || seen == FENCE_WITH_GPU) {
        const bool stuck = o2n_gfx_stuck();
        const uint64_t left = stuck ? 0 : wait_left(&t);
        if (!left) {
            result = stuck ? NVN_SYNC_FAILED : NVN_SYNC_TIMEOUT_EXPIRED;
            break;
        }
        *waited = true;
        if (seen == FENCE_WITH_GPU && timeout - left < SYNC_SPIN_NS) {
            __asm__ volatile("yield");
        } else {
            fence_sleep(&w, seen, left);
        }
    }
    o2n_gfx_unboost(w.boost);
    if (*waited) {
        __atomic_fetch_add(&g_nvn_waited.ticks[0], armGetSystemTick() - t.began, __ATOMIC_RELAXED);
    }
    if (seen == FENCE_PASSED) {
        timestamps_wait();
    } else if (seen == FENCE_NEXT) {
        frame_ahead_answered(slot, w.f.last);
    } else {
        return result;
    }
    return *waited ? NVN_SYNC_CONDITION_SATISFIED : NVN_SYNC_ALREADY_SIGNALED;
}

/* nvnSyncWait through the service thread. In slices of a few ms, so that
   other threads get the mailbox between them: one of them may have to signal
   this sync. The time is measured, since the service thread may answer a
   slice early while work is queued (o2n_nvn_serve_early). */
static int sync_wait_service(uint32_t slot, uint64_t timeout, bool ahead, bool waited)
{
    const TimedWait t = wait_begin(timeout);
    uint64_t slice = 0; /* the first call only looks */
    do {
        NvnCall c = {.op = NC_SYNC_POLL, .a = {slot, slice, ahead}};
        const uint32_t answer = rpc(&c);
        if (answer == NVN_SYNC_ALREADY_SIGNALED) {
            return waited ? NVN_SYNC_CONDITION_SATISFIED : NVN_SYNC_ALREADY_SIGNALED;
        }
        if (answer != NVN_SYNC_TIMEOUT_EXPIRED) {
            return NVN_SYNC_FAILED;
        }
        waited = true;
        slice = wait_left(&t);
        slice = slice < NVN_WAIT_SLICE_NS ? slice : NVN_WAIT_SLICE_NS;
    } while (slice);
    return NVN_SYNC_TIMEOUT_EXPIRED;
}

/* nvnSyncWait but for its notes for the log and the frame trace. */
static int sync_wait(const NvnSync *s, uint64_t timeout)
{
    const uint32_t slot = sync_slot(s);
    if (!slot) {
        return NVN_SYNC_FAILED;
    }
    NvnSyncHost *const h = &g_nvn.syncs[slot - 1];
    int result = PRESENT_FENCED;
    if (__atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == SYNC_PRESENT) {
        result = present_sync_wait(h, timeout);
    }
    if (result >= 0) {
        return result;
    }
    /* gpu_sync_ahead (nvn_dk.c sync_poll): in a frame that is not shown, a
       wait for a fence of a shown frame may end before the GPU has passed
       it. The service thread decides that. */
    const bool hidden = pgate_frame() == 2;
    bool waited = false; /* this thread, already before it asks the service */
    if (!hidden || !__atomic_load_n(&h->ahead, __ATOMIC_ACQUIRE)) {
        const TimedWait t = wait_begin(timeout);
        result = sync_wait_here(slot, timeout, &waited);
        if (result < 0 && waited) { /* the sync changed meanwhile: go on with the time left */
            timeout = wait_left(&t);
        }
    }
    return result >= 0 ? result : sync_wait_service(slot, timeout, hidden, waited);
}

/* A wait for a window texture ended at tick `end` after `took`. */
static void feed_window_waited(uint64_t end, uint64_t took)
{
    note_thread(&g_nvn_feed.window.tls, &g_nvn_feed.window.tid);
    __atomic_add_fetch(&g_nvn_feed.window.bins[wait_bin(took)], 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_nvn_feed.window.ticks, took, __ATOMIC_RELAXED);
    g_window_wait.took = took;
    __atomic_store_n(&g_window_wait.ended, end, __ATOMIC_RELEASE);
}

/* A fence wait ended at tick `end`. If it is the window texture thread's first
   one after its window wait: from that to this the game decides its frame rate
   (pair_bins). */
static void feed_control(uint64_t end)
{
    static const uint16_t upto[7] = {250, 300, 320, 330, 340, 400, 500}; /* 0.1 ms */
    const uint64_t window = __atomic_load_n(&g_window_wait.ended, __ATOMIC_ACQUIRE);
    if (!window || tls_self() != __atomic_load_n(&g_nvn_feed.window.tls, __ATOMIC_RELAXED)) {
        return;
    }
    __atomic_store_n(&g_window_wait.ended, 0, __ATOMIC_RELAXED);
    const uint64_t between = end - window, tenths = armTicksToNs(between) / 100000u;
    uint32_t bin = 7;
    while (bin && tenths < upto[bin - 1]) {
        bin--;
    }
    __atomic_add_fetch(&g_nvn_feed.pair_bins[bin], 1, __ATOMIC_RELAXED);
    __auto_type pair = &g_window_wait.last[g_window_wait.pairs++ % 8];
    pair->between = between;
    pair->took = g_window_wait.took;
}

/* A wait for a fence of sync slot ended at tick `end` after `took`. Not inlined:
   nvnSyncWait keeps its small stack. */
static __attribute__((noinline)) void feed_fence_waited(uint32_t slot, uint64_t end, uint64_t took)
{
    feed_control(end);
    __atomic_add_fetch(&g_sync_waited[slot - 1].ticks, took, __ATOMIC_RELAXED);
    if (__atomic_load_n(&g_followed.slot, __ATOMIC_RELAXED) != slot) {
        return;
    }
    note_thread(&g_nvn_feed.wait.tls, &g_nvn_feed.wait.tid);
    __atomic_store_n(&g_followed.wait_ended, end, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_nvn_feed.wait.n, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_nvn_feed.wait.ticks, took, __ATOMIC_RELAXED);
}

static int nvnSyncWait(const NvnSync *s, uint64_t timeout)
{
    uint32_t slot = sync_slot(s), state = 0;
    const NvnSyncHost *h = slot ? &g_nvn.syncs[slot - 1] : NULL;
    if (h) {
        const uint32_t posted = __atomic_load_n(&h->posted, __ATOMIC_ACQUIRE);
        const uint32_t queued = posted - __atomic_load_n(&h->done, __ATOMIC_ACQUIRE);
        const uint64_t ms = timeout / 1000000u;
        uint32_t what = pgate_frame() == 2 ? 1u : 0u;
        what |= __atomic_load_n(&h->ahead, __ATOMIC_ACQUIRE) ? 2u : 0u;
        what |= (queued > 0xFFu ? 0xFFu : queued) << 8;
        what |= (uint32_t)(ms > 0xFFFFu ? 0xFFFFu : ms) << 16;
        ft_ev(FT_WAIT, slot, what);
        /* From before the wait, which can turn 3 into 2. */
        state = __atomic_load_n(&h->state, __ATOMIC_ACQUIRE);
    }
    uint64_t start = armGetSystemTick();
    int result = sync_wait(s, timeout);
    uint64_t end = armGetSystemTick(), took = end - start;
    if (state >= SYNC_SIGNALLED) {
        feed_window_waited(end, took);
    } else if (state == SYNC_FENCED) {
        feed_fence_waited(slot, end, took);
    }
    uint64_t us = armTicksToNs(took) / 1000u;
    ft_ev(FT_WAITED, (uint32_t)result, us > UINT32_MAX ? UINT32_MAX : (uint32_t)us);
    return result;
}
