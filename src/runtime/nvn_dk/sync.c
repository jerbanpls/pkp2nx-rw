/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* Presents that wait for a swapchain image (gpu_present_wait = game).
 *
 * When every swapchain image is in use, a present would block the replay
 * until the display lets one go, and the GPU would have nothing to do. So it
 * is put on a list, and the replay goes on with the frame after it. Presents
 * leave the list first in, first out, as images come free; that is checked by
 * o2n_nvn_post_step ahead of every queued call, and by the idle service loop
 * at intervals of NVN_PP_SLICE_NS. presents_run counts a present when it
 * leaves the list.
 *
 * The delay must not change the picture. Three things see to that: the game
 * cannot acquire the window texture before its present has run (nvn.c
 * acquire_wait_at), and work it queues too early is held (NvnPostEntry.need);
 * before a call that would write or free the texture, the presents that need
 * it are run (pp_before). The copy to the swapchain goes to the game's queue
 * and so comes after work queued during the delay. Everything here belongs to
 * the service thread, except presents_run. */
enum { PP_ROOM = 4 }; /* more than can be queued ahead (NVN_POST_PRESENTS_AHEAD) */
#define PP_LONG_NS 200000000ull

typedef struct {
    NvnCall call;   /* whole, as the caller's is gone by then */
    uint64_t since; /* the tick it was set aside at */
} WaitingPresent;

static struct {
    WaitingPresent e[PP_ROOM];
    uint32_t oldest, n;
    /* Since the start, for frame pacing: presents that waited, and for how
       many ticks. */
    uint64_t waited, ticks;
} g_pp;

/* The i-th of those that wait, 0 the oldest. */
static const WaitingPresent *pp_nth(uint32_t i)
{
    return &g_pp.e[(g_pp.oldest + i) % PP_ROOM];
}

bool o2n_nvn_presents_pending(void)
{
    return g_pp.n != 0;
}

/* The queue and window an NC_PRESENT names exist. */
static bool present_valid(const NvnCall *c)
{
    const uint32_t q = (uint32_t)c->a[0];
    return q - 1 < NVN_MAX_QUEUES && c->a[1] && c->a[1] <= NVN_MAX_WINDOWS;
}

/* An NC_PRESENT call run now. */
static uint32_t present_run(const NvnCall *c)
{
    g_present_group = NVN_PRESENT_HOLD(c->a[3]);
    g_present_steps = NVN_PRESENT_STEPS(c->a[3]);
    if (!present_valid(c)) {
        return k_fail;
    }
    int32_t crop[4];
    present_crop(c, crop);
    return present((uint32_t)c->a[0], (uint32_t)c->a[1], (uint32_t)c->a[2], crop,
                   (int32_t)(uint32_t)(c->a[2] >> 32));
}

/* Sets present c aside if no image is free, or others wait already. False: it
   is to run at once, after those that wait: that is so too without room, or
   with nothing there to present to. */
static bool pp_put(const NvnCall *c)
{
    const bool wait = g_nvn_present_game && (g_pp.n || !o2n_gfx_image_wait(0));
    if (!wait || g_pp.n == PP_ROOM || !present_valid(c) ||
        !g_nvn.queues[(uint32_t)c->a[0] - 1].q || !g_nvn.wins[c->a[1] - 1].sc) {
        return false;
    }
    g_pp.e[(g_pp.oldest + g_pp.n++) % PP_ROOM] = (WaitingPresent){*c, armGetSystemTick()};
    return true;
}

/* A queued present is over: game threads wait for the count. */
static void presents_run_add(void)
{
    __atomic_add_fetch(&g_nvn_post.presents_run, 1, __ATOMIC_RELEASE);
    svcSignalToAddress(&g_nvn_post.presents_run, SignalType_Signal, 0, -1);
}

static void pp_show_oldest(void)
{
    const WaitingPresent p = *pp_nth(0); /* a copy: it is off the list when it runs */
    g_pp.oldest = (g_pp.oldest + 1) % PP_ROOM;
    g_pp.n--;
    g_pp.waited++;
    g_pp.ticks += armGetSystemTick() - p.since;
    (void)present_run(&p.call);
    presents_run_add();
}

