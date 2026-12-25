/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- what a deko3d queue owns --------------------------------------------------- */

/* A deko3d counter report: the counter, then the GPU's time in ticks. */
typedef struct {
    uint64_t value, ts;
} ProgSlot;

/* A block for one queue or for the marks. */
static DkMemBlock queue_mem(uint32_t size, uint32_t flags)
{
    const DkMemBlockMaker maker = block_maker(size, flags);
    return memblock_create(&maker);
}
/* The CPU's writes go straight to memory. */
#define MEM_COMMON (DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached)

/* Memory the GPU writes and the CPU looks into at any time. */
typedef struct {
    DkMemBlock mb;
    DkGpuAddr gpu;
    void *cpu; /* NULL: there is none */
} GpuMem;

/* Makes it, all zero. */
static bool gpu_mem_make(GpuMem *m, uint32_t size, uint32_t flags)
{
    m->mb = queue_mem(size, flags);
    if (m->mb) {
        m->gpu = dkMemBlockGetGpuAddr(m->mb);
        m->cpu = memset(dkMemBlockGetCpuAddr(m->mb), 0, size);
    }
    return m->mb != NULL;
}

/* A queue's command memory is a ring of slices. How far the replay can run
   ahead of the GPU depends on its size, not on the game's frame pacing: too
   small, and the GPU has only a few milliseconds of work left after a
   present and idles until the game's next submit. So the main queue, which
   the game draws on, has 16 MiB. The rest only see copies and fences and
   make do with 4 MiB (36 MiB saved over all queues). When a ring is full
   the replay waits until the GPU is past its oldest slice, which the frame
   pacing summary shows as "other submits waited"; it also shows the command
   memory a frame takes. */
#define RING_SLICE (256u << 10)
enum { RING_MAIN = MIB(16) / RING_SLICE, RING_OTHER = MIB(4) / RING_SLICE };

typedef struct {
    DkFence fence; /* behind all of it that the newest list used */
    uint32_t list; /* that list's number */
    bool in_use;   /* the GPU may still read it */
    bool fenced;   /* `fence` was signalled in that list */
} RingSlice;

/* All rings: slices handed to deko3d, and ticks waited for one the GPU still
   read (also in presents, g_pres.waited.ring). */
static struct {
    uint64_t slices, waited;
} g_ring_use;

/* GPU blocks one queue uses for itself and enlarges on demand. Commands on
   their way to the GPU may still name the ones it had before, so those stay
   until the queue closes. */
#define SIDE_KEPT 8u
#define QUEUE_BLOCK_AHEAD MIB(16) /* no block is made this large before it is needed */
typedef struct {
    uint32_t size, n;                 /* bytes of blocks[0]; blocks in all */
    DkMemBlock blocks[1 + SIDE_KEPT]; /* [0]: the one in use */
} QueueBlock;

/* Its uses, copies that need a detour: the 2D image clear_slices clears and
   copies into a 3D texture's slices, copy_slices' buffer between two 3D
   slices, and the 2D images for the source and the destination slice of a
   blit. */
enum { SIDE_CLEAR, SIDE_SLICES, SIDE_BLIT_FROM, SIDE_BLIT_INTO, SIDE_USES };

/* An image of one colour. Compared as bytes. */
typedef struct {
    uint32_t format; /* deko3d's; 0: the image has no such colour */
    uint32_t width, height, rgba[4];
} ClearFill;

#define PROG_N 256u /* list reports a queue has room for: more than slices */

typedef struct QueueRing QueueRing;
static struct QueueRing {
    DkMemBlock ring, c0;       /* command memory; graphics bank 0 (driver_bank) */
    uint32_t nslices, slice;   /* slices in the ring; the next one to hand out */
    uint32_t first, ntouched;  /* the open list has this many, from `first` on */
    RingSlice slices[RING_MAIN];
    /* Progress of the queue's lists. A list's number is seq when it ends
       (list_end); it then writes a timestamp report to entry number % PROG_N
       of reports. The report passes through the GPU's L2 and may sit there
       until deko3d's flush after the next submission (postSubmitFlush), so
       the last list of a queue that goes quiet can look unfinished although
       it is done. The run watchdog reads all this from its own thread. */
    uint32_t seq;
    GpuMem reports; /* ProgSlot[PROG_N] */
    struct {
        uint64_t last_rec; /* the list's last record: brackets a GPU fault */
        bool reports;      /* the entry belongs to a list that reports */
    } lists[PROG_N];
    /* The fence behind the last slice of the newest list, for ring_dry: a
       fence's semaphore is in memory no cache holds (deko3d), so unlike the
       report it shows at once that the GPU ran dry. last_fence_seq is that
       list's number + 1, 0 when the list wrote no slice. */
    DkFence last_fence;
    uint32_t last_fence_seq;
    uint32_t ev_list; /* number + 1 of the newest list that waits for an event */
    bool sent;        /* the queue got work after gpu_serialize's last wait for it */
    QueueBlock side[SIDE_USES];
    ClearFill clear_has; /* clear_slices: what its image holds, for the next clear */
} g_rings[NVN_MAX_QUEUES];

/* --- its blocks for detours */

