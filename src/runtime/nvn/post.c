/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- figures of the game's waits (NvnFeedStat, gpu_frame_ahead) --------------- */

NvnWaited g_nvn_waited;
NvnFeedStat g_nvn_feed;
/* What all threads waited for each sync, in ticks: the sum so far, and what it
   was at the last look (o2n_nvn_feed_pick, status thread). */
static struct {
    uint64_t ticks, looked;
} g_sync_waited[NVN_MAX_SYNCS];
/* The sync the figures follow (1-based), and when the last wait for it
   returned; 0 again once a fence on it was counted. */
static uint32_t g_feed_slot;
static uint64_t g_feed_ret;
/* The window texture thread's last window wait: when it ended (0 once the
   thread's next fence wait was counted) and how long it was. Pairs of it
   and that fence wait: the last 8, logged when the game changes its present
   interval (NvnFeedStat.pair_bins has them all). */
static uint32_t g_ctl_n;
static uint64_t g_ctl_w[8], g_ctl_t[8];
static uint64_t g_win_dur, g_win_ret;

/* `slot` was waited for longest at this look. gpu_frame_ahead takes it for
   the game's frame sync, for good, if the look before said the same and the
   thread that waits for it is the one that takes the window textures. */
static void frame_sync_seen(uint32_t slot)
{
    const uint64_t waiter = __atomic_load_n(&g_nvn_feed.wait.tls, __ATOMIC_RELAXED);
    if (__atomic_load_n(&g_nvn_fa.slot, __ATOMIC_RELAXED) ||
        __atomic_load_n(&g_feed_slot, __ATOMIC_RELAXED) != slot || !waiter ||
        __atomic_load_n(&g_nvn_feed.window.tls, __ATOMIC_RELAXED) != waiter) {
        return;
    }
    if (__atomic_load_n(&g_nvn.syncs[slot - 1].used, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&g_nvn_fa.slot, slot, __ATOMIC_RELAXED);
    }
}

/* The sync waited for longest since the last call (1-based, 0: none was),
   and how long. The figures follow it from here on. */
uint32_t o2n_nvn_feed_pick(uint64_t *ticks)
{
    uint32_t longest = 0;
    *ticks = 0;
    for (uint32_t slot = 1; slot <= NVN_MAX_SYNCS; slot++) {
        __auto_type sync = &g_sync_waited[slot - 1];
        const uint64_t before = sync->looked;
        sync->looked = __atomic_load_n(&sync->ticks, __ATOMIC_RELAXED);
        if (sync->looked - before > *ticks) {
            *ticks = sync->looked - before;
            longest = slot;
        }
    }
    if (longest) {
        frame_sync_seen(longest);
        __atomic_store_n(&g_feed_slot, longest, __ATOMIC_RELAXED);
    }
    return longest;
}

NvnTimestamps g_nvn_ts;
bool g_nvn_present_game;
/* gpu_present_wait = game: the TLS address of the thread that took the newest
   window texture, and the number of the present that frees that texture. What
   the thread queues before that present is held back in the replay
   (NvnPostEntry.need): some games never wait for the texture's sync, and
   would draw into a picture that is yet to be shown. */
static uint32_t g_acq_need;
static uint64_t g_acq_tls;

void o2n_nvn_set_present_wait(bool by_game)
{
    g_nvn_present_game = by_game;
}

/* --- calls to the service thread ---------------------------------------------- */

/* A game thread waited `ticks` for call op: for the GPU or the display, or
   else for the service itself. */