/* A free image is told by the window's buffer event alone, and no present may
   depend on that for ever: after PP_LONG_NS it goes and waits in deko3d. */
static bool pp_overdue(const WaitingPresent *p)
{
    static uint32_t told;
    const uint64_t ns = armTicksToNs(armGetSystemTick() - p->since);
    if (ns < PP_LONG_NS) {
        return false;
    }
    if (told < 4) {
        told++;
        O2N_INFO("NVN: the window's buffer event did not come in the %lu ms a present has "
                 "waited: it now waits for its swapchain image in deko3d",
                 LU(ns / 1000000ull));
    }
    return true;
}

/* Shows the oldest if there is an image for it. False: nothing was shown. */
static bool pp_step(void)
{
    if (!g_pp.n || !(o2n_gfx_image_wait(0) || pp_overdue(pp_nth(0)))) {
        return false;
    }
    pp_show_oldest();
    return true;
}

/* Whether queued present number `at` has run. */
static bool present_has_run(uint32_t at)
{
    return (int32_t)(__atomic_load_n(&g_nvn_post.presents_run, __ATOMIC_ACQUIRE) - at) >= 0;
}

/* Shows those that wait, up to present number `last`; 0: all of them. */
static void pp_show_to(uint32_t last)
{
    for (; g_pp.n; pp_show_oldest()) {
        if (last && present_has_run(last)) {
            break;
        }
    }
}

/* Does present c show window texture tex, or a texture of pool slot pool (0:
   not asked for)? */
static bool present_shows(const NvnCall *c, uint32_t tex, uint32_t pool)
{
    const uint32_t idx = (uint32_t)c->a[2];
    const uint32_t slot = idx < NVN_WINDOW_TEXTURES ? g_nvn.wins[c->a[1] - 1].tex[idx] : 0;
    const NvnTexHost *t = nvn_tex_host(slot);
    return slot && (slot == tex || (pool && t && t->pool == pool));
}

/* Shows them all if one is of that texture or pool. */
static void pp_show_of(uint32_t tex, uint32_t pool)
{
    uint32_t i = 0;
    while (i < g_pp.n && !present_shows(&pp_nth(i)->call, tex, pool)) {
        i++;
    }
    if (i < g_pp.n) {
        pp_show_to(0);
    }
}

/* The service calls that must not overtake queued presents, and which of
   those: all, the ones that show the texture or one of the pool that argument
   `arg` names (it goes away, is written, or is mapped anew), or those a sync
   says. With `only`, just the calls whose argument only - 1 is `is`. */
enum { PP_FREE, PP_ALL, PP_TEX, PP_POOL, PP_SYNC };
static const struct {
    uint8_t which, arg, only, is;
} k_pp_before[NC_SYNC_FINI + 1] = {
    [NC_TEX_FINI] = {PP_TEX, 0, 0, 0},
    [NC_TEXELS] = {PP_TEX, 1, 1 + 2, 0},      /* not reads */
    [NC_POOL_BLOCK] = {PP_POOL, 0, 1 + 1, 1}, /* the memory goes away */
    [NC_VMAP] = {PP_POOL, 0, 0, 0},
    /* What follows on the queue may draw into the window texture of the sync
       it waits for. */
    [NC_QUEUE_WAIT] = {PP_SYNC, 1, 0, 0},
    /* A present that is not queued keeps the order; the others change
       windows, queues or the device, or test the GPU. */
    [NC_PRESENT] = {PP_ALL, 0, 0, 0},
    [NC_WIN_INIT] = {PP_ALL, 0, 0, 0},
    [NC_WIN_FINI] = {PP_ALL, 0, 0, 0},
    [NC_QUEUE_FINI] = {PP_ALL, 0, 0, 0},
    [NC_DEVICE_RESET] = {PP_ALL, 0, 0, 0},
    [NC_GUARD_TEST] = {PP_ALL, 0, 0, 0},
};

