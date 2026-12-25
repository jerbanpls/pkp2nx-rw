/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- queues and replay ---------------------------------------------------------------- */

/* Ticks the service thread waited: in dkQueueAcquireImage (present), for
   command memory the GPU still reads (any submit; the part of it in
   presents), and in dkQueuePresentImage. */
static uint64_t g_acquire_ticks, g_ringwait_ticks, g_pring_ticks, g_qpresent_ticks;
static uint64_t g_ring_taken; /* command ring slices handed to deko3d, every queue */
static uint32_t g_sc_nimg;    /* how many swapchain images the last presented window has */

/* gpu_swapchain_images (o2n/config.h); 0: one for each texture of the window. */
static uint32_t g_sc_images;

void o2n_nvn_set_swapchain_images(uint32_t n)
{
    bool valid = n >= 2 && n <= NVN_SC_IMAGES_MAX;
    g_sc_images = valid ? n : 0;
}

/* A queue's command memory is a ring of slices. How far the replay can run
   ahead of the GPU depends on its size, not on the game's frame pacing: too
   small, and the GPU has only a few milliseconds of work left after a
   present and idles until the game's next submit. So the first queue, which
   the game draws on, has 16 MiB. The rest only see copies and fences and
   make do with 4 MiB (36 MiB saved over all queues). When a ring is full
   the replay waits until the GPU is past its oldest slice, which the frame
   pacing summary shows as "other submits waited"; it also shows the command
   memory a frame takes. */
#define RING_SLICE (256u << 10)
#define RING_SLICES 64
#define RING_SLICES_SMALL 16

/* A GPU block one queue uses for itself and enlarges on demand. Commands on
   their way to the GPU may still name the blocks it had before, so those
   stay until queue_fini. */
#define QB_OLD 8
typedef struct {
    DkMemBlock mem; /* the one in use, NULL: none yet */
    uint32_t size;
    uint32_t nold;  /* those before it, in old[] */
    DkMemBlock old[QB_OLD];
} QueueBlock;

/* What deko3d's counter report writes: the counter, then the GPU's time. */
typedef struct {
    uint64_t value, ts;
} ProgSlot;
#define PROG_N 256u /* list reports a queue has room for */

/* An image of one colour. */
typedef struct {
    uint32_t format, width, height; /* format: deko3d's */
    uint32_t rgba[4];
} ClearFill;

/* The newest use of a ring slice: the list it was in, and which end marks
   of that list came after everything in the slice. */
typedef struct {
    uint32_t seq;
    bool reported; /* the list's progress report */
    bool fenced;   /* the slice's fence */
} SliceUse;

typedef struct {
    DkMemBlock ring, c0;       /* command memory; graphics bank 0 (c0_stage) */
    uint32_t nslices, slice;   /* slices in the ring; the next one to hand out */
    uint32_t ntouched;         /* slices the open list has, in touched[] */
    uint32_t touched[RING_SLICES];
    bool armed[RING_SLICES];   /* the GPU may still read the slice */
    DkFence fence[RING_SLICES];
    SliceUse use[RING_SLICES];
    DkFence finish;
    /* Progress of the queue's lists. A list's number is seq when it ends
       (ring_submit); it then writes a timestamp report to entry number %
       PROG_N of prog, CPU uncached. The report passes through the GPU's L2
       and may sit there until deko3d's flush after the next submission
       (postSubmitFlush), so the last list of a queue that goes quiet can
       look unfinished although it is done. */
    DkMemBlock prog;
    volatile ProgSlot *prog_cpu; /* the CPU's view of it; NULL: no reports */
    DkGpuAddr prog_gpu;
    uint32_t seq;              /* lists ended so far */
    uint8_t prog_ok[PROG_N];   /* the entry belongs to a list that reports */
    uint64_t list_rec[PROG_N]; /* the list's last record: brackets a GPU fault */
    /* The fence behind the last slice of the newest list, for ring_dry: a
       fence's semaphore is in memory no cache holds (deko3d), so unlike the
       report it shows at once that the GPU ran dry. last_fence_seq is that
       list's number + 1, 0 when the list wrote no slice. */
    DkFence last_fence;
    uint32_t last_fence_seq;
    uint32_t ev_list; /* number + 1 of the newest list that waits for an event */
    bool sent;        /* the queue got work after gpu_serialize's last wait for it */
    /* Blocks for copies that need a detour: the 2D image clear_slices
       clears and copies into a 3D texture's slices, copy_slices' buffer
       between two 3D slices, and the 2D images for the source and
       destination slice of a blit. */
    QueueBlock clr, stg, bsrc, bdst;
    /* clear_slices: all texels of its image are this colour. The same clear
       for another slice needs only the copy. */
    bool clr_filled;
    ClearFill clr_fill;
} QueueRing;

