/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- pending presents (gpu_present_wait = game) ----------------------------------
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
 * it are run (pp_hazard). The copy to the swapchain goes to the game's queue
 * and so comes after work queued during the delay. Everything here belongs to
 * the service thread, except presents_run. */
#define PP_MAX 4u /* more than presents queued and not run (NVN_POST_PRESENTS_AHEAD) */
#define PP_LONG_NS 200000000ull
typedef struct {
    NvnCall c;
    uint64_t since; /* set aside at */
} PendingPresent;
static PendingPresent g_pp[PP_MAX];
static uint32_t g_pp_head, g_pp_tail; /* set aside, run: free-running */
static uint64_t g_pp_count, g_pp_ticks; /* for frame pacing: how many, how long */

static inline bool pp_any(void)
{
    return g_pp_head != g_pp_tail;
}

bool o2n_nvn_presents_pending(void)
{
    return pp_any();
}

/* Whether the oldest may run: an image is free, or it has waited PP_LONG_NS.
   A free image is told by the window's buffer event alone, and no present may
   depend on that for ever: after so long it goes and waits in deko3d. */
static bool pp_ready(void)
{
    if (!pp_any()) {
        return false;
    }
    if (!o2n_gfx_image_wait(0)) {
        const uint64_t since = g_pp[g_pp_tail % PP_MAX].since;
        const uint64_t ns = armTicksToNs(armGetSystemTick() - since);
        static uint32_t told;
        const bool overdue = ns >= PP_LONG_NS;
        if (overdue && told++ < 4) {
            O2N_INFO("NVN: the window's buffer event did not come in the %lu ms a present has "
                     "waited: it now waits for its swapchain image in deko3d",
                     LU(ns / 1000000ull));
        }
        return overdue;
    }
    return true;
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

/* Sets present c aside. False: no room, or nothing there to present to; it
   then runs at once, after those set aside. */
static bool pp_add(const NvnCall *c)
{
    if (g_pp_head - g_pp_tail >= PP_MAX || !present_valid(c) ||
        !g_nvn.queues[(uint32_t)c->a[0] - 1].q || !g_nvn.wins[c->a[1] - 1].sc) {
        return false;
    }
    PendingPresent *pp = &g_pp[g_pp_head % PP_MAX];
    pp->c = *c;
    pp->since = armGetSystemTick();
    g_pp_head++;
    return true;
}

/* A queued present is over: game threads wait for the count. */
static void presents_run_add(void)
{
    __atomic_add_fetch(&g_nvn_post.presents_run, 1, __ATOMIC_RELEASE);
    svcSignalToAddress(&g_nvn_post.presents_run, SignalType_Signal, 0, -1);
}

static void pp_run(void)
{
    const PendingPresent pp = g_pp[g_pp_tail++ % PP_MAX];
    g_pp_count++;
    g_pp_ticks += armGetSystemTick() - pp.since;
    (void)present_run(&pp.c);
    presents_run_add();
}

/* Whether queued present number `at` has run. */
static bool present_has_run(uint32_t at)
{
    return (int32_t)(__atomic_load_n(&g_nvn_post.presents_run, __ATOMIC_ACQUIRE) - at) >= 0;
}

/* Runs those set aside up to present number at; 0: all. */
static void pp_flush(uint32_t at)
{
    while (pp_any() && !(at && present_has_run(at))) {
        pp_run();
    }
}

/* Runs them all if one shows window texture tex or a texture of pool slot
   pool (0: not asked for). */
static void pp_flush_for(uint32_t tex, uint32_t pool)
{
    for (uint32_t i = g_pp_tail; i != g_pp_head; i++) {
        const NvnCall *c = &g_pp[i % PP_MAX].c;
        const uint32_t idx = (uint32_t)c->a[2];
        const uint32_t slot = idx < NVN_WINDOW_TEXTURES ? g_nvn.wins[c->a[1] - 1].tex[idx] : 0;
        const NvnTexHost *t = nvn_tex_host(slot);
        if (slot && (slot == tex || (pool && t && t->pool == pool))) {
            pp_flush(0);
            return;
        }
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

/* Before service call c runs: the presents it must not overtake. */
static void pp_hazard(const NvnCall *c)
{
    const uint32_t op = c->op <= NC_SYNC_FINI ? c->op : 0;
    const uint32_t only = k_pp_before[op].only;
    if (only && c->a[only - 1] != k_pp_before[op].is) {
        return;
    }
    const uint32_t slot = (uint32_t)c->a[k_pp_before[op].arg];
    switch (k_pp_before[op].which) {
    case PP_ALL:
        pp_flush(0);
        break;
    case PP_TEX:
        pp_flush_for(slot, 0);
        break;
    case PP_POOL:
        pp_flush_for(0, slot);
        break;
    case PP_SYNC:
        if (slot - 1 < NVN_MAX_SYNCS) {
            const NvnSyncHost *const s = &g_nvn.syncs[slot - 1];
            if (__atomic_load_n(&s->state, __ATOMIC_ACQUIRE) == 3) {
                pp_flush(__atomic_load_n(&s->present_at, __ATOMIC_RELAXED));
            }
        }
        break;
    default: /* The rest may run before the queued presents. */
        break;
    }
}

/* The service thread has nothing to do: when the game has not presented for a
   while, its last picture goes up again with the overlay's stall banner, once
   every OVL_STALL_NS. */
void o2n_nvn_idle(void)
{
    if (!g_o2n_gfx.overlay || g_ovl.failed || !g_ovl.have_last || pp_any() ||
        !__atomic_load_n(&g_nvn.device_up, __ATOMIC_ACQUIRE)) {
        return;
    }
    const uint64_t now = armGetSystemTick();
    const uint64_t stalled = armTicksToNs(now - g_ovl.last_present);
    const bool shown = g_ovl.last_stall > g_ovl.last_present &&
                       armTicksToNs(now - g_ovl.last_stall) < OVL_STALL_NS;
    if (stalled < OVL_STALL_NS || shown) {
        return;
    }
    NvnWinHost *const w = &g_nvn.wins[g_ovl.last_w - 1];
    NvnQueueHost *const q = &g_nvn.queues[g_ovl.last_q - 1];
    g_ovl.last_stall = now;
    if (!w->sc || !q->q) {
        return;
    }
    const bool dead = dkQueueIsInErrorState(q->q);
    if (dead) {
        ONCE("NVN: overlay: the screen cannot show that the game stalls, as the queue it presents "
             "on is in its error state");
        return;
    }
    const unsigned long ms = (unsigned long)(stalled / 1000000ull);
    /* With the last present still on the GPU, taking an image could hold the
       service thread. That is worth a note only: a long GPU frame (a first
       scene frame can take seconds); a GPU that stops is the watchdog's. */
    const bool busy =
        g_ovl.fenced[g_ovl.cur] && dkFenceWait(&g_ovl.fence[g_ovl.cur], 0) != DkResult_Success;
    if (busy && !g_ovl.gpu_busy_logged) {
        O2N_INFO("NVN: the game's last present (frame %lu) is still on the GPU after %lu ms, so "
                 "the screen cannot show the stall",
                 LU(w->presents), ms);
        g_ovl.gpu_busy_logged = true;
    }
    if (busy) {
        return;
    }
    NvnGuard guard;
    if (GUARD_TRY(&guard)) {
        g_ovl.failed = true;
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

/* Fences published on each queue so far. */
uint32_t g_nvn_sync_pub[NVN_MAX_QUEUES];

/* The fence just signalled for sync h on the queue of index qi: its semaphore
   and value become the sync's current pair and the pair before is kept
   (`before`). A sequence lock (point_seq odd while it is written) lets readers
   see a pair whole; last_number ties it to the queue's count, which goes up
   last. */
static void sync_publish(NvnSyncHost *h, uint32_t qi)
{
    volatile uint32_t *sem;
    uint32_t val;
    if (!o2n_dk_fence_semaphore(&h->fence, &sem, &val)) {
        sem = NULL;
        val = 0;
    }
    const uint32_t n = __atomic_load_n(&g_nvn_sync_pub[qi], __ATOMIC_RELAXED) + 1u;
    const uint32_t seq = h->point_seq; /* written here only */
#define PUT(field, v) __atomic_store_n(&h->field, (v), __ATOMIC_RELAXED)
    PUT(point_seq, seq + 1u);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    /* The pair until now, */
    PUT(before.sem, h->last.sem);
    PUT(before.value, h->last.value);
    PUT(before.queue, h->last.queue);
    /* and the new one. */
    PUT(last.sem, sem);
    PUT(last.value, val);
    PUT(last.queue, qi);
    PUT(last_number, n);
#undef PUT
    __atomic_store_n(&h->point_seq, seq + 2u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_sync_pub[qi], n, __ATOMIC_RELEASE);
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

/* gpu_sync_ahead (o2n/config.h). With the present gate some frames are never
   shown. The game's work on such a frame need not wait for the GPU to finish
   the shown one before it, so the gate's thread is let go early: if a[2] of
   the call marks the wait and the sync's newest fence comes from a shown
   frame (NvnSyncHost ahead), it is enough that the service thread has run the
   fence. It cannot run away: the fence of the frame that is not shown is
   waited for as usual, as is every fence once a shown frame submits, which
   leaves the GPU behind by one shown frame or less. The fences that were
   answered early are in g_sa_fence. Service calls that read what the GPU
   writes, or might free memory it uses, wait for them first; only those in
   sync_ahead_free do not. */
enum { SA_FENCES = 4 };
static uint32_t g_sa_n;
static DkFence g_sa_fence[SA_FENCES];
static uint32_t g_sync_ahead_mode;
static bool g_sync_ahead; /* in the frames now */
/* For the frame pacing summary: waits answered so, calls that then had to
   wait, and for how many ticks. */
static uint64_t g_sa_answers, g_sa_settles, g_sa_ticks;

/* gpu_sync_ahead */
void o2n_nvn_set_sync_ahead(uint32_t mode)
{
    g_sync_ahead_mode = mode;
    g_sync_ahead = mode == O2N_SYNC_AHEAD_ON;
}

/* Waits for all of g_sa_fence. */

static void sync_ahead_settle(void)
{
    const uint64_t t0 = armGetSystemTick();
    uint32_t late = 0;
    for (DkFence *f = g_sa_fence; f < g_sa_fence + g_sa_n; f++) {
        if (dkFenceWait(f, 0) != DkResult_Success) {
            late++;
            fence_settle(f);
        }
    }
    g_sa_n = 0;
    if (late) {
        g_sa_settles++;
        g_sa_ticks += armGetSystemTick() - t0;
    }
}

/* Calls that leave the GPU's earlier work alone: they only add work after it
   that touches no memory of it (an unshown frame's submit has its draws left
   out), or only compute. */
static bool sync_ahead_free(const NvnCall *c)
{
    return c->op == NC_QUEUE_FENCE || c->op == NC_QUEUE_WAIT || c->op == NC_SYNC_POLL ||
           c->op == NC_SYNC_FINI || c->op == NC_SAMPLER_DESC || c->op == NC_SHADER_SEEN ||
           (c->op == NC_SUBMIT && (c->a[2] & NVN_SUBMIT_UNSHOWN));
}

/* gpu_frame_ahead (NvnFrameAhead; docs/architecture.md, "Frame
   ahead"): the game has been told that its frame is done while the GPU still
   works on it. Until the fence passes, frame_ahead_settle holds up each call
   that would show the difference, by freeing or changing what that work uses
   or by reading its results. */
NvnFrameAhead g_nvn_fa;
static uint32_t g_fa_mode; /* the setting */

void o2n_nvn_set_frame_ahead(uint32_t mode)
{
    g_fa_mode = mode;
    __atomic_store_n(&g_nvn_fa.on, mode == O2N_FRAME_AHEAD_ON, __ATOMIC_RELAXED);
}

static bool tex_init_rekinds(const NvnCall *c);

/* Calls that need not wait for it. Submits, presents, fences and waits come
   after that work in queue order, and setting up or finalizing a texture
   leaves alone the images queued commands use (o2n/texkeep.h). */
static bool frame_ahead_free(const NvnCall *c)
{
    const uint32_t always = 1u << NC_SUBMIT | 1u << NC_PRESENT | 1u << NC_QUEUE_FENCE |
                            1u << NC_QUEUE_WAIT | 1u << NC_SYNC_POLL | 1u << NC_TEX_FINI |
                            1u << NC_SAMPLER_DESC | 1u << NC_RANGE;
    if (c->op < 32 && (always >> c->op & 1)) {
        return true;
    }
    switch (c->op) {
    case NC_TEX_INIT:
        /* Not so for a depth set-up that can give pages under the frame's
           draws another kind: rekind goes ahead without the GPU. */
        return !tex_init_rekinds(c);
    case NC_POOL_BLOCK:
        /* A new pool's block, or memory a new pool never wrote: nothing
           queued uses it. Not so a block that goes away (1). */
        return c->a[1] != 1;
    case NC_SYNC_FINI:
        /* The frame's own sync stays: another could take its slot and clear
           the fence before the settle reads it. */
        return c->a[0] != __atomic_load_n(&g_nvn_fa.pending, __ATOMIC_ACQUIRE);
    }
    return false;
}

#define NC_OPS 32 /* the service call ops counted one by one (stall report, summaries) */

/* Which calls made a frame settle, for the summary. */
static uint64_t g_fa_settle_op[NC_OPS];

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

/* Waits, for a call of kind op, until the GPU has passed the fence a game
   thread was answered early for. When the sync has been fenced again since,
   its word is looked at every 0.1 ms, not to wait for that newer fence.
   Without a word the sync's latest fence is waited for, which is never the
   earlier one. */
static void frame_ahead_settle(uint32_t op)
{
    const uint32_t slot = __atomic_exchange_n(&g_nvn_fa.pending, 0u, __ATOMIC_ACQ_REL);
    if (!slot || slot > NVN_MAX_SYNCS) {
        return;
    }
    NvnSyncHost *const h = &g_nvn.syncs[slot - 1];
    const FenceWord w = frame_ahead_word();
    if (w.sem ? fence_word_passed(&w) : dkFenceWait(&h->fence, 0) == DkResult_Success) {
        return;
    }
    const uint64_t start = armGetSystemTick(), most_ns = 4000000000ull;
    const bool newest = !w.sem || (__atomic_load_n(&h->last.sem, __ATOMIC_RELAXED) == w.sem &&
                                   __atomic_load_n(&h->last.value, __ATOMIC_RELAXED) == w.val);
    if (newest) {
        fence_settle(&h->fence);
    }
    while (!newest && !fence_word_passed(&w) &&
           armTicksToNs(armGetSystemTick() - start) < most_ns) {
        svcSleepThread(100000);
    }
    g_nvn_fa.settle_ticks += armGetSystemTick() - start;
    g_nvn_fa.settles++;
    if (op < NC_OPS) {
        g_fa_settle_op[op]++;
    }
}

/* Whether fences the game queued for the sync have not run yet. (A sync made
   again while one was queued counts one more run than queued: none.) */
static bool sync_fence_queued(const NvnSyncHost *s)
{
    const uint32_t posted = __atomic_load_n(&s->posted, __ATOMIC_ACQUIRE);
    return (int32_t)(posted - __atomic_load_n(&s->done, __ATOMIC_ACQUIRE)) > 0;
}

/* The wait on a fenced sync s, up to ns, as an NVN wait result. */
static uint32_t sync_fence_wait(NvnSyncHost *s, uint64_t ns)
{
    switch (dkFenceWait(&s->fence, (int64_t)ns)) {
    case DkResult_Success: return NVN_SYNC_ALREADY_SIGNALED;
    case DkResult_Timeout: return NVN_SYNC_TIMEOUT_EXPIRED;
    default:               return NVN_SYNC_FAILED;
    }
}

/* gpu_sync_ahead: s counts as signalled whether the GPU got there or not.
   Its fence is kept for later if it did not. */
static void sync_ahead_answer(NvnSyncHost *s)
{
    if (dkFenceWait(&s->fence, 0) == DkResult_Success) {
        return;
    }
    if (g_sa_n == SA_FENCES) {
        sync_ahead_settle(); /* makes room */
    }
    g_sa_answers++;
    g_sa_fence[g_sa_n++] = s->fence;
}

/* The state of sync `slot` as an NVN wait result, waiting up to ns. ahead: the
   wait may be answered before the GPU passed the fence (gpu_sync_ahead). */
static uint32_t sync_poll(uint32_t slot, uint64_t ns, bool ahead)
{
    if (!slot || slot > NVN_MAX_SYNCS) {
        return NVN_SYNC_FAILED;
    }
    NvnSyncHost *const s = &g_nvn.syncs[slot - 1];
    enum { UNFENCED, FENCED, SIGNALLED, PRESENT }; /* NvnSyncHost.state */
    switch (__atomic_load_n(&s->state, __ATOMIC_ACQUIRE)) {
    case UNFENCED:
        ONCE("NVN: the game waits for a sync it never fenced: it is told that the sync is "
             "signalled (what NVN does there was not verified)");
        return NVN_SYNC_ALREADY_SIGNALED;
    case SIGNALLED: /* for good */
        return NVN_SYNC_ALREADY_SIGNALED;
    case PRESENT:
        /* A window texture's (gpu_present_wait = game): passed once its
           present has run. Presents run on this thread, so there is nothing
           to wait for here; nvn.c waits on the game thread. */
        return present_has_run(__atomic_load_n(&s->present_at, __ATOMIC_RELAXED))
                   ? NVN_SYNC_ALREADY_SIGNALED
                   : NVN_SYNC_TIMEOUT_EXPIRED;
    }
    if (ahead && g_sync_ahead && __atomic_load_n(&s->ahead, __ATOMIC_ACQUIRE) &&
        !sync_fence_queued(s)) {
        sync_ahead_answer(s);
        return NVN_SYNC_ALREADY_SIGNALED;
    }
    return sync_fence_wait(s, ns);
}

/* --- device reset, after the boot self-test ---------------------------------------- */

static void stall_queue_fini(void);
static void texel_fini(void);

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

/* All shaders: their code, their own constants and the table over both. */
static void device_shaders_drop(void)
{
    sh_table_reset();
    while (g_ncode) {
        dkMemBlockDestroy(g_code[--g_ncode].mb);
    }
    g_code_cur = -1;
    while (g_c1_n) {
        dkMemBlockDestroy(g_c1[--g_c1_n]);
    }
    g_c1_used = 0;
    free(g_c1_map);
    g_c1_map = NULL;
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

/* Closes the device: the start-up self-test's, before the game makes its own.
   Every block and queue made on it goes, whatever keeps it, or the game would
   use freed memory. Fails, and changes nothing, while the game has a queue,
   window or pool. */
static uint32_t device_reset(void)
{
    if (!g_nvn.device_up) {
        return 0;
    }
    if (device_in_use()) {
        return k_fail;
    }
    g_ts_head = g_ts_tail = 0; /* reports not converted yet name the queues' fences */
    for (uint32_t i = 0; i < NVN_MAX_POOLS; i++) {
        g_nvn.pools[i].state = 0;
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
    lscr_fini();
    strip_fini();
    if (g_load.started) { /* a second device: the game is past its start */
        g_load.failed = true;
        __atomic_store_n(&g_o2n_gfx.starting, false, __ATOMIC_RELAXED);
        o2n_start_reads_end(false);
    }
    stall_queue_fini();
    texel_fini();
    o2n_up_fini();
    device_diag_drop();

    O2N_INFO("NVN: the deko3d device goes; deko3d errors while it was there: %u", g_dk_errors);
    dkDeviceDestroy(g_nvn.dev);
    g_nvn.dev = NULL;
    return 0;
}

/* --- the dispatcher ------------------------------------------------------------- */

static uint32_t service_call(NvnCall *c);

/* Per call kind (NC_*), service thread only: calls, calls at the last stall
   report, and time. */
static uint64_t g_nc_calls[NC_OPS], g_nc_seen[NC_OPS], g_nc_ns[NC_OPS];
/* For the frame pacing summary. Calls that queued work had to run before,
   by kind (0: whatever is not an NVN call); what o2n_nvn_serve_early answered
   (sync waits) and made (pool ranges, textures) ahead of queued work; and sync
   waits that let later work run first (sync_wait_defer). */
static uint64_t g_post_waited[NC_OPS], g_post_early, g_post_early_made, g_post_deferred;

static const char *const k_nc_names[NC_OPS] = {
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
_Static_assert(NC_SYNC_FINI < NC_OPS, "service call counters");