/* Before service call c runs: shows the presents it must not overtake. */
static void pp_before(const NvnCall *c)
{
    const uint32_t op = c->op <= NC_SYNC_FINI ? c->op : 0;
    const uint32_t only = k_pp_before[op].only;
    if (!g_pp.n || (only && c->a[only - 1] != k_pp_before[op].is)) {
        return;
    }
    const uint32_t slot = (uint32_t)c->a[k_pp_before[op].arg];
    switch (k_pp_before[op].which) {
    case PP_ALL:
        pp_show_to(0);
        break;
    case PP_TEX:
        pp_show_of(slot, 0);
        break;
    case PP_POOL:
        pp_show_of(0, slot);
        break;
    case PP_SYNC:
        if (slot - 1 < NVN_MAX_SYNCS) {
            const NvnSyncHost *const s = &g_nvn.syncs[slot - 1];
            if (__atomic_load_n(&s->state, __ATOMIC_ACQUIRE) == 3) {
                pp_show_to(__atomic_load_n(&s->present_at, __ATOMIC_RELAXED));
            }
        }
        break;
    default: /* The rest may run before the queued presents. */
        break;
    }
}

/* Has the game presented nothing for OVL_STALL_NS, and is it as long since its
   last picture was put up again? A yes counts as such a time even if nothing
   comes of it, so there is one attempt in OVL_STALL_NS at most. */
static bool stall_turn(uint64_t *stalled_ns)
{
    const uint64_t now = armGetSystemTick();
    const uint64_t tried = g_ovl.last_stall > g_ovl.last_present ? g_ovl.last_stall : 0;
    *stalled_ns = armTicksToNs(now - g_ovl.last_present);
    if (*stalled_ns < OVL_STALL_NS || (tried && armTicksToNs(now - tried) < OVL_STALL_NS)) {
        return false;
    }
    g_ovl.last_stall = now;
    return true;
}

/* With the last present still on the GPU, taking an image could hold the
   service thread. That is worth a note only: a long GPU frame (a first scene
   frame can take seconds); a GPU that stops is the watchdog's. */
static bool stall_gpu_busy(const NvnWinHost *w, unsigned long ms)
{
    if (!g_ovl.fenced[g_ovl.cur] ||
        dkFenceWait(&g_ovl.fence[g_ovl.cur], 0) == DkResult_Success) {
        return false;
    }
    if (!g_ovl.gpu_busy_logged) {
        O2N_INFO("NVN: the game's last present (frame %lu) is still on the GPU after %lu ms, so "
                 "the screen cannot show the stall",
                 LU(w->presents), ms);
    }
    g_ovl.gpu_busy_logged = true;
    return true;
}

/* On the service thread, busy or not: when the game has not presented for a
   while, its last picture goes up again with the overlay's stall banner. */
void o2n_nvn_show_stall(void)
{
    uint64_t stalled;
    if (!g_o2n_gfx.overlay || g_ovl.failed || !g_ovl.have_last || g_pp.n ||
        !__atomic_load_n(&g_nvn.device_up, __ATOMIC_ACQUIRE) || !stall_turn(&stalled)) {
        return;
    }
    NvnWinHost *const w = &g_nvn.wins[g_ovl.last_w - 1];
    NvnQueueHost *const q = &g_nvn.queues[g_ovl.last_q - 1];
    if (!w->sc || !q->q) {
        return;
    }
    if (dkQueueIsInErrorState(q->q)) {
        ONCE("NVN: overlay: the screen cannot show that the game stalls, as the queue it presents "
             "on is in its error state");
        return;
    }
    const unsigned long ms = (unsigned long)(stalled / 1000000ull);
    if (stall_gpu_busy(w, ms)) {
        return;
    }
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        g_ovl.failed = true; /* deko3d faulted: no overlay from here on */
        guard_log("the overlay's stall present");
        return;
    }
    (void)present_frame(q, w, g_ovl.last_idx, ms, 0);
    GUARD_END(&guard);
    const uint64_t n = ++g_ovl.stall_presents;
    if (n <= 3 || !(n & (n - 1))) {
        O2N_INFO("NVN: for %lu ms the game has presented nothing after frame %lu: that picture is "
                 "shown once more, with the stall banner (time %lu)",
                 ms, (unsigned long)w->presents, (unsigned long)n);
    }
}

/* --- syncs and waits ------------------------------------------------------------------
 *
 * Who runs what: fences are signalled, published and waited for in deko3d on
 * the service thread. Game threads read NvnSyncHost with atomics alone and
 * look at a fence's GPU semaphore themselves (nvn.c sync_wait_here), which is
 * what sync_publish gives them. */

