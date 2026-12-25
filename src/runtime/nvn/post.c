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

/* The sync whose waits and fences g_nvn_feed counts. */
static struct {
    uint32_t slot;       /* 0: none */
    uint64_t wait_ended; /* the last wait for it; 0 once the fence after it was counted */
} g_followed;

/* The thread that takes the window textures: its last wait for one, and the
   last pairs of such a wait and its next fence wait. They are logged when the
   game changes its present interval; NvnFeedStat.pair_bins has them all. Only
   that thread uses this. */
static struct {
    uint64_t took, ended; /* the wait; ended is 0 once it is in a pair */
    uint32_t pairs;       /* so far; pair n is in last[n % 8] */
    struct {
        uint64_t took, between; /* from its end to that of the fence wait */
    } last[8];
} g_window_wait;

/* Raises a figure to v, if it is lower. */
static void raise_figure(uint64_t *most, uint64_t v)
{
    uint64_t is = __atomic_load_n(most, __ATOMIC_RELAXED);
    while (is < v &&
           !__atomic_compare_exchange_n(most, &is, v, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
}

/* `slot` was waited for longest at this look. gpu_frame_ahead takes it for
   the game's frame sync, for good, if the look before said the same and the
   thread that waits for it is the one that takes the window textures. */
static void frame_sync_seen(uint32_t slot)
{
    const uint64_t waiter = __atomic_load_n(&g_nvn_feed.wait.tls, __ATOMIC_RELAXED);
    if (__atomic_load_n(&g_nvn_fa.slot, __ATOMIC_RELAXED) ||
        __atomic_load_n(&g_followed.slot, __ATOMIC_RELAXED) != slot || !waiter ||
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
        __atomic_store_n(&g_followed.slot, longest, __ATOMIC_RELAXED);
    }
    return longest;
}

NvnTimestamps g_nvn_ts;
bool g_nvn_present_game;

void o2n_nvn_set_present_wait(bool by_game)
{
    g_nvn_present_game = by_game;
}

/* gpu_present_wait = game: the newest window texture that a present has yet to
   free. What its thread queues before that present is held back in the replay
   (NvnPostEntry.need): some games never wait for the texture's sync, and
   would draw into a picture that is yet to be shown. */
static struct {
    uint32_t present; /* its number */
    uint64_t tls;     /* the thread's */
} g_taken;

/* The thread that calls this took it. */
static void taken_note(uint32_t present)
{
    __atomic_store_n(&g_taken.present, present, __ATOMIC_RELEASE);
    __atomic_store_n(&g_taken.tls, tls_self(), __ATOMIC_RELEASE); /* last: see taken_here */
}

/* Whether this thread took it. *present: the present that frees it; a thread
   that finds itself finds the number it wrote before. */
static bool taken_here(uint32_t *present)
{
    if (__atomic_load_n(&g_taken.tls, __ATOMIC_ACQUIRE) != tls_self()) {
        return false;
    }
    *present = __atomic_load_n(&g_taken.present, __ATOMIC_ACQUIRE);
    return true;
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
    raise_figure(&g_nvn_waited.longest, ticks);
}

/* gfx has written its own line about a slow call by now; this one names the
   call. */
static void slow_call_log(uint32_t op, uint64_t ticks)
{
    enum { SLOW_MS = 100, LINES = 32 };
    static uint32_t lines;
    const uint64_t ms = armTicksToNs(ticks) / 1000000ull;
    if (ms < SLOW_MS || __atomic_fetch_add(&lines, 1, __ATOMIC_RELAXED) >= LINES) {
        return;
    }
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
    slow_call_log(op, took);
    return c->result;
}

/* --- calls that are queued instead (NvnPost) ----------------------------------- */

NvnPost g_nvn_post;

/* The tail first: the other way round, what comes in between could be missed. */
bool o2n_nvn_post_busy(void)
{
    const uint32_t run = __atomic_load_n(&g_nvn_post.tail, __ATOMIC_ACQUIRE);
    return __atomic_load_n(&g_nvn_post.head, __ATOMIC_ACQUIRE) != run;
}

/* A lock on the kernel's address arbiter. Its holder copies whole lists, and
   the threads that wait may have a higher priority: they have to sleep. */
enum {
    LOCK_FREE,
    LOCK_HELD,
    LOCK_AWAITED /* held, and threads may be asleep on it */
};

static void post_lock(uint32_t *l)
{
    uint32_t was = LOCK_FREE;
    if (__atomic_compare_exchange_n(l, &was, LOCK_HELD, false, __ATOMIC_ACQUIRE,
                                    __ATOMIC_RELAXED)) {
        return;
    }
    /* Who had to wait cannot tell whether others still do, so it holds the
       lock as awaited: at worst that wakes nobody. */
    for (;;) {
        was = __atomic_exchange_n(l, LOCK_AWAITED, __ATOMIC_ACQUIRE);
        if (was == LOCK_FREE) {
            return;
        }
        svcWaitForAddress(l, ArbitrationType_WaitIfEqual, LOCK_AWAITED, -1);
    }
}

static void post_unlock(uint32_t *l)
{
    if (__atomic_exchange_n(l, LOCK_FREE, __ATOMIC_RELEASE) == LOCK_AWAITED) {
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

/* The queue is full: the service thread is a whole queue behind and gets some
   time. Without the lock. False: it is stuck and will not catch up. */
static bool post_full_pause(NvnPost *q)
{
    enum { PAUSE_NS = 200000 }; /* a call takes it some 10 to some 100 us */
    if (o2n_gfx_stuck()) {
        return false;
    }
    __atomic_add_fetch(&q->stat.full_waits, 1, __ATOMIC_RELAXED);
    o2n_gfx_kick();
    svcSleepThread(PAUSE_NS);
    return true;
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
        if (!post_full_pause(q)) {
            return false;
        }
    }
}

/* Copies the n lists of a submit to their places in the ring; the copied list
   of handles, which name the copies, or NULL without lists. Lock held. */
static const uint64_t *post_copy(NvnPost *q, const uint64_t *h, uint32_t n, const uint32_t *len)
{
    if (!n) {
        return NULL;
    }
    uint64_t *const handles = &q->ctl[g_post_at[0] % NVN_POST_CTL];
    const uint32_t *at = g_post_at + 1;
    for (uint64_t *to = handles; to < handles + n; to++, at++, len++) {
        uint64_t *const list = &q->ctl[*at % NVN_POST_CTL];
        o2n_nvn_cmd_flatten(*h++, list, (int32_t)*len - 1);
        *to = (uint64_t)(uintptr_t)list;
    }
    return handles;
}

/* The present that has to run before what this thread queues now, 0: none.
   Only until it has run (gpu_present_wait). */
static uint32_t post_need(const NvnPost *q)
{
    uint32_t need;
    if (!g_nvn_present_game || !taken_here(&need)) {
        return 0;
    }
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
    entry->handles = post_copy(q, h, n, len);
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
    o2n_gfx_kick(); /* not before: the service thread would run into the lock */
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
        /* Not for good, should a wake get lost. */
        enum { SLEEP_NS = 100000000 };
        o2n_gfx_kick();
        svcWaitForAddress(&q->presents_run, ArbitrationType_WaitIfEqual, (s32)run, SLEEP_NS);
    } while (presents_full(q, &run));
    __atomic_fetch_add(&g_nvn_waited.ticks[0], armGetSystemTick() - start, __ATOMIC_RELAXED);
}

/* Has the service thread make the deko3d device, if there is none yet, with
   the modes the game set by now. If that fails, so does what needs it. */
static void ensure_device(void)
{
    if (__atomic_load_n(&g_nvn.device_up, __ATOMIC_ACQUIRE)) {
        return;
    }
    rpc(&(NvnCall){.op = NC_DEVICE, .a = {g_nvn.origin, g_nvn.depth}});
}

/* The host tables whose records are taken and given back: each record begins
   with its `used` word. */
#define USED_FIRST(type) _Static_assert(offsetof(type, used) == 0, #type " begins with used")
USED_FIRST(NvnPoolHost);
USED_FIRST(NvnQueueHost);
USED_FIRST(NvnSyncHost);
USED_FIRST(NvnWinHost);
#undef USED_FIRST

/* Takes the first free one of n records of `size` bytes: its slot, 0 if all
   are taken. */
static uint32_t take_slot(void *table, size_t size, uint32_t n)
{
    uint8_t *record = table;
    uint32_t slot = 1;
    o2n_spin_lock(&g_nvn.lock);
    while (slot <= n && *(const uint32_t *)record) {
        record += size;
        slot++;
    }
    if (slot > n) {
        slot = 0;
    } else {
        *(uint32_t *)record = 1;
    }
    o2n_spin_unlock(&g_nvn.lock);
    return slot;
}