static QueueRing g_rings[NVN_MAX_QUEUES];

/* A new block of size bytes for b. The old one is kept: lists that use it may
   still run. */
static bool queue_block_grow(QueueBlock *b, uint64_t size, const char *what)
{
    if (b->mem && b->nold >= QB_OLD) {
        ONCE("NVN: %s: no larger block for the queue any more, after %u of them", what,
             QB_OLD);
        return false;
    }
    if (size > UINT32_MAX) {
        return false; /* more than a deko3d block can have */
    }
    const DkMemBlockMaker maker =
        block_maker((uint32_t)size, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached |
                                        DkMemBlockFlags_Image);
    const DkMemBlock mem = memblock_create(&maker);
    if (!mem) {
        ONCE("NVN: %s: could not allocate %lu KiB", what, LU(size >> 10));
        return false;
    }
    if (b->mem) {
        b->old[b->nold++] = b->mem;
    }
    b->mem = mem;
    b->size = (uint32_t)size;
    return true;
}

/* Makes sure b has need bytes, rounded up to 64 KiB, usable for images too.
   What was in a smaller block does not move over. False when that is not
   possible. */
static bool queue_block(QueueBlock *b, uint64_t need, const char *what)
{
    const uint64_t step = 64u << 10, size = (need + step - 1) & ~(step - 1);
    return size <= b->size || queue_block_grow(b, size, what);
}

static void queue_block_free(QueueBlock *b)
{
    while (b->nold) {
        dkMemBlockDestroy(b->old[--b->nold]);
    }
    if (b->mem) {
        dkMemBlockDestroy(b->mem);
    }
    *b = (QueueBlock){0};
}

/* Questions about the GPU's progress answered by a report alone, and those
   that took a fence. */
static uint64_t g_prog_skipped, g_prog_waited;

/* Whether the GPU is past the end of list seq: 1 yes, 0 no, -1 when memory
   does not tell (the list wrote no report, or a later list has its entry)
   and only a fence can. Worth asking first: even a wait on a fence long
   passed is a call into the GPU driver. The report is taken at the crop
   unit, so it lands after all work ahead of it. */
static int list_passed(const QueueRing *r, uint32_t seq)
{
    const uint32_t k = seq % PROG_N;
    const uint32_t back = r->seq - seq; /* 1 for the newest ended list */
    if (r->prog_cpu && back - 1 < PROG_N && r->prog_ok[k]) {
        return r->prog_cpu[k].ts != 0;
    }
    return -1;
}

/* Whether the GPU may still have to get past the queue's newest event wait.
   gpu_serialize must not wait for such a queue: the signal may be in a list
   of another queue that the service thread has yet to send. Looking only at
   the last list would miss an empty one sent after the waiting one. "Does
   not tell" counts as ahead, but not once PROG_N lists went out since. */
static bool ev_wait_ahead(const QueueRing *r)
{
    if (!r->ev_list) {
        return false;
    }
    const uint32_t waiting = r->ev_list - 1;
    return r->seq - waiting <= PROG_N && list_passed(r, waiting) != 1;
}

/* Waits until the GPU no longer reads slice s of q's ring. */
static void slice_wait(NvnQueueHost *q, QueueRing *r, uint32_t s)
{
    const SliceUse *u = &r->use[s];
    if (u->reported && list_passed(r, u->seq) == 1) {
        g_prog_skipped++;
        return;
    }
    const uint64_t start = armGetSystemTick();
    if (u->fenced) {
        dkFenceWait(&r->fence[s], -1);
    } else {
        /* The slice was taken for its list's report, after the last fence.
           Rare: the ring has to come round before the GPU ends that list. */
        dkQueueWaitIdle(q->q);
    }
    g_ringwait_ticks += armGetSystemTick() - start;
    g_prog_waited++;
}

/* Gives q's command buffer the next slice of its ring. */
static void ring_take(NvnQueueHost *q, QueueRing *r)
{
    const uint32_t s = r->slice;
    if (r->ntouched >= r->nslices) {
        /* replay_rec starts a new list at half a ring, long before this. */
        O2N_ERR("NVN: the command ring is full with one command list alone");
    }
    if (r->armed[s]) {
        slice_wait(q, r, s);
        r->armed[s] = false;
    }
    if (r->ntouched < r->nslices) {
        r->touched[r->ntouched] = s;
        r->ntouched++;
    }
    g_ring_taken++;
    dkCmdBufAddMemory(q->cb, r->ring, s * RING_SLICE, RING_SLICE);
    r->slice = s + 1 < r->nslices ? s + 1 : 0;
}

/* The open list has used up its slice (DkCmdBufMaker.cbAddMem): it goes on in
   the next one. */