/* What a game thread looks at for fence f on the queue of index qi. Without a
   semaphore to look at it is all 0, and the thread asks the service. */
static NvnFencePoint fence_point(const DkFence *f, uint32_t qi)
{
    NvnFencePoint p = {.queue = qi};
    return o2n_dk_fence_semaphore(f, &p.sem, &p.value) ? p : (NvnFencePoint){.queue = qi};
}

static void point_store(NvnFencePoint *to, NvnFencePoint p)
{
    __atomic_store_n(&to->sem, p.sem, __ATOMIC_RELAXED);
    __atomic_store_n(&to->value, p.value, __ATOMIC_RELAXED);
    __atomic_store_n(&to->queue, p.queue, __ATOMIC_RELAXED);
}

/* A fence was just signalled for sync h, with this point: it becomes the
   sync's current one, and the one before is kept (`before`). A sequence lock
   (point_seq odd while they are written) lets readers see both whole;
   last_number ties the point to the queue's count, which goes up last. */
static void sync_publish(NvnSyncHost *h, NvnFencePoint fresh)
{
    uint32_t *const published = &g_nvn.fences_published[fresh.queue];
    const uint32_t n = __atomic_load_n(published, __ATOMIC_RELAXED) + 1u;
    const uint32_t seq = h->point_seq; /* written here only */
    __atomic_store_n(&h->point_seq, seq + 1u, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE); /* the odd number before all below */
    point_store(&h->before, h->last);
    point_store(&h->last, fresh);
    __atomic_store_n(&h->last_number, n, __ATOMIC_RELAXED);
    __atomic_store_n(&h->point_seq, seq + 2u, __ATOMIC_RELEASE);
    __atomic_store_n(published, n, __ATOMIC_RELEASE);
}

/* A game thread saw its sync pass and wants the reports before it converted
   before the game reads them (NC_SYNC_POLL does that for waits that come
   here). */
void o2n_nvn_ts_serve(void)
{
    const uint32_t want = __atomic_load_n(&g_nvn_ts.want, __ATOMIC_ACQUIRE);
    if (want != __atomic_load_n(&g_nvn_ts.done, __ATOMIC_RELAXED)) {
        ts_poll();
        __atomic_store_n(&g_nvn_ts.done, want, __ATOMIC_RELEASE);
        svcSignalToAddress(&g_nvn_ts.done, SignalType_Signal, 0, -1);
    }
}

/* A fence of earlier work, 4 s at most and in slices: a GPU channel that has
   failed never passes it. */
static void fence_settle(DkFence *f)
{
    for (uint32_t slice = 0; slice < 40; slice++) {
        if (dkFenceWait(f, 100000000) != DkResult_Timeout) {
            return;
        }
    }
}

/* --- waits answered ahead of the GPU --------------------------------------------------
 *
 * gpu_sync_ahead (o2n/config.h). With the present gate some frames are never
 * shown. The game's work on such a frame need not wait for the GPU to finish
 * the shown one before it, so the gate's thread is let go early: if a[2] of
 * the call marks the wait and the sync's newest fence comes from a shown
 * frame (NvnSyncHost ahead), it is enough that the service thread has run the
 * fence. It cannot run away: the fence of the frame that is not shown is
 * waited for as usual, as is every fence once a shown frame submits, which
 * leaves the GPU behind by one shown frame or less.
 *
 * gpu_frame_ahead (NvnFrameAhead; docs/architecture.md, "Frame ahead"): the
 * game has been told that its frame is done while the GPU still works on it.
 *
 * Either way a service call that would show the difference, by freeing or
 * changing what that work uses or by reading its results, waits for the GPU
 * first. */
static struct {
    uint32_t mode; /* the setting */
    bool on;       /* in the frames now */
    /* The fences whose waits were answered early. */
    uint32_t n;
    DkFence fence[4];
    /* In this summary: waits answered so, calls that then had to wait, and for
       how many ticks. */
    uint64_t answers, settles, ticks;
} g_sa;

#define NC_OPS 32 /* the service call ops counted one by one (stall report, summaries) */
NvnFrameAhead g_nvn_fa;
static struct {
    uint32_t mode;           /* the setting */
    uint64_t by_op[NC_OPS]; /* the calls that made a frame settle, in this summary */
} g_fa;

