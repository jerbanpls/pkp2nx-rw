/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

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
/* The shaders already logged: before a draw, before a dispatch. */
#define CO_KEYS 16u
static uint64_t g_co_key[CO_KEYS], g_co_cskey[CO_KEYS];
static uint32_t g_co_nkey, g_co_ncskey;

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

/* q draws, with that vertex shader, and that ends its open stretch. Each of
   the stretch's shaders is logged once. */
static void compute_drawn_over(NvnQueueHost *q, uint64_t vs)
{
    q->compute.open = false; /* compute_gap reads the bits only */
    const uint32_t gap = compute_gap(q);
    g_sum.compute.drawn_over[gap]++;
    for (uint32_t j = 0; j < q->compute.nkeys; j++) {
        const uint64_t key = q->compute.keys[j];
        if (key_note(g_co_key, &g_co_nkey, CO_KEYS, key)) {
            O2N_INFO_LONG("NVN: queue %u: compute shader %016lx is followed by a draw (vertex "
                          "shader %016lx) with %s in between; it is number %u of the %u shaders "
                          "since the last barrier that waited for compute work (line %u of at "
                          "most %u about such shaders)",
                          queue_index(q) + 1, LU(key), LU(vs), k_co_gap[gap], j + 1,
                          (unsigned)q->compute.nkeys, g_co_nkey, CO_KEYS);
        }
    }
}

/* q dispatches compute shader key into an open stretch: the two may overlap.
   Logged once with the shader before it. */