static void rpc_waited(uint32_t op, uint64_t ticks)
{
    uint32_t why;
    switch (op) {
    case NC_SYNC_POLL:
    case NC_QUEUE_FINISH:
    case NC_PRESENT:
        why = 0;
        break;
    default:
        why = 1;
        break;
    }
    __atomic_fetch_add(&g_nvn_waited.ticks[why], ticks, __ATOMIC_RELAXED);
    uint64_t longest = __atomic_load_n(&g_nvn_waited.longest, __ATOMIC_RELAXED);
    while (ticks > longest &&
           !__atomic_compare_exchange_n(&g_nvn_waited.longest, &longest, ticks, true,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
        /* another thread changed it: longest is its value now */
    }
}

static void slow_call_log(uint32_t op, uint64_t ms)
{
    u64 self = 0;
    svcGetThreadId(&self, CUR_THREAD_HANDLE);
    O2N_INFO("NVN: about the slow service call above: thread %lu had asked for NC_* number %u "
             "(%lu ms)",
             (unsigned long)self, op, (unsigned long)ms);
}

/* Runs c on the service thread, after everything queued before it, and
   waits for the answer. */
static uint32_t rpc(NvnCall *c)
{
    enum { SLOW_MS = 100, SLOW_LINES = 32 };
    static uint32_t slow_lines;
    const uint32_t op = c->op; /* the caller's object, but the service thread writes to it */
    const uint64_t start = armGetSystemTick();
    const uint32_t untaken = o2n_gfx_run(o2n_nvn_service, c, NVN_RPC_MS);
    const uint64_t took = armGetSystemTick() - start;
    rpc_waited(op, took);
    if (untaken) {
        /* The service thread never answered, so this is the answer. */
        O2N_ERR("NVN: the service thread did not take call %u: 0x%x", c->op, untaken);
        c->result = untaken;
    }
    /* gfx has written its own line about a slow call by now; this one names
       the call. */
    const uint64_t ms = armTicksToNs(took) / 1000000ull;
    if (ms >= SLOW_MS && __atomic_fetch_add(&slow_lines, 1, __ATOMIC_RELAXED) < SLOW_LINES) {
        slow_call_log(op, ms);
    }
    return c->result;
}

/* --- calls that are queued instead (NvnPost) ----------------------------------- */

NvnPost g_nvn_post;

bool o2n_nvn_post_busy(void)
{
    const NvnPost *q = &g_nvn_post;
    uint32_t done = __atomic_load_n(&q->tail, __ATOMIC_ACQUIRE);
    return done != __atomic_load_n(&q->head, __ATOMIC_ACQUIRE);
}

/* A lock on the kernel's address arbiter: 0 free, 1 held, 2 held with
   threads that may be asleep on it. */
static void post_lock(uint32_t *l)
{
    uint32_t seen = 0;
    if (__atomic_compare_exchange_n(l, &seen, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        return;
    }
    while (__atomic_exchange_n(l, 2, __ATOMIC_ACQUIRE) != 0) {
        /* Sleeps only while the word is still 2. */
        svcWaitForAddress(l, ArbitrationType_WaitIfEqual, 2, -1);
    }
}

/* Frees l and wakes one of the threads that may sleep on it. */
static void post_unlock(uint32_t *l)
{
    uint32_t was = __atomic_exchange_n(l, 0, __ATOMIC_RELEASE);
    if (was == 2) {
        svcSignalToAddress(l, SignalType_Signal, 0, 1);
    }
}

/* Takes len entries of the copy ring NvnPost.ctl from position *pos on and
   returns where they start. They never wrap: the end of the ring is skipped
   if they do not fit there. Positions count on past the ring's size. */
static uint32_t ring_take(uint32_t *pos, uint32_t len)
{
    uint32_t left = NVN_POST_CTL - *pos % NVN_POST_CTL;
    uint32_t at = len > left ? *pos + left : *pos;
    *pos = at + len;
    return at;
}

/* Where the submit that is being queued goes in the ring: its list of handles
   (0), then its lists (from 1 on). The queue's lock guards it. Not on the
   stack, which is a thread's of the game. */
static uint32_t g_post_at[1 + NVN_POST_HANDLES];

/* Lays out a submit of n lists of len[] entries from ring position pos on, in
   g_post_at. Returns the ring's head after it. Lock held. */
static uint32_t ring_plan(uint32_t pos, const uint32_t *len, uint32_t n)
{
    uint32_t *at = g_post_at;
    if (n) {
        *at++ = ring_take(&pos, n);
    }
    while (n--) {
        *at++ = ring_take(&pos, *len++);
    }
    return pos;
}

/* The entries each list of a submit needs in the ring, its end entry
   included. 0 if all can be copied, else why not: the error of
   o2n_nvn_cmd_pieces, or 1 for too many handles. */
static int32_t post_measure(const uint64_t *h, uint32_t n, uint32_t *len)
{
    if (n > NVN_POST_HANDLES) {
        return 1;
    }
    for (uint32_t i = 0; i < n; i++) {
        int32_t pieces = o2n_nvn_cmd_pieces(h[i], NVN_POST_CTL / 2);
        if (pieces < 0) {
            return pieces;
        }
        len[i] = (uint32_t)pieces + 1;
        if ((uint32_t)pieces > __atomic_load_n(&g_nvn_post.stat.longest, __ATOMIC_RELAXED)) {
            __atomic_store_n(&g_nvn_post.stat.longest, (uint32_t)pieces, __ATOMIC_RELAXED);
        }
    }
    return 0;
}

/* The service thread has to take this submit from the game's own memory: for
   the counters and the log. why: what post_measure said. */
static void post_unfit(NvnPost *q, int32_t why, uint32_t n)
{
    const char *reason = "a list does not read as one";
    uint64_t *count = &q->stat.broken;
    if (why == -2) {
        reason = "a list is too long to copy";
        count = &q->stat.too_long;
    } else if (why == 1) {
        reason = "more than the queue holds";
    }
    __atomic_add_fetch(&q->stat.not_queued, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(count, 1, __ATOMIC_RELAXED);
    NOTE_ONCE("NVN: the game waits while a submit of %u command buffers is taken in: %s", n,
              reason);
}

/* Takes the queue's lock at a moment when an entry and the ring have room for
   n lists of len[] entries, and plans where those go (ring_plan). *end: the
   ring's head after them. False, without the lock: there will be no room. */
static bool post_enter(NvnPost *q, const uint32_t *len, uint32_t n, uint32_t *end)
{
    for (;;) {
        post_lock(&q->lock);
        *end = ring_plan(q->ctl_head, len, n);
        const uint32_t need = *end - q->ctl_head;
        const bool possible = need <= NVN_POST_CTL;
        if (possible &&
            q->head - __atomic_load_n(&q->tail, __ATOMIC_ACQUIRE) < NVN_POST_SLOTS &&
            *end - __atomic_load_n(&q->ctl_tail, __ATOMIC_ACQUIRE) <= NVN_POST_CTL) {
            return true;
        }
        post_unlock(&q->lock);
        if (!possible) {
            __atomic_add_fetch(&q->stat.not_queued, 1, __ATOMIC_RELAXED);
            __atomic_add_fetch(&q->stat.no_room, 1, __ATOMIC_RELAXED);
            NOTE_ONCE("NVN: the game waits for a submit of %u command buffers: %u control entries "
                      "are more than the copy ring has room for (%u)",
                      n, need, NVN_POST_CTL);
            return false;
        }
        /* The service thread is a whole queue behind. It gets time to catch
           up, unless it is stuck and never will. */
        if (o2n_gfx_stuck()) {
            return false;
        }
        __atomic_add_fetch(&q->stat.full_waits, 1, __ATOMIC_RELAXED);
        o2n_gfx_kick();
        svcSleepThread(200000);
    }
}

/* Copies the n lists of a submit to their places in the ring; the copied list
   of handles, which name the copies. Lock held. */
static const uint64_t *post_copy(NvnPost *q, const uint64_t *h, uint32_t n, const uint32_t *len)
{
    uint64_t *handles = &q->ctl[g_post_at[0] % NVN_POST_CTL];
    for (uint32_t i = 0; i < n; i++) {
        uint64_t *list = &q->ctl[g_post_at[i + 1] % NVN_POST_CTL];
        o2n_nvn_cmd_flatten(h[i], list, (int32_t)len[i] - 1);
        handles[i] = (uint64_t)(uintptr_t)list;
    }
    return handles;
}

/* The present that has to run before what this thread queues now, 0: none.
   Only for the thread that took the newest window texture, and until the
   present that frees that texture has run (gpu_present_wait). */
static uint32_t post_need(const NvnPost *q)
{
    if (!g_nvn_present_game || tls_self() != __atomic_load_n(&g_acq_tls, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    const uint32_t need = __atomic_load_n(&g_acq_need, __ATOMIC_ACQUIRE);
    const uint32_t run = __atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE);
    return (int32_t)(run - need) < 0 ? need : 0;
}

/* A present of texture tex of window win (1-based) is about to be queued:
   gives it its number, which is also that of the texture's last present. */
static void post_present(NvnPost *q, uint64_t win, uint32_t tex)
{
    const uint32_t number = __atomic_add_fetch(&q->presents_posted, 1, __ATOMIC_RELEASE);
    const uint32_t waiting = number - __atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&q->stat.presents_most, __ATOMIC_RELAXED) < waiting) {
        __atomic_store_n(&q->stat.presents_most, waiting, __ATOMIC_RELAXED);
    }
    if (win - 1 < NVN_MAX_WINDOWS && tex < NVN_WINDOW_TEXTURES) {
        __atomic_store_n(&g_nvn.wins[win - 1].present_seq[tex], number, __ATOMIC_RELEASE);
    }
}

/* Queues c for the service thread, which it wakes, without waiting for it.
   False if queueing is off or c cannot be queued: the caller then uses rpc,
   which keeps the order, as it runs all that is queued first.
   A submit brings n handles. The game may use its control memory again at
   once, so the handles and the lists they name are copied into the ring; a
   submit with a list that does not read, or that is too large to copy, is
   not queued, and the game's memory holds while rpc waits.
   kind: 0 submit, 1 fence, 2 queue wait, 3 present, 4 texture or sync
   finalize. */
static bool post(const NvnCall *c, const uint64_t *h, uint32_t n, uint32_t kind)
{
    NvnPost *q = &g_nvn_post;
    uint32_t len[NVN_POST_HANDLES], end;
    const int32_t unfit = post_measure(h, n, len);
    if (!__atomic_load_n(&q->on, __ATOMIC_ACQUIRE)) {
        return false;
    }
    if (unfit) {
        post_unfit(q, unfit, n);
        return false;
    }
    if (o2n_gfx_stuck()) {
        __atomic_add_fetch(&q->stat.not_queued, 1, __ATOMIC_RELAXED);
        return false;
    }
    if (!post_enter(q, len, n, &end)) {
        return false;
    }

    /* Under the lock: the entry, then the counts others wait on, and last the
       head, with which the service thread may take the entry. */
    NvnPostEntry *entry = &q->e[q->head % NVN_POST_SLOTS];
    entry->c = *c;
    entry->handles = n ? post_copy(q, h, n, len) : NULL;
    entry->ctl_end = q->ctl_head = end;
    entry->need = post_need(q);
    switch (c->op) {
    case NC_QUEUE_FENCE:
        __atomic_add_fetch(&g_nvn.syncs[(uint32_t)c->a[1] - 1].posted, 1, __ATOMIC_RELEASE);
        break;
    case NC_PRESENT:
        post_present(q, c->a[1], (uint32_t)c->a[2]);
        break;
    default:
        break;
    }
    __atomic_store_n(&q->head, q->head + 1, __ATOMIC_RELEASE);
    q->stat.queued[kind]++;
    post_unlock(&q->lock);
    o2n_gfx_kick();
    return true;
}

/* Whether as many presents are queued and not run as may be. *run: how many
   have run. No if the service thread is stuck: waiting would not help. */
static bool presents_full(const NvnPost *q, uint32_t *run)
{
    *run = __atomic_load_n(&q->presents_run, __ATOMIC_ACQUIRE);
    const uint32_t ahead = __atomic_load_n(&q->presents_posted, __ATOMIC_ACQUIRE) - *run;
    return ahead >= NVN_POST_PRESENTS_AHEAD && !o2n_gfx_stuck();
}

/* Before a present is queued: waits until fewer than NVN_POST_PRESENTS_AHEAD
   presents are queued and not run. Counts as waiting for the display. */
static void present_room(void)
{
    NvnPost *q = &g_nvn_post;
    uint32_t run;
    if (!__atomic_load_n(&q->on, __ATOMIC_ACQUIRE) || !presents_full(q, &run)) {
        return;
    }
    const uint64_t start = armGetSystemTick();
    __atomic_add_fetch(&q->stat.present_waits, 1, __ATOMIC_RELAXED);
    do {
        o2n_gfx_kick();
        svcWaitForAddress(&q->presents_run, ArbitrationType_WaitIfEqual, (s32)run, 100000000ll);
    } while (presents_full(q, &run));
    __atomic_fetch_add(&g_nvn_waited.ticks[0], armGetSystemTick() - start, __ATOMIC_RELAXED);
}

static void ensure_device(void)
{
    if (!__atomic_load_n(&g_nvn.device_up, __ATOMIC_ACQUIRE)) {
        NvnCall c = {.op = NC_DEVICE, .a = {g_nvn.origin, g_nvn.depth}};
        rpc(&c);
    }
}

/* Claims a free record of a host table: n records, stride bytes apart, whose
   uint32_t `used` is at *used in the first. Its 1-based slot, 0: all taken. */
static uint32_t take_slot(uint32_t *used, size_t stride, uint32_t n)
{
    uint8_t *at = (uint8_t *)used;
    uint32_t slot = 0;
    o2n_spin_lock(&g_nvn.lock);
    for (uint32_t i = 1; i <= n && !slot; i++, at += stride) {
        if (!*(uint32_t *)at) {
            *(uint32_t *)at = 1;
            slot = i;
        }
    }
    o2n_spin_unlock(&g_nvn.lock);
    return slot;
}