/* gpu_sync_ahead and gpu_frame_ahead. On "alternate" both start off, and
   fp_alternate turns them over. */
void o2n_nvn_set_ahead(uint32_t sync, uint32_t frame)
{
    g_sa.mode = sync;
    g_sa.on = sync == O2N_SYNC_AHEAD_ON;
    g_fa.mode = frame;
    __atomic_store_n(&g_nvn_fa.on, frame == O2N_FRAME_AHEAD_ON, __ATOMIC_RELAXED);
}

/* Which calls need not wait, for each of the two. They only add work behind
   the GPU's, touch no memory of it, or only compute; and setting up or
   finalizing a texture leaves alone the images queued commands use
   (o2n/texkeep.h). */
enum {
    AHEAD_WAITS,
    AHEAD_GOES,
    AHEAD_UNSHOWN, /* goes if it is of a frame not shown: its draws are left out */
    /* Goes unless a block goes away (1): nothing queued uses a new pool's
       block, or memory a new pool never wrote. */
    AHEAD_KEEPS,
    /* Goes unless it is the frame's own sync: another could take its slot and
       clear the fence before the settle reads it. */
    AHEAD_OTHER_SYNC,
};
static const struct {
    uint8_t sync, frame;
} k_ahead[NC_SYNC_FINI + 1] = {
    [NC_SUBMIT] = {AHEAD_UNSHOWN, AHEAD_GOES},
    [NC_PRESENT] = {AHEAD_WAITS, AHEAD_GOES},
    [NC_QUEUE_FENCE] = {AHEAD_GOES, AHEAD_GOES},
    [NC_QUEUE_WAIT] = {AHEAD_GOES, AHEAD_GOES},
    [NC_SYNC_POLL] = {AHEAD_GOES, AHEAD_GOES},
    [NC_SYNC_FINI] = {AHEAD_GOES, AHEAD_OTHER_SYNC},
    [NC_SAMPLER_DESC] = {AHEAD_GOES, AHEAD_GOES},
    [NC_SHADER_SEEN] = {AHEAD_GOES, AHEAD_WAITS},
    [NC_TEX_FINI] = {AHEAD_WAITS, AHEAD_GOES},
    [NC_RANGE] = {AHEAD_WAITS, AHEAD_GOES},
    [NC_POOL_BLOCK] = {AHEAD_WAITS, AHEAD_KEEPS},
};

static bool ahead_rule(uint32_t rule, const NvnCall *c)
{
    switch (rule) {
    case AHEAD_GOES:       return true;
    case AHEAD_UNSHOWN:    return (c->a[2] & NVN_SUBMIT_UNSHOWN) != 0;
    case AHEAD_KEEPS:      return c->a[1] != 1;
    case AHEAD_OTHER_SYNC: return c->a[0] != __atomic_load_n(&g_nvn_fa.pending, __ATOMIC_ACQUIRE);
    default:               return false;
    }
}

/* Must it wait for the frame the game was told is done? The caller knows
   better about a texture set-up (call_order). */
static bool frame_ahead_holds(const NvnCall *c)
{
    return !(c->op <= NC_SYNC_FINI && ahead_rule(k_ahead[c->op].frame, c));
}

/* Before service call c runs, unless it need not wait: waits for the fences of
   all waits that were answered early. c NULL: they have to go in any case. */
static void sync_ahead_settle(const NvnCall *c)
{
    if (!g_sa.n || (c && c->op <= NC_SYNC_FINI && ahead_rule(k_ahead[c->op].sync, c))) {
        return;
    }
    const uint64_t t0 = armGetSystemTick();
    uint32_t late = 0;
    for (uint32_t i = 0; i < g_sa.n; i++) {
        if (dkFenceWait(&g_sa.fence[i], 0) != DkResult_Success) {
            late++;
            fence_settle(&g_sa.fence[i]);
        }
    }
    g_sa.n = 0;
    if (late) {
        g_sa.settles++;
        g_sa.ticks += armGetSystemTick() - t0;
    }
}

/* A fence as deko3d tests it: passed once the word at sem has reached val. */
typedef struct {
    volatile uint32_t *sem;
    uint32_t val;
} FenceWord;