static void cb_add_mem(void *user, DkCmdBuf cb, size_t min)
{
    NvnQueueHost *const q = user; /* cb is q->cb */
    (void)cb;
    if (min > RING_SLICE) {
        O2N_ERR("NVN: a slice of the command ring is too small for the 0x%lx bytes deko3d wants",
                LU(min));
    }
    ring_take(q, &g_rings[queue_index(q)]);
}

/* Notes that a game queue got work (list, fence, wait, present), for
   gpu_serialize. */
static void queue_sent(DkQueue dq)
{
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        g_rings[i].sent |= g_nvn.queues[i].q == dq;
    }
}

/* Sends the fences and waits a queue holds back. Not on a failed queue,
   where deko3d reports the flush itself as an error. */
static void queue_flush(DkQueue dq)
{
    if (dkQueueIsInErrorState(dq)) {
        return;
    }
    dkQueueFlush(dq);
    queue_sent(dq);
}

/* Opens a new list on q. */
static void ring_begin(NvnQueueHost *q)
{
    QueueRing *r = &g_rings[queue_index(q)];
    r->ntouched = 0;
    dkCmdBufClear(q->cb);
    ring_take(q, r); /* memory for the first commands */
}

static void ts_poll(void);
static void ts_submitted(const NvnQueueHost *q, DkFence *f, uint32_t seq, bool prog);
static void compute_wait(NvnQueueHost *q);

/* gpu_serialize (o2n_nvn_set_serialize): finds out whether a hang depends on
   the replay getting ahead of the GPU, by making the service thread wait:
     1  when a list has been sent;
     2  when a queued call other than queue work comes up and lists were sent
        after the previous wait (serialize_wait);
     3  when a list is about to go out, for the other queues, so that the GPU
        has work of one queue at a time;
     4  the same, but where the other queue has sent nothing new, it is given
        a fence without a wait: the GPU still changes queues, and the replay
        does not stop;
     5  when a list is about to go out, for its own queue, so that the GPU
        has one list of each queue at a time. */
static uint32_t g_serialize;
static bool g_serialize_sent;
/* Its waits, [1] on queues that got work since the one before and [0] on
   the others: ticks and count. Then the queues it passed over. */
static uint64_t g_ser_ticks[2], g_ser_waits[2], g_ser_skips;
/* Mode 4's fence of each idle queue. The next is sent once the GPU is past
   it. */
static bool g_ser_kicked[NVN_MAX_QUEUES];
static DkFence g_ser_kick[NVN_MAX_QUEUES];

BOOT_OPTION(o2n_nvn_set_serialize, uint32_t, g_serialize)

/* gpu_zcull (o2n_nvn_set_zcull): which game queues get a zcull context: 0
   all, 1 the first, 2 none. In deko3d each has its own context over one
   shared zcull region, which the GPU saves and restores whenever it changes
   queues (one waits for an event of another). */
static uint32_t g_zcull;

BOOT_OPTION(o2n_nvn_set_zcull, uint32_t, g_zcull)

/* gpu_target_barrier: O2N_TARGET_BARRIER_*, whether it is on at all, the
   barriers it added and how many of them the last summary had. */
static uint32_t g_target_barrier_mode;
static bool g_target_barrier = true;
static uint64_t g_tb_added, g_tb_logged;

void o2n_nvn_set_target_barrier(uint32_t mode)
{
    g_target_barrier = mode != O2N_TARGET_BARRIER_OFF;
    g_target_barrier_mode = mode;
}

/* gpu_l2_wait (o2n_nvn_set_l2_wait): where a SetReference goes before
   deko3d's L2 flush. Bit 1: flushes in a list (the game's barriers and ours);
   bit 2: at the end of lists and at fences sent alone. The Switch 1 driver
   has SetReference ahead of its L2 flush and none at a queue flush; deko3d
   has none ahead of it and one behind every flush. DkBarrier_Full is the
   barrier that puts one first. */
static uint32_t g_l2_wait;

BOOT_OPTION(o2n_nvn_set_l2_wait, uint32_t, g_l2_wait)

/* gpu_serialize 4, for a queue that got no work since its last wait: a fence
   with a cache flush, but no wait for it. False: the one before is still on
   its way, and does. */
static bool serialize_kick(uint32_t i, DkQueue dq)
{
    DkFence *const kick = &g_ser_kick[i];
    if (g_ser_kicked[i] && dkFenceWait(kick, 0) != DkResult_Success) {
        return false;
    }
    g_ser_kicked[i] = true;
    dkQueueSignalFence(dq, kick, true);
    dkQueueFlush(dq);
    return true;
}

/* gpu_serialize's wait for one game queue. Each is a fence with a cache
   flush, a driver call and the wait itself, and queues that got no work
   since the last one need it too: without it the GPU hang can come back. */