/* A new block of size bytes for b. */
static bool queue_block_grow(QueueBlock *b, uint64_t size, const char *what)
{
    if (b->n > SIDE_KEPT) {
        ONCE("NVN: %s: no larger block for the queue any more, after %u of them", what,
             SIDE_KEPT);
        return false;
    }
    if (size > UINT32_MAX) {
        return false; /* more than a deko3d block can have */
    }
    /* Twice the last one, if there is memory for that: the places are few. */
    const uint64_t twice = 2ull * b->size;
    DkMemBlock mem = NULL;
    if (twice > size && twice <= QUEUE_BLOCK_AHEAD) {
        mem = queue_mem((uint32_t)twice, MEM_COMMON | DkMemBlockFlags_Image);
        size = mem ? twice : size;
    }
    if (!mem) {
        mem = queue_mem((uint32_t)size, MEM_COMMON | DkMemBlockFlags_Image);
    }
    if (!mem) {
        ONCE("NVN: %s: could not allocate %lu KiB", what, LU(size >> 10));
        return false;
    }
    /* Lists that use the old one may still run. */
    b->blocks[b->n++] = b->blocks[0];
    b->blocks[0] = mem;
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

/* The queue is idle: nothing names its blocks any more. */
static void side_blocks_free(QueueRing *r)
{
    for (uint32_t use = 0; use < SIDE_USES; use++) {
        QueueBlock *const b = &r->side[use];
        while (b->n) {
            dkMemBlockDestroy(b->blocks[--b->n]);
        }
        b->size = 0;
    }
    r->clear_has.format = 0; /* the image went, too */
}

/* --- how far the GPU has come */

/* Questions about the GPU's progress answered by a report alone, and those
   that took a fence. */
static struct {
    uint64_t by_report, by_fence;
} g_passed_told;

/* Whether the GPU is past the end of a list. */
typedef enum {
    LIST_UNTOLD = -1, /* it wrote no report, or a later list has its entry */
    LIST_AHEAD,
    LIST_PASSED,
} ListState;

/* Worth asking before a fence: even a wait on a fence long passed is a call
   into the GPU driver. The report is taken at the crop unit, so it lands
   after all work ahead of it. For any thread. */
static ListState list_passed(const QueueRing *r, uint32_t seq)
{
    const uint32_t k = seq % PROG_N;
    const uint32_t back = r->seq - seq; /* 1 for the newest ended list */
    const volatile ProgSlot *const reports = r->reports.cpu;
    if (!reports || back - 1 >= PROG_N || !r->lists[k].reports) {
        return LIST_UNTOLD;
    }
    return reports[k].ts ? LIST_PASSED : LIST_AHEAD;
}

/* Has the GPU passed the fence? With 1 us to wait and not 0, as deko3d looks
   for queue errors only in waits that have a time. */
static bool fence_passed(DkFence *f)
{
    return dkFenceWait(f, 1000) == DkResult_Success;
}

/* Whether the GPU may still have to get past the queue's newest event wait.
   gpu_serialize must not wait for such a queue: the signal may be in a list
   of another queue that the service thread has yet to send. Looking only at
   the last list would miss an empty one sent after the waiting one. A list
   that cannot be told counts as ahead, but not once PROG_N went out since. */
static bool event_ahead(const QueueRing *r)
{
    const uint32_t sent_since = r->seq - r->ev_list; /* ev_list: + 1 */
    return r->ev_list && sent_since < PROG_N && list_passed(r, r->ev_list - 1) != LIST_PASSED;
}

/* --- its command memory */

/* The i-th slice of the open list. The ring hands them out in turn. */
static inline RingSlice *list_slice(QueueRing *r, uint32_t i)
{
    return &r->slices[(r->first + i) % r->nslices];
}

/* Waits until the GPU is past the last list that used s. */
static void slice_wait(NvnQueueHost *q, const QueueRing *r, RingSlice *s)
{
    if (list_passed(r, s->list) == LIST_PASSED) {
        g_passed_told.by_report++;
        return;
    }
    const uint64_t start = armGetSystemTick();
    if (s->fenced) {
        dkFenceWait(&s->fence, -1);
    } else {
        /* The slice was taken for its list's report, after the last fence.
           Rare: the ring has to come round before the GPU ends that list. */
        dkQueueWaitIdle(q->q);
    }
    g_ring_use.waited += armGetSystemTick() - start;
    g_passed_told.by_fence++;
}

/* Gives q's command buffer the next slice of its ring. */
static void ring_take(NvnQueueHost *q, QueueRing *r)
{
    RingSlice *const s = &r->slices[r->slice];
    if (r->ntouched < r->nslices) {
        r->ntouched++;
    } else {
        /* The list goes on in slices that it counts already: list_end must
           not fence them over and over. replay_rec starts a new list at half
           a ring, long before this. */
        O2N_ERR("NVN: the command ring is full with one command list alone");
    }
    if (s->in_use) {
        slice_wait(q, r, s);
        s->in_use = false;
    }
    g_ring_use.slices++;
    dkCmdBufAddMemory(q->cb, r->ring, r->slice * RING_SLICE, RING_SLICE);
    r->slice = r->slice + 1 < r->nslices ? r->slice + 1 : 0;
}

/* The open list has used up its slice (DkCmdBufMaker.cbAddMem): it goes on in
   the next one. */
static void ring_more(void *queue, DkCmdBuf cb, size_t least)
{
    NvnQueueHost *const q = queue; /* cb is q->cb */
    (void)cb;
    if (least > RING_SLICE) {
        O2N_ERR("NVN: a slice of the command ring is too small for the 0x%lx bytes deko3d wants",
                LU(least));
    }
    ring_take(q, &g_rings[queue_index(q)]);
}

/* Opens a new list on q. */
static void ring_begin(NvnQueueHost *q)
{
    QueueRing *const r = &g_rings[queue_index(q)];
    r->first = r->slice;
    r->ntouched = 0;
    dkCmdBufClear(q->cb);
    ring_take(q, r); /* memory for the first commands */
}