static bool fence_word_passed(const FenceWord *w)
{
    return (int32_t)(*w->sem - w->val) >= 0;
}

/* The fence a game thread was last answered early for (nvn.c writes it under
   the sequence lock g_nvn_fa.seq). sem NULL: it is being written just now. */
static FenceWord frame_ahead_word(void)
{
    const uint32_t seq = __atomic_load_n(&g_nvn_fa.seq, __ATOMIC_ACQUIRE);
    FenceWord w;
    w.sem = __atomic_load_n(&g_nvn_fa.sem, __ATOMIC_RELAXED);
    w.val = __atomic_load_n(&g_nvn_fa.value, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    const bool whole = !(seq & 1u) && __atomic_load_n(&g_nvn_fa.seq, __ATOMIC_RELAXED) == seq;
    w.sem = whole ? w.sem : NULL;
    return w;
}

/* Waits until the GPU has passed word w, a fence of sync h; false: it had
   already. When the sync has been fenced again since, the word is looked at
   every 0.1 ms, not to wait for that newer fence. Without a word the sync's
   latest fence is waited for, which is never the earlier one. */
static bool frame_ahead_wait(NvnSyncHost *h, FenceWord w)
{
    enum { LOOK_NS = 100000 };
    if (w.sem ? fence_word_passed(&w) : dkFenceWait(&h->fence, 0) == DkResult_Success) {
        return false;
    }
    const uint64_t start = armGetSystemTick(), most_ns = 4000000000ull;
    if (!w.sem || (__atomic_load_n(&h->last.sem, __ATOMIC_RELAXED) == w.sem &&
                   __atomic_load_n(&h->last.value, __ATOMIC_RELAXED) == w.val)) {
        fence_settle(&h->fence);
    } else {
        while (!fence_word_passed(&w) && armTicksToNs(armGetSystemTick() - start) < most_ns) {
            svcSleepThread(LOOK_NS);
        }
    }
    g_nvn_fa.settle_ticks += armGetSystemTick() - start;
    return true;
}

/* Before a call of kind op: the frame a game thread was answered early for is
   finished on the GPU. */
static void frame_ahead_settle(uint32_t op)
{
    /* Taken once: 0 leaves nothing to settle. */
    const uint32_t i = __atomic_exchange_n(&g_nvn_fa.pending, 0u, __ATOMIC_ACQ_REL) - 1u;
    if (i < NVN_MAX_SYNCS && frame_ahead_wait(&g_nvn.syncs[i], frame_ahead_word())) {
        g_nvn_fa.settles++;
        if (op < NC_OPS) {
            g_fa.by_op[op]++;
        }
    }
}

/* Whether fences the game queued for the sync have not run yet. (A sync made
   again while one was queued counts one more run than queued: none.) */
static bool sync_fence_queued(const NvnSyncHost *s)
{
    const uint32_t posted = __atomic_load_n(&s->posted, __ATOMIC_ACQUIRE);
    return (int32_t)(posted - __atomic_load_n(&s->done, __ATOMIC_ACQUIRE)) > 0;
}

/* gpu_sync_ahead: s counts as signalled whether the GPU got there or not.
   Its fence is kept for later if it did not. */
static void sync_ahead_answer(NvnSyncHost *s)
{
    if (dkFenceWait(&s->fence, 0) == DkResult_Success) {
        return;
    }
    if (g_sa.n == sizeof(g_sa.fence) / sizeof(g_sa.fence[0])) {
        sync_ahead_settle(NULL); /* makes room */
    }
    g_sa.answers++;
    g_sa.fence[g_sa.n++] = s->fence;
}

/* Has sync s been signalled? Waits up to ns for its fence. early: the wait may
   be answered before the GPU passed that (gpu_sync_ahead). */
static DkResult sync_result(NvnSyncHost *s, uint64_t ns, bool early)
{
    enum { UNFENCED, FENCED, SIGNALLED, PRESENT }; /* NvnSyncHost.state */
    const uint32_t state = __atomic_load_n(&s->state, __ATOMIC_ACQUIRE);
    if (state == PRESENT) {
        /* A window texture's (gpu_present_wait = game): passed once its
           present has run. Presents run on this thread, so there is nothing
           to wait for here; nvn.c waits on the game thread. */
        const uint32_t at = __atomic_load_n(&s->present_at, __ATOMIC_RELAXED);
        return present_has_run(at) ? DkResult_Success : DkResult_Timeout;
    }
    if (state == UNFENCED) {
        ONCE("NVN: the game waits for a sync it never fenced: it is told that the sync is "
             "signalled (what NVN does there was not verified)");
    }
    if (state == UNFENCED || state == SIGNALLED) { /* for good */
        return DkResult_Success;
    }
    if (early && g_sa.on && __atomic_load_n(&s->ahead, __ATOMIC_ACQUIRE) && !sync_fence_queued(s)) {
        sync_ahead_answer(s);
        return DkResult_Success;
    }
    return dkFenceWait(&s->fence, (int64_t)ns);
}

/* NC_SYNC_POLL's answer as an NVN wait result: of sync a[0], after up to ns;
   a[2]: it may come early. */
static uint32_t sync_poll(const NvnCall *c, uint64_t ns)
{
    const uint32_t i = (uint32_t)c->a[0] - 1;
    switch (i < NVN_MAX_SYNCS ? sync_result(&g_nvn.syncs[i], ns, c->a[2] != 0) : DkResult_Fail) {
    case DkResult_Success: return NVN_SYNC_ALREADY_SIGNALED;
    case DkResult_Timeout: return NVN_SYNC_TIMEOUT_EXPIRED;
    default:               return NVN_SYNC_FAILED;
    }
}

/* --- device reset, after the boot self-test ---------------------------------------- */

/* On the device too, but made in parts that come later. */
static void stall_queue_fini(void), texel_fini(void);

/* The game has something open that lives on the device. */
static bool device_in_use(void)
{
    uint32_t used = 0;
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        used |= g_nvn.queues[i].used;
    }
    for (uint32_t i = 0; i < NVN_MAX_WINDOWS; i++) {
        used |= g_nvn.wins[i].used;
    }
    for (uint32_t i = 0; i < NVN_MAX_POOLS && !used; i++) {
        used = g_nvn.pools[i].used || g_nvn.pools[i].state == 1;
    }
    return used != 0;
}