static void serialize_idle(uint32_t i)
{
    QueueRing *const r = &g_rings[i];
    const DkQueue dq = g_nvn.queues[i].q;
    if (!dq) {
        return;
    }
    bool waits = !ev_wait_ahead(r) && !dkQueueIsInErrorState(dq);
    if (waits) {
        const uint64_t begun = armGetSystemTick();
        const uint32_t kind = r->sent ? 1 : 0;
        if (kind == 0 && g_serialize == 4) {
            waits = serialize_kick(i, dq);
        } else {
            dkQueueWaitIdle(dq);
        }
        if (waits) {
            r->sent = false;
            g_ser_ticks[kind] += armGetSystemTick() - begun;
            g_ser_waits[kind]++;
        }
    }
    g_ser_skips += !waits;
}

static void serialize_wait(void)
{
    uint32_t i = 0;
    do {
        serialize_idle(i);
    } while (++i < NVN_MAX_QUEUES);
    g_serialize_sent = false;
}

/* Lists given to the GPU: the ticks that took (deko3d's submit and flush
   may wait for its own fences) and their number. NC_SUBMIT's share in the
   frame trace. */
static uint64_t g_handoff_ticks, g_handoff_n;

/* Fences for the slices of the open list from the i-th on; signalling one
   can itself take another slice, which then gets one too. Returns how many
   slices have one. */
static uint32_t slices_fence(NvnQueueHost *q, QueueRing *r, uint32_t i)
{
    for (; i < r->ntouched; i++) {
        const uint32_t s = r->touched[i];
        dkCmdBufSignalFence(q->cb, &r->fence[s], false);
        r->use[s].fenced = true;
        r->armed[s] = true;
    }
    return i;
}

/* Clears the open list's progress entry for its report. Not when the list
   that had it before has not reported yet: that report may still come. */
static bool report_open(QueueRing *r)
{
    const uint32_t k = r->seq % PROG_N;
    r->prog_ok[k] = 0;
    if (!r->prog_cpu || (r->seq >= PROG_N && !r->prog_cpu[k].ts)) {
        return false;
    }
    volatile ProgSlot *const slot = &r->prog_cpu[k];
    slot->value = 0;
    slot->ts = 0;
    /* The CPU's zeros have to be there before the GPU's report. */
    __asm__ volatile("dsb st" ::: "memory");
    r->prog_ok[k] = 1;
    return true;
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
    if (g_l2_wait & 2) {
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    }
    compute_wait(q); /* running jobs still read what the fences free */
    uint32_t fenced = slices_fence(q, r, 0);
    cs_parts_fence(q);
    fenced = slices_fence(q, r, fenced); /* a slice those fences took */
    *last = NULL;
    if (fenced) {
        *last = &r->fence[r->touched[fenced - 1]];
        ts_submitted(q, *last, number, reports);
    }
    if (reports) {
        dkCmdBufReportCounter(q->cb, DkCounter_Timestamp, r->prog_gpu + entry * sizeof(ProgSlot));
    }
    /* Slices the report took have no fence behind them. */
    for (uint32_t i = fenced; i < r->ntouched; i++) {
        const uint32_t s = r->touched[i];
        r->armed[s] = true;
        r->use[s].fenced = false;
    }
    for (uint32_t i = 0; i < r->ntouched; i++) {
        SliceUse *const u = &r->use[r->touched[i]];
        u->reported = reports;
        u->seq = number;
    }
    r->list_rec[entry] = q->records;
    r->seq = number + 1;
    return dkCmdBufFinishList(q->cb);
}

/* gpu_serialize's waits ahead of a list of queue qi (modes 3 to 5). */
static void serialize_before(uint32_t qi)
{
    const bool others = g_serialize == 3 || g_serialize == 4;
    const bool own = g_serialize == 5 && g_rings[qi].sent;
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        if (i == qi ? own : others) {
            serialize_idle(i);
        }
    }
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
    g_handoff_ticks += armGetSystemTick() - start;
    g_handoff_n++;
    r->sent = g_serialize_sent = true;
    q->submits++;
    /* Bit 0: a wait went into this list. Bit 1: into the one just sent. */
    q->ev_wait = q->ev_wait & 1 ? 2 : 0;
    r->ev_list = q->ev_wait ? r->seq : r->ev_list;
    if (g_serialize == 1 && !ev_wait_ahead(r) && !dkQueueIsInErrorState(q->q)) {
        dkQueueWaitIdle(q->q);
    }
    queue_error_check(q);
}

/* gpu_l2_wait bit 2 for a fence or finish sent outside a list: an empty
   list first, whose end has the SetReference ahead of deko3d's L2 flush. */
static void l2_wait_list(NvnQueueHost *q)
{
    const bool wanted = (g_l2_wait & 2) && q->q;
    if (wanted && !dkQueueIsInErrorState(q->q)) {
        ring_begin(q); /* nothing is recorded */
        ring_submit(q);
    }
}