static void compute_overlaps(const NvnQueueHost *q, uint64_t key)
{
    g_sum.compute.overlaps++;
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

/* Before each draw and dispatch: most find no compute work open. draw_ready has
   looked up the programs by now, so key_vs is the vertex shader of this draw. */
static inline void compute_before_draw(NvnQueueHost *q)
{
    if (q->compute.open) {
        compute_drawn_over(q, q->rs.prog.key_vs);
    }
}

static inline void compute_before_dispatch(const NvnQueueHost *q, uint64_t key)
{
    if (q->compute.open) {
        compute_overlaps(q, key);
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
    if (q->compute.open) {
        q->compute.open = false;
        dkCmdBufBarrier(q->cb, DkBarrier_Primitives, 0);
    }
}

/* --- options for the GPU ------------------------------------------------------- */

/* gpu_serialize (o2n_nvn_set_serialize): finds out whether a hang depends on
   the replay getting ahead of the GPU, by making the service thread wait. */
enum {
    SERIAL_OFF,
    SERIAL_LISTS,  /* when a list has been sent */
    SERIAL_CALLS,  /* when a queued call other than queue work comes up and lists were sent
                      after the previous wait (serialize_wait) */
    SERIAL_OTHERS, /* when a list is about to go out, for the other queues, so that the GPU has
                      work of one queue at a time */
    SERIAL_KICKS,  /* the same, but where the other queue has sent nothing new, it is given a
                      fence without a wait: the GPU still changes queues, and the replay does not
                      stop */
    SERIAL_OWN,    /* when a list is about to go out, for its own queue, so that the GPU has one
                      list of each queue at a time */
};
static struct {
    uint32_t mode;
    bool lists_sent;    /* since the last wait for all queues */
    struct {
        uint64_t ticks, n;
    } waits[2];         /* [1] for queues that got work since the one before, [0] the others */
    uint64_t passed_by; /* queues it could not wait for */
    /* SERIAL_KICKS: the fence each idle queue was given last. The next is
       sent once the GPU is past it. */
    struct {
        DkFence fence;
        bool given;
    } kick[NVN_MAX_QUEUES];
} g_serial;

BOOT_OPTION(o2n_nvn_set_serialize, uint32_t, g_serial.mode)

/* gpu_zcull: which game queues get a zcull context. In deko3d each has its
   own context over one shared zcull region, which the GPU saves and restores
   whenever it changes queues (one waits for an event of another). */
enum { ZCULL_ALL, ZCULL_MAIN, ZCULL_NONE };
static uint32_t g_zcull;

BOOT_OPTION(o2n_nvn_set_zcull, uint32_t, g_zcull)

/* gpu_target_barrier, the barriers it added and how many of them the last
   summary had. */
static AltOption g_target_barrier = {.on = true};
static uint64_t g_tb_added, g_tb_logged;

void o2n_nvn_set_target_barrier(uint32_t mode)
{
    g_target_barrier = alt_option(mode, O2N_TARGET_BARRIER_OFF);
}

/* gpu_barrier_l2 (o2n/config.h): barrier_caches. */
static AltOption g_barrier_l2;

void o2n_nvn_set_barrier_l2(uint32_t mode)
{
    g_barrier_l2 = alt_option(mode, O2N_BARRIER_L2_OFF);
}

/* gpu_l2_wait: where a SetReference goes before deko3d's L2 flush. The
   Switch 1 driver has SetReference ahead of its L2 flush and none at a queue
   flush; deko3d has none ahead of it and one behind every flush.
   DkBarrier_Full is the barrier that puts one first. */
enum {
    L2_WAIT_IN_LIST = 1, /* flushes in a list: the game's barriers and ours */
    L2_WAIT_AT_END = 2,  /* the end of lists, and fences sent alone */
};
static uint32_t g_l2_wait;

BOOT_OPTION(o2n_nvn_set_l2_wait, uint32_t, g_l2_wait)

/* A barrier of the runtime's own that invalidates the L2 and those caches. */
static void l2_barrier(DkCmdBuf cb, uint32_t caches)
{
    dkCmdBufBarrier(cb, g_l2_wait & L2_WAIT_IN_LIST ? DkBarrier_Full : DkBarrier_None,
                    DkInvalidateFlags_L2Cache | caches);
}

/* async_submit: from here on queue work goes through the post thread. */
void o2n_nvn_set_async_submit(bool async)
{
    __atomic_store_n(&g_nvn_post.on, async, __ATOMIC_RELEASE);
}

/* --- gpu_serialize's waits */

/* q got work outside a list (a fence, wait or present): the next wait of
   gpu_serialize is for that, too. */
static inline void queue_got_work(const NvnQueueHost *q)
{
    g_rings[queue_index(q)].sent = true;
}

/* Sends the fences and waits a queue holds back. Not on a failed queue,
   where deko3d reports the flush itself as an error. */
static void queue_flush(const NvnQueueHost *q)
{
    if (!dkQueueIsInErrorState(q->q)) {
        dkQueueFlush(q->q);
        queue_got_work(q);
    }
}

/* SERIAL_KICKS, for a queue that got no work since its last wait: a fence
   with a cache flush, but no wait for it. False: the one before is still on
   its way, and does. */
static bool serialize_kick(uint32_t i, DkQueue dq)
{
    DkFence *const f = &g_serial.kick[i].fence;
    if (g_serial.kick[i].given && dkFenceWait(f, 0) != DkResult_Success) {
        return false;
    }
    g_serial.kick[i].given = true;
    dkQueueSignalFence(dq, f, true);
    dkQueueFlush(dq);
    return true;
}

/* Whether a wait for the queue comes to an end by itself. */
static bool queue_can_idle(uint32_t i)
{
    return !event_ahead(&g_rings[i]) && !dkQueueIsInErrorState(g_nvn.queues[i].q);
}

/* gpu_serialize's wait for one game queue. Each is a fence with a cache
   flush, a driver call and the wait itself, and queues that got no work
   since the last one need it too: without it the GPU hang can come back. */
static void serialize_queue(uint32_t i)
{
    const DkQueue dq = g_nvn.queues[i].q;
    if (!dq) {
        return;
    }
    if (!queue_can_idle(i)) {
        g_serial.passed_by++;
        return;
    }
    const uint64_t begun = armGetSystemTick();
    const bool worked = g_rings[i].sent;
    if (worked || g_serial.mode != SERIAL_KICKS) {
        dkQueueWaitIdle(dq);
    } else if (!serialize_kick(i, dq)) {
        g_serial.passed_by++;
        return;
    }
    g_rings[i].sent = false;
    g_serial.waits[worked].ticks += armGetSystemTick() - begun;
    g_serial.waits[worked].n++;
}

/* Waits for all queues but qi (none: NVN_MAX_QUEUES). */
static void serialize_others(uint32_t qi)
{
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        if (i != qi) {
            serialize_queue(i);
        }
    }
}

/* SERIAL_CALLS, before such a call. */
static void serialize_wait(void)
{
    serialize_others(NVN_MAX_QUEUES);
    g_serial.lists_sent = false;
}

/* Before a list of queue qi goes out. */
static void serialize_before(uint32_t qi)
{
    switch (g_serial.mode) {
    case SERIAL_OTHERS:
    case SERIAL_KICKS:
        serialize_others(qi);
        break;
    case SERIAL_OWN:
        if (g_rings[qi].sent) {
            serialize_queue(qi);
        }
        break;
    }
}

/* --- the end of a list ----------------------------------------------------------- */

/* Lists given to the GPU: the ticks that took (deko3d's submit and flush may
   wait for its own fences) and their number. NC_SUBMIT's share in the frame
   trace. */
static struct {
    uint64_t ticks, n;
} g_handed_over;

/* Fences for the slices of the open list from the i-th on; signalling one
   can itself take another slice, which then gets one too. Returns how many
   slices have one. */
static uint32_t slices_fence(NvnQueueHost *q, QueueRing *r, uint32_t i)
{
    for (; i < r->ntouched; i++) {
        RingSlice *const s = list_slice(r, i);
        dkCmdBufSignalFence(q->cb, &s->fence, false);
        s->fenced = s->in_use = true;
    }
    return i;
}

/* Clears the open list's progress entry for its report. Not when the list
   that had it before has not reported yet: that report may still come, and
   would pass for this one's. */
static bool report_open(QueueRing *r)
{
    const uint32_t k = r->seq % PROG_N;
    volatile ProgSlot *const slot = r->reports.cpu ? (volatile ProgSlot *)r->reports.cpu + k : NULL;
    const bool free = slot && (r->seq < PROG_N || slot->ts);
    r->lists[k].reports = false; /* until the entry is clear */
    if (free) {
        slot->value = 0;
        slot->ts = 0;
        /* The CPU's zeros have to be there before the GPU's report. The GPU
           is not one of the cores that a dmb is for. */
        __asm__ volatile("dsb st" ::: "memory");
        r->lists[k].reports = true;
    }
    return free;
}

/* Marks the queue if deko3d has it in its error state, which it never leaves.
   The first of all queues is logged. */
static void queue_error_check(NvnQueueHost *q)
{
    if (!q->in_error) {
        if (!dkQueueIsInErrorState(q->q)) {
            return;
        }
        __atomic_store_n(&q->in_error, 1, __ATOMIC_RELEASE);
    }
    ONCE("NVN: a GPU fault put deko3d queue %u into its error state, seen at submit %lu; by "
         "then: %lu draws, %u deko3d errors",
         queue_index(q) + 1, LU(q->submits), LU(q->draws), g_dk_errors);
}

/* Fences for the parts of the compute constant ring the open list wrote:
   cs_part_wait waits for them. */
static void cs_parts_fence(NvnQueueHost *q)
{
    const uint32_t qi = queue_index(q);
    for (uint32_t part = 0; part < C0_RING_PARTS; part++) {
        if (g_cs_state[part][qi] & 1) {
            g_cs_state[part][qi] = 2;
            dkCmdBufSignalFence(q->cb, &g_cs_fence[part][qi], false);
        }
    }
}

/* Ends q's open list. The order at its end matters: the waits for its work,
   the fences of what the list used (they free it for reuse), and last the
   progress report, which covers all of that. *last: the newest slice fence in
   it, or NULL. */
static DkCmdList list_end(NvnQueueHost *q, QueueRing *r, DkFence **last)
{
    const uint32_t number = r->seq, entry = number % PROG_N;
    const bool reports = report_open(r);
    /* gpu_l2_wait: the SetReference for deko3d's flush after the submit.
       Ahead of the fences, as it can take a slice. */
    if (g_l2_wait & L2_WAIT_AT_END) {
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    }
    compute_wait(q); /* running jobs still read what the fences free */
    uint32_t fenced = slices_fence(q, r, 0);
    cs_parts_fence(q);
    fenced = slices_fence(q, r, fenced); /* a slice those fences took */
    *last = NULL;
    if (fenced) {
        *last = &list_slice(r, fenced - 1)->fence;
        ts_list_ends(q, *last, number, reports);
    }
    if (reports) {
        dkCmdBufReportCounter(q->cb, DkCounter_Timestamp,
                              r->reports.gpu + entry * sizeof(ProgSlot));
    }
    for (uint32_t i = 0; i < r->ntouched; i++) {
        RingSlice *const s = list_slice(r, i);
        s->list = number;
        s->reported = reports;
        if (i >= fenced) { /* the report took it: there is no fence behind it */
            s->in_use = true;
            s->fenced = false;
        }
    }
    r->lists[entry].last_rec = q->records;
    /* Last: other threads that see the new number also see what goes with it. */
    __atomic_store_n(&r->seq, number + 1, __ATOMIC_RELEASE);
    return dkCmdBufFinishList(q->cb);
}

/* Ends q's open list and sends it. */
static void ring_submit(NvnQueueHost *q)
{
    const uint32_t qi = queue_index(q);
    QueueRing *const r = &g_rings[qi];
    DkFence *last;
    ts_poll();
    const DkCmdList list = list_end(q, r, &last);
    gpu_error_poll(q, g_ring_rec_lo[qi]);
    g_ring_rec_lo[qi] = q->records;
    serialize_before(qi);
    const uint64_t start = armGetSystemTick();
    dkQueueSubmitCommands(q->q, list);
    dkQueueFlush(q->q);
    /* Only now: deko3d fills in a list's fences as it submits the list
       (Queue::signalFence). Before, this was still the slice's last fence,
       passed long ago. */
    if (last) {
        r->last_fence = *last;
    }
    r->last_fence_seq = last ? r->seq : 0;
    g_handed_over.ticks += armGetSystemTick() - start;
    g_handed_over.n++;
    q->submits++;
    r->sent = g_serial.lists_sent = true;
    /* Bit 0: a wait went into this list. Bit 1: into the one just sent. */
    q->ev_wait = q->ev_wait & 1 ? 2 : 0;
    r->ev_list = q->ev_wait ? r->seq : r->ev_list;
    if (g_serial.mode == SERIAL_LISTS && queue_can_idle(qi)) {
        dkQueueWaitIdle(q->q);
    }
    queue_error_check(q);
}

/* gpu_l2_wait for a fence or finish sent outside a list: an empty list
   first, whose end has the SetReference ahead of deko3d's L2 flush. */
static void l2_wait_list(NvnQueueHost *q)
{
    if ((g_l2_wait & L2_WAIT_AT_END) && q->q && !dkQueueIsInErrorState(q->q)) {
        ring_begin(q);
        ring_submit(q);
    }
}

/* --- a queue opens and closes ---------------------------------------------------- */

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
    __atomic_store_n(&r->reports.cpu, NULL, __ATOMIC_RELEASE);
    block_free(&r->reports.mb);
    /* The next queue the game opens can be the main one. */
    q->main = false;
    q->scratch = 0;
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

/* The blocks a queue can do without, if it must: the one its progress
   reports go to, all of them still to come, and banks 0 and 2 of the
   graphics stages, where words nobody sets read 0. */
static void queue_extras_make(NvnReplayState *rs, QueueRing *r, uint32_t slot)
{
    GpuMem banks = {0};
    const bool have_banks = gpu_mem_make(&banks, C0_GFX_BLOCK, MEM_COMMON);
    r->c0 = banks.mb;
    rs->own.gpu = banks.gpu;
    if (!gpu_mem_make(&r->reports, PROG_N * sizeof(ProgSlot), MEM_COMMON)) {
        O2N_ERR("NVN: deko3d queue %u cannot report which list it finished (no memory): its "
                "command slices are freed by a fence each",
                slot);
    }
    if (!have_banks) {
        O2N_ERR("NVN: deko3d queue %u has no block for the constant banks 0 and 2 of its graphics "
                "shaders; those that read them read nothing",
                slot);
    }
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
    r->nslices = small ? RING_OTHER : RING_MAIN;
    r->ring = queue_mem(r->nslices * RING_SLICE, MEM_COMMON);
    queue_extras_make(&q->rs, r, slot);

    DkQueueMaker want;
    dkQueueMakerDefaults(&want, g_nvn.dev);
    want.perWarpScratchMemorySize = small ? SMALL_SCRATCH_PER_WARP : g_queue_scratch;
    want.commandMemorySize = small ? SMALL_QUEUE_CMDMEM : QUEUE_CMDMEM;
    want.flushThreshold = want.commandMemorySize; /* why: at QUEUE_CMDMEM */
    const bool no_zcull = g_zcull == ZCULL_NONE || (g_zcull == ZCULL_MAIN && small);
    want.flags |= no_zcull ? DkQueueFlags_DisableZcull : 0;
    if (r->ring) {
        DkCmdBufMaker recorder;
        dkCmdBufMakerDefaults(&recorder, g_nvn.dev);
        recorder.cbAddMem = ring_more;
        recorder.userData = q;
        q->cb = dkCmdBufCreate(&recorder);
    }
    if (q->cb) {
        q->q = dkQueueCreate(&want);
    }
    if (!q->q) {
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

/* Closes the queue of a slot, which is open or never came to be. */
static uint32_t queue_fini(uint32_t slot)
{
    NvnQueueHost *const q = &g_nvn.queues[slot - 1];
    QueueRing *const r = &g_rings[slot - 1];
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
    side_blocks_free(r);
    for (uint32_t part = 0; part < C0_RING_PARTS; part++) {
        g_cs_state[part][slot - 1] = 0;
    }
    O2N_INFO("NVN: queue %u is closed after %lu submits with %lu records and %lu draws; %lu draws "
             "were skipped",
             slot, LU(q->submits), LU(q->records), LU(q->draws), LU(q->skipped_draws));
    __atomic_store_n(&q->used, 0, __ATOMIC_RELEASE); /* last: the slot can be taken now */
    return 0;
}