/* All shaders: the table over them, their code and their own constants. */
static void device_shaders_drop(void)
{
    sh_table_reset();
    for (; g_ncode; g_ncode--) {
        dkMemBlockDestroy(g_code[g_ncode - 1].mb);
    }
    for (; g_c1_n; g_c1_n--) {
        dkMemBlockDestroy(g_c1[g_c1_n - 1]);
    }
    /* What said where in those blocks something is. */
    C1Ent *const map = g_c1_map;
    g_code_cur = -1;
    g_c1_used = 0;
    g_c1_map = NULL;
    free(map);
}

/* The diagnostics' memory. The launcher main thread may still write a file
   from it (o2n_diagfile_busy): that memory is given up, not freed. */
static void device_diag_drop(void)
{
    block_free(&g_probe);
    block_free(&g_probe_grid);
    g_probe_armed = g_probe_grid_armed = g_probe_failed = false;
    block_free(&g_rb);
    if (g_rbc && !o2n_diagfile_busy(&g_rb_df)) {
        void *const heap = dkMemBlockGetCpuAddr(g_rbc); /* the runtime heap's, see rb_arm */
        dkMemBlockDestroy(g_rbc);
        free(heap);
    }
    g_rbc = NULL;
    g_rb_failed = g_rbc_failed = false;
    g_rb_state = 0;
    memset(g_rb_fenced, 0, sizeof(g_rb_fenced));
    if (!o2n_diagfile_busy(&g_hls.file)) {
        hls_free();
    }
    g_hls.heap = NULL;
    g_hls.block = NULL;
    g_hls.state = g_hls.state == HLS_WATCHING ? HLS_WATCHING : HLS_OVER;
}

/* The start is over, wherever the loading screen was. */
static void device_loading_drop(void)
{
    lscr_fini();
    strip_fini();
    if (g_load.started) { /* a second device: the game is past its start */
        g_load.failed = true;
        __atomic_store_n(&g_o2n_gfx.starting, false, __ATOMIC_RELAXED);
        o2n_start_reads_end(false);
    }
}

/* Every block and queue made on the device goes, whatever keeps it, or the
   game would use freed memory; then the device. */
static void device_drop(void)
{
    g_ts_head = g_ts_tail = 0; /* reports not converted yet name the queues' fences */
    for (NvnPoolHost *p = g_nvn.pools; p < g_nvn.pools + NVN_MAX_POOLS; p++) {
        p->state = 0;
    }
    big_fini();
    o2n_nvn_vpool_device_reset();
    /* From here on the game's threads do without the device. */
    __atomic_store_n(&g_nvn.device_up, false, __ATOMIC_RELEASE);
    g_nvn_dummy.ok = false;

    device_shaders_drop();
    DkMemBlock *const shared[] = {&g_dummy_mem, &g_c0_ring, &g_support, &g_standin};
    for (uint32_t i = 0; i < sizeof(shared) / sizeof(shared[0]); i++) {
        block_free(shared[i]);
    }
    g_c0_cs_slot = 0;
    g_standin_tried = false;
    bisect_fini();
    ovl_fini();
    device_loading_drop();
    stall_queue_fini();
    texel_fini();
    o2n_up_fini();
    device_diag_drop();

    O2N_INFO("NVN: the deko3d device goes; deko3d errors while it was there: %u", g_dk_errors);
    dkDeviceDestroy(g_nvn.dev);
    g_nvn.dev = NULL;
}

/* Closes the device, if there is one: the start-up self-test's, before the game
   makes its own. False, and nothing changed: the game has a queue, window or
   pool on it. */
static bool device_close(void)
{
    if (g_nvn.device_up && device_in_use()) {
        return false;
    }
    if (g_nvn.device_up) {
        device_drop();
    }
    return true;
}

/* --- the dispatcher ------------------------------------------------------------- */

/* Runs a call; the result is in it (stall_probe.c). */
static void service_call(NvnCall *c);

/* Per call kind (NC_*), service thread only: calls, calls at the last stall
   report, and time. */
static uint64_t g_nc_calls[NC_OPS], g_nc_seen[NC_OPS], g_nc_ns[NC_OPS];
/* For the frame pacing summary. Calls that queued work had to run before,
   by kind (0: whatever is not an NVN call); what o2n_nvn_serve_early answered
   (sync waits) and made (pool ranges, textures) ahead of queued work; and sync
   waits that let later work run first (sync_wait_defer). */
static uint64_t g_post_waited[NC_OPS], g_post_early, g_post_early_made, g_post_deferred;

/* What log lines call a service call kind; `unnamed` for one without a name. */
static const char *call_name(uint32_t op, const char *unnamed)
{
    static const char *const k_names[NC_OPS] = {
        [NC_DEVICE] = "device",
        [NC_DEVICE_RESET] = "device reset",
        [NC_GUARD_TEST] = "guard test",
        [NC_POOL_BLOCK] = "pool block",
        [NC_RANGE] = "pool range",
        [NC_QUEUE_INIT] = "queue init",
        [NC_QUEUE_FINI] = "queue finalize",
        [NC_QUEUE_FENCE] = "queue fence",
        [NC_QUEUE_WAIT] = "queue wait",
        [NC_QUEUE_FINISH] = "queue finish",
        [NC_SUBMIT] = "submit",
        [NC_PRESENT] = "present",
        [NC_SYNC_POLL] = "sync poll",
        [NC_SYNC_FINI] = "sync finalize",
        [NC_TEX_INIT] = "texture init",
        [NC_TEX_FINI] = "texture finalize",
        [NC_TEXELS] = "texels",
        [NC_SAMPLER_DESC] = "sampler descriptor",
        [NC_WIN_INIT] = "window init",
        [NC_WIN_FINI] = "window finalize",
        [NC_PROG_BLOCK] = "program block",
        [NC_PROG_FREE] = "program free",
        [NC_SHADER_SEEN] = "shader seen",
        [NC_SHADER_POOL] = "shader pool",
    };
    const char *const name = op < NC_OPS ? k_names[op] : NULL;
    return name ? name : unnamed;
}
_Static_assert(NC_SYNC_FINI < NC_OPS, "service call counters");
