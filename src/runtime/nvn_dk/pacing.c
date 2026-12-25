/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* What limits the frame rate, and what a long frame was busy with.
     The GPU: on the queue that presents, every submit has a timestamp before
   its commands and one after them. They go to a ring of FP_RING frames, and a
   frame is read FP_LAG presents later, when the GPU is certainly done with
   it. A submit's GPU time runs from the end of what the GPU did before it to
   its own end; the sum over a frame is "GPU busy".
     The CPU: each present notes the totals of many counters (TOT_*); the
   difference of two frames' totals is what happened between them.
     Every FP_WINDOW frames a summary is logged, and frames of FP_HITCH_MS or
   more have lines of their own. The GPU's tick rate is not taken for known: a
   window has as many frame ends on the GPU as presents on the CPU, and their
   ratio gives it.
     With the diagnostics setting there are timestamps at each bind of render
   targets and each change to a compute shader as well, with the GPU's
   counters of shader runs, vertices and primitives. They split a frame's GPU
   time by what it was drawn into (o2n/passtime.h). A counter report makes the
   GPU flush its tiled cache (deko3d), so they cost what they measure: one
   frame in FP_CONTROL_EVERY goes without, and the summary has both figures.
   Without the setting the sets have their counts of draws, binds and shaders
   but no time. */
enum {
    FP_LAG = 8,
    FP_RING = 2 * FP_LAG, /* a power of two: blocks of marks are whole pages */
    /* A long frame's line of profile probes begins this many frames earlier. */
    FP_PROBE_BACK = FP_LAG / 2,
    FP_WINDOW = 600,
    FP_PARTIAL_MIN = 60, /* o2n_nvn_left_foreground: fewer frames are not summed up */
    FP_HITCH_MS = 100,
    FP_HITCH_LINES = 16, /* long frames told in a window */
    /* The clock runs on while the console sleeps: a frame of this and more is
       a sleep (or a game that stood still), and no frame time. */
    FP_PAUSE_MS = 10000,
    FP_CONTROL_EVERY = 16,
    /* Timestamps a frame has room for: the first is enough for submits and
       early lists, not for the binds and compute shaders of a busy frame. In
       a frame that runs out, the rest is O2N_PT_LATE's. */
    FP_MARKS = 256,
    FP_MARKS_DIAG = 3 * FP_MARKS,
    /* Binds of one shape that a frame tells apart: those past this many share
       an entry, or one frame could fill the table. */
    FP_NTH_MAX = 15,
    FP_NTH_SHAPES = 48, /* shapes counted for that */
};
_Static_assert(FP_PROBE_BACK < FP_RING - FP_LAG, "the ring still has the probes of the frames "
                                                 "before a long one");
/* The reports of a pass timestamp: the time, and each counter of o2n/passtime.h. */
#define FP_REPORTS (1u + O2N_PT_CTRS)
#define FP_PASS_LINES 32u             /* sets and compute shaders in a summary */
#define FP_NO_SET 0xFFu /* the set of a mark in a frame without pass timestamps */

/* SVCs of the game counted by number: locks, the address waits under light
   events and job queues, and SleepThread for yields. */
enum { FP_SVC_LOCK, FP_SVC_UNLOCK, FP_SVC_WAIT, FP_SVC_SIGNAL, FP_SVC_SLEEP, FP_SVC_KINDS };
static const uint8_t k_fp_svc[FP_SVC_KINDS] = {
    [FP_SVC_LOCK] = 0x1A,   /* ArbitrateLock */
    [FP_SVC_UNLOCK] = 0x1B, /* ArbitrateUnlock */
    [FP_SVC_WAIT] = 0x34,   /* WaitForAddress */
    [FP_SVC_SIGNAL] = 0x35, /* SignalToAddress */
    [FP_SVC_SLEEP] = 0x0B,
};

/* What the GPU writes for a counter report. */
typedef struct FpMark {
    uint64_t value, ts;
} FpMark;

/* A block for such reports, GPU cached and CPU uncached. It is made when it is
   first needed. */
typedef struct {
    volatile FpMark *cpu; /* NULL: not made yet */
    DkGpuAddr gpu;
    bool failed; /* there was no memory for it: it is not tried again */
} MarkBlock;

/* off: the line that says what is off without the block. */
static bool marks_make(MarkBlock *b, uint32_t count, const char *off)
{
    if (b->failed) {
        return false;
    }
    const uint32_t size = count * (uint32_t)sizeof(FpMark);
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, g_nvn.dev, size);
    maker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    DkMemBlock mem = memblock_create(&maker);
    if (!mem) {
        b->failed = true;
        O2N_ERR("%s", off);
        return false;
    }
    b->gpu = dkMemBlockGetGpuAddr(mem);
    b->cpu = dkMemBlockGetCpuAddr(mem);
    memset((void *)b->cpu, 0, size);
    return true;
}

/* A timestamp of 0 is one the GPU has not written yet. */
static void marks_clear(const MarkBlock *b, uint32_t first, uint32_t count)
{
    if (count) {
        memset((void *)(b->cpu + first), 0, count * sizeof(FpMark));
    }
}

static inline void mark_report(NvnQueueHost *q, const MarkBlock *b, DkCounter what, uint32_t at)
{
    dkCmdBufReportCounter(q->cb, what, b->gpu + (uint64_t)at * sizeof(FpMark));
}

/* Copies the timestamps, or the values, of n marks out of the uncached block. */
static void marks_copy(uint64_t *to, const MarkBlock *b, uint32_t first, uint32_t n, bool stamps)
{
    const volatile FpMark *m = b->cpu + first;
    for (uint32_t i = 0; i < n; i++, m++) {
        to[i] = stamps ? m->ts : m->value;
    }
}

/* The totals a present notes. Ticks are CPU ticks. */
enum {
    TOT_WAIT_GPU,  /* game threads in service calls that wait for the GPU or display, ticks */
    TOT_WAIT_RPC,  /* and in all others */
    TOT_FAULTS,    /* lazy-memory faults */
    TOT_BLOCKS,    /* GPU blocks made, and the ticks that took */
    TOT_BLOCK_TICKS,
    TOT_PAUSES,    /* reclaim pauses, and their ns */
    TOT_PAUSE_NS,
    TOT_URGENT,    /* urgent reclaim passes, and those a thread or a failed map waited for */
    TOT_URGENT_WAITED,
    TOT_ZBACK,     /* compressed chunks brought back, and the ns that took */
    TOT_ZBACK_NS,
    TOT_RELIEF,    /* starvation relief pauses (stall.c) */
    TOT_ACQUIRE,   /* the service thread's ticks waiting for a swapchain image, */
    TOT_QPRESENT,  /* in dkQueuePresentImage, */
    TOT_RINGWAIT,  /* for command memory, */
    TOT_PRING,     /* and the part of that in presents */
    TOT_RING,      /* command memory slices taken */
    TOT_ROMFS,     /* ticks reading the RomFS, and reads */
    TOT_ROMFS_READS,
    TOT_LIMIT,     /* ticks slept for fps_limit */
    TOT_SER_IDLE,  /* gpu_serialize: ticks waiting for queues without new work, */
    TOT_SER_SENT,  /* for those with some, */
    TOT_SER_IDLE_N, /* the number of both waits, */
    TOT_SER_SENT_N,
    TOT_SER_SKIPS, /* and queues left out */
    TOT_PCPU,      /* ticks the presenting thread ran, */
    TOT_SCPU,      /* and those of shown frames alone (gfx.h) */
    TOT_WIN_N,     /* gpu_present_wait = game: waits for a window texture, their ticks, */
    TOT_WIN_TICKS,
    TOT_PP_N,      /* presents that waited for an image while later work ran, their ticks */
    TOT_PP_TICKS,
    TOT_LOAD,      /* shader loads: ticks, those reading the pack, and loads */
    TOT_LOAD_READ,
    TOT_LOAD_N,
    TOT_CB_CMD,    /* the game's callbacks for command memory and for control memory, */
    TOT_CB_CTL,
    TOT_CB_TICKS,  /* and the ticks in them on all threads (o2n/nvn_cmd.h) */
    TOT_RECS,      /* recordings ended, and bytes of records */
    TOT_REC_BYTES,
    TOT_SVC_ALL,   /* SVCs of the game, and those of k_fp_svc */
    TOT_SVC,
    TOT_NC = TOT_SVC + FP_SVC_KINDS, /* the service's ns by call kind (g_nc_ns) */
    TOT_COUNT = TOT_NC + NC_OPS
};

/* The busiest game threads of the last CPU report (fp_cpu_log), most first; a
   thread's handle is in `extra`. Presents note their CPU time, for the lines
   of a long frame. */
enum { FP_BUSIEST = 8 };
static struct {
    O2nTopItem e[FP_BUSIEST];
    uint32_t n;
} g_busiest;

/* The i-th of them, NULL if there are fewer that ran at all. */
static const O2nTopItem *busiest(uint32_t i)
{
    return i < g_busiest.n && g_busiest.e[i].value ? &g_busiest.e[i] : NULL;
}

/* A dispatch on a queue that does not present, for the timing of those
   (log_gpu.c). */
enum { OQ_DISPATCHES = 64 }; /* timed in a frame */
typedef struct {
    uint64_t key;
    uint8_t qn; /* the queue, from 1 */
} OqWhat;

/* A frame: what was recorded in it, and what the present at its end noted. */
typedef struct FpFrame {
    uint64_t no;   /* the presents before it */
    uint64_t tick; /* its present on the CPU, when all below was noted */
    uint64_t tot[TOT_COUNT];
    uint64_t topc[FP_BUSIEST]; /* ticks those threads ran, 0: not readable */
    uint32_t probe[O2N_PROBE_SLOTS]; /* each profile probe's hits so far */
    /* The longest since the present before: a service call, a memory callback.
       Ticks. */
    uint64_t wait_max, cb_max;
    O2nGateLongest ipc; /* and a request to a system service */
    uint32_t group;  /* the frames it ended for the present gate, 0: none */
    uint32_t steps;  /* of the game's own that it was put together from, 0: none */
    bool l2, cs, tb; /* gpu_barrier_l2, gpu_clear_skip, gpu_target_barrier were on */
    bool valid;      /* presented */
    /* Its timestamps. Of each: O2N_PT_ kind, the set or shader whose work it
       ends, and for a submit's start where that came from. The last is for the
       gaps report only, not for what the game's resolution controller is
       told. */
    uint32_t marks;
    uint8_t mark_kind[FP_MARKS_DIAG], mark_set[FP_MARKS_DIAG], mark_from[FP_MARKS_DIAG];
    /* Its timed dispatches on queues that do not present. */
    uint32_t others;
    OqWhat other[OQ_DISPATCHES];
} FpFrame;

/* The frames read since the last summary. */
typedef struct {
    uint64_t first, frames;
    uint64_t cpu;     /* ticks from present to present */
    uint64_t hist[7]; /* frames by that time (fp_read) */
    O2nFrameHist ft;  /* frame times, for the 1% and 0.1% lows */
    uint64_t tot[TOT_COUNT];
    uint64_t scpu, scpu_n; /* TOT_SCPU of groups that have it, and those groups */
    uint64_t cb_max;
    uint64_t probe[O2N_PROBE_SLOTS];        /* hits of the profile's probes, */
    uint32_t probe_frames[O2N_PROBE_SLOTS]; /* and frames that had any */
    uint64_t busy;    /* GPU ticks */
    uint64_t late;    /* frames without readable timestamps */
    uint64_t pauses;  /* frames of FP_PAUSE_MS and more, not in `frames` or any sum */
    uint64_t untimed; /* submits without room for theirs */
    uint32_t hitches; /* long frames told */
    /* The busy ticks again, without [0] and with [1] pass timestamps. */
    uint64_t with_frames[2], with_busy[2];
    uint64_t gpu0, gpu1, tick0, tick1; /* first and last frame end on GPU and CPU */
    /* A frame's GPU end less its present, both in ns: how far the GPU is
       behind, if both clocks began at one time. Games do rely on that (one
       may subtract a CPU tick from a GPU report's time). */
    struct {
        int64_t least, most;
        uint64_t frames;
    } behind;
    uint64_t binds, binds_untimed;
    uint64_t l2, l2_asked; /* barriers that flushed the L2 cache; that asked for it */
    uint64_t l2_frames, cs_frames, tb_frames; /* frames with those switches on */
    /* GPU ticks without timed work on the queue: before early lists (and
       the part of that in frames not shown), between the game's submits,
       and from one frame's end to the next one's start. */
    uint64_t gap_n, gap_split, gap_split_un, gap_submit, edge_n, gap_edge;
} FpWindow;

/* The report. */
static struct {
    const NvnQueueHost *queue; /* the one that presents, NULL before the first present */
    MarkBlock marks;           /* reports x FP_RING x cap */
    uint32_t reports;          /* at a mark: FP_REPORTS, or the time alone */
    uint32_t cap;              /* a frame's marks: FP_MARKS or FP_MARKS_DIAG */
    FpFrame ring[FP_RING];
    uint64_t tpm; /* GPU ticks in a CPU millisecond, 0 before the first window's end */
    uint64_t gap_r, gap_end; /* the frame the gaps were last read in, and its GPU end */
    FpWindow w;
    bool untold; /* there was a window that the log did not keep (fp_window_untold) */
} g_fp;

/* The sets of render targets and compute shaders, and what was done with them. */
static O2nPassTable g_passes;

/* What is being recorded on the queue that presents. */
static struct {
    uint64_t frame;  /* the presents so far */
    bool open;       /* inside a timed submit */
    bool over;       /* it had no room for a bind's mark */
    uint32_t cur;    /* the entry that work goes to now: rt_cur or a compute shader */
    uint32_t rt_cur; /* the bound targets' entry */
    /* This frame's binds of each shape, for O2nPassShape.nth. */
    struct {
        uint64_t frame;
        uint32_t used;
        O2nPassShape shape[FP_NTH_SHAPES];
        uint8_t n[FP_NTH_SHAPES];
    } nth;
} g_now;

/* The place of frame no in the ring. Another frame may have it by now. */
static FpFrame *fp_frame(uint64_t no)
{
    return &g_fp.ring[no % FP_RING];
}

/* Where one report's marks of frame no begin in the block. */
static uint32_t fp_marks_at(uint64_t no, uint32_t report)
{
    return (report * FP_RING + (uint32_t)(no % FP_RING)) * g_fp.cap;
}

/* The frame's turn to go without pass timestamps. */
static bool fp_bare_turn(uint64_t no)
{
    return no % FP_CONTROL_EVERY == FP_CONTROL_EVERY - 1;
}

/* Has frame no timestamps at binds, and the counters? */
static bool fp_detailed(uint64_t no)
{
    return g_o2n_gfx.diagnostics && !fp_bare_turn(no);
}

/* Is q the queue that presents, with a report under way? */
static inline bool fp_on(const NvnQueueHost *q)
{
    return q == g_fp.queue;
}

/* Entries of the pass table used before this frame have no mark in the ring
   any more. */
static uint64_t fp_keep_after(void)
{
    return g_now.frame > FP_RING ? g_now.frame - FP_RING : 0;
}

/* Has a mark of this kind its place in frame f, and is it one to make? Nothing
   is marked between a submit without a start and the next. */
static bool fp_mark_place(const FpFrame *f, uint32_t kind, uint8_t from)
{
    const uint32_t left = g_fp.cap - f->marks;
    const bool was_open = g_now.open;
    switch (kind) {
    case O2N_PT_SUBMIT_START:
        /* The submit before may still be open, if deko3d failed in it. */
        g_now.over = false;
        g_now.open = left >= 2; /* this one and the end */
        g_fp.w.untimed += !g_now.open;
        return g_now.open;
    case O2N_PT_BIND:
        /* Without room, the work from here to the end of the submit is of
           several sets. */
        g_now.over |= was_open && left < 2;
        return was_open && left >= 2;
    default: /* its end; an early list goes on with a start, a bind and an end */
        g_now.open = was_open && left < (from == O2N_PT_FROM_SUBMIT ? 1 : 4);
        return was_open && !g_now.open;
    }
}

/* A timestamp on the queue that presents: a submit's start or end, or a bind
   within. from: O2N_PT_FROM_*, for an early list's end and the start after it.
   False without one. */
static bool fp_mark(NvnQueueHost *q, uint32_t kind, uint8_t from)
{
    static const DkCounter k_reports[FP_REPORTS] = {
        DkCounter_Timestamp,
        [1 + O2N_PT_CTR_CLIP_OUT] = DkCounter_ClipperOutputPrimitives,
        [1 + O2N_PT_CTR_CLIP_IN] = DkCounter_ClipperInputPrimitives,
        [1 + O2N_PT_CTR_PRIMS] = DkCounter_InputPrimitives,
        [1 + O2N_PT_CTR_VERTS] = DkCounter_InputVertices,
        [1 + O2N_PT_CTR_FS] = DkCounter_FragmentShaderInvocations,
        [1 + O2N_PT_CTR_VS] = DkCounter_VertexShaderInvocations,
    };
    FpFrame *const f = fp_frame(g_now.frame);
    if (!g_o2n_gfx.frame_timestamps || !fp_on(q) || !fp_mark_place(f, kind, from)) {
        return false;
    }
    const bool detailed = fp_detailed(g_now.frame);
    const uint32_t k = f->marks++;
    f->mark_kind[k] = (uint8_t)kind;
    f->mark_set[k] = (uint8_t)(!detailed ? FP_NO_SET : g_now.over ? O2N_PT_LATE : g_now.cur);
    f->mark_from[k] = (uint8_t)(from | (q->rs.unshown ? O2N_PT_FROM_UNSHOWN : 0));
    g_passes.e[g_now.cur].last = g_now.frame; /* named in the ring: not to be reused */
    for (uint32_t i = 0; i < (detailed ? FP_REPORTS : 1); i++) {
        mark_report(q, &g_fp.marks, k_reports[i], fp_marks_at(g_now.frame, i) + k);
    }
    return true;
}

/* draw_timing (o2n/passtime.h): GPU time by draw. One frame in DS_EVERY has a
   timestamp and the vertex and pixel shader counters before each draw on the
   queue that presents, and wherever else the work changes. The tiled cache
   flush of each report makes that frame slower than others: the summary says
   how long it was. Here is what the replay does for it, draw_timing.c has the
   rest. */
enum {
    DS_EVERY = FP_WINDOW / 4, /* so a summary has four */
    DS_MARKS = 4096,          /* in one frame at most */
    DS_REPORTS = 1 + O2N_DT_CTRS, /* at each mark */
    DS_LINES = 24, /* a summary's lines of draws */
    DS_PASS_LINES = 16, /* and of passes */
};

static struct {
    MarkBlock marks; /* DS_REPORTS x DS_MARKS */
    enum { DS_IDLE, DS_RECORDING, DS_RECORDED } state; /* of the frame below */
    uint64_t frame;
    bool open; /* inside one of its submits */
    bool full; /* it has no room left: the draws to come are not timed */
    uint32_t n;             /* its marks: */
    uint16_t ent[DS_MARKS]; /* the draw entry whose work starts there */
    bool start[DS_MARKS];   /* a submit's start */
    /* The frames read. */
    O2nDrawTable dt;
    uint64_t dropped; /* frames given up, as the GPU took too long */
} g_ds;

static void ds_put(NvnQueueHost *q, uint16_t ent, bool start)
{
    static const DkCounter k_reports[DS_REPORTS] = {
        DkCounter_Timestamp,
        [1 + O2N_DT_CTR_VS] = DkCounter_VertexShaderInvocations,
        [1 + O2N_DT_CTR_FS] = DkCounter_FragmentShaderInvocations,
    };
    const uint32_t k = g_ds.n++;
    g_ds.start[k] = start;
    g_ds.ent[k] = ent;
    for (uint32_t i = 0; i < DS_REPORTS; i++) {
        mark_report(q, &g_ds.marks, k_reports[i], i * DS_MARKS + k);
    }
}

/* In a timed frame, inside a submit: work of entry ent starts here
   (O2N_DT_NONE: no draw's). Two marks stay free for the submit's end; the last
   one before them ends the draw it follows, and nothing after it is timed. */
static void ds_mark(NvnQueueHost *q, uint16_t ent)
{
    if (g_ds.state != DS_RECORDING || !g_ds.open || g_ds.full) {
        return;
    }
    g_ds.full = g_ds.n + 3 > DS_MARKS;
    ds_put(q, g_ds.full ? O2N_DT_NONE : ent, false);
}

/* The replay begins a submit on q, or is through with it. */
static void ds_submit(NvnQueueHost *q, bool begins)
{
    if (g_ds.state != DS_RECORDING || !fp_on(q)) {
        return;
    }
    if (begins) {
        g_ds.full |= g_ds.n + 3 > DS_MARKS;
        if (!g_ds.full) {
            g_ds.open = true;
            ds_put(q, O2N_DT_NONE, true);
        }
    } else if (g_ds.open) {
        g_ds.open = false;
        ds_put(q, O2N_DT_NONE, false);
    }
}

/* A draw of the set of now with these shaders is next, or a dispatch (vs 0).
   False: the frame is timed, but that is not. */
static bool ds_work(NvnQueueHost *q, uint64_t vs, uint64_t ps)
{
    if (g_ds.state != DS_RECORDING) {
        return true;
    }
    if (!g_ds.open || g_ds.full) {
        return false;
    }
    const uint16_t e =
        o2n_dt_find(&g_ds.dt, &(O2nDrawKind){(uint8_t)g_now.cur, vs, ps}, g_now.frame);
    ds_mark(q, e); /* also without an entry: it ends the draw before */
    return e != O2N_DT_NONE;
}

/* Does anybody read the pass table: a summary (info lines are on), or pass
   timestamps? If not, draws, dispatches and binds are not entered in it, which
   saves the service thread the time. */
static inline bool fp_read_by_any(void)
{
    return (__atomic_load_n(&g_rx.bits, __ATOMIC_RELAXED) & (RX_FR | RX_DIAG)) != 0;
}

/* How often this frame has bound targets of that shape already: passes that
   draw into targets of one shape get an entry each. */
static uint32_t fp_nth(const O2nPassShape *shape)
{
    if (g_now.nth.frame != g_now.frame) {
        g_now.nth.frame = g_now.frame;
        g_now.nth.used = 0;
    }
    for (uint32_t i = 0; i < g_now.nth.used; i++) {
        if (memcmp(&g_now.nth.shape[i], shape, sizeof(*shape)) == 0) {
            const uint32_t before = g_now.nth.n[i]++;
            return before < FP_NTH_MAX ? before : FP_NTH_MAX;
        }
    }
    if (g_now.nth.used < FP_NTH_SHAPES) {
        g_now.nth.shape[g_now.nth.used] = *shape;
        g_now.nth.n[g_now.nth.used++] = 1;
    }
    return 0;
}

/* Work goes to entry e from here on; what came before is ended by a mark. */
static void fp_switch(NvnQueueHost *q, uint32_t e)
{
    if (e == g_now.cur) {
        return;
    }
    if (fp_detailed(g_now.frame)) {
        (void)fp_mark(q, O2N_PT_BIND, O2N_PT_FROM_SUBMIT);
    }
    g_now.cur = e;
}

static uint32_t fp_entry(const O2nPassShape *shape)
{
    return o2n_pt_find(&g_passes, shape, g_now.frame, fp_keep_after());
}

/* The replay bound n colour targets on q, the first and the depth target of
   these texture slots (0: none): the work before was of others. */
static void fp_bind(NvnQueueHost *q, uint32_t n, uint32_t colour_slot, uint32_t depth_slot)
{
    if (!fp_on(q)) {
        return;
    }
    g_fp.w.binds++;
    ds_mark(q, O2N_DT_NONE);
    /* Also if the same set is bound again: each bind is timed. */
    if (g_now.open && fp_detailed(g_now.frame)) {
        g_fp.w.binds_untimed += !fp_mark(q, O2N_PT_BIND, O2N_PT_FROM_SUBMIT);
    }
    if (!fp_read_by_any()) {
        return;
    }
    const NvnTexHost *colour = nvn_tex_host(colour_slot);
    const NvnTexHost *depth = nvn_tex_host(depth_slot);
    O2nPassShape shape = {.w = g_rt.w,
                          .h = g_rt.h,
                          .cfmt = colour ? colour->format : 0,
                          .dfmt = depth ? depth->format : 0,
                          .ncolor = n};
    shape.nth = fp_nth(&shape);
    g_now.cur = g_now.rt_cur = fp_entry(&shape);
    g_passes.e[g_now.cur].binds++;
}

/* A dispatch on q of the shader with that key (0: not known). A compute shader
   has an entry as render targets do, for the dispatches up to the next draw,
   bind or other compute shader. */
static void fp_dispatch(NvnQueueHost *q, uint64_t key, const uint32_t groups[3])
{
    if (fp_on(q) && fp_read_by_any()) {
        const O2nPassShape shape = {.cs = key ? key : 1};
        fp_switch(q, fp_entry(&shape));
        (void)ds_work(q, 0, shape.cs);
        const uint64_t slice = (uint64_t)groups[0] * groups[1];
        o2n_pt_dispatch(&g_passes, g_now.cur, slice * groups[2]);
    }
}

static inline uint32_t fp_round(float f)
{
    return f > 0.0f ? (uint32_t)(f + 0.5f) : 0;
}

/* A draw about to be recorded on q, with the shaders draw_ready found. */
static void fp_draw(NvnQueueHost *q)
{
    if (!fp_on(q) || !fp_read_by_any()) {
        return;
    }
    fp_switch(q, g_now.rt_cur);
    const uint64_t vs = q->rs.prog.key_vs, ps = q->rs.prog.key_ps;
    g_ds.dt.lost += !ds_work(q, vs, ps);
    o2n_pt_draw(&g_passes, g_now.cur, ps);
    o2n_pt_draw_vs(&g_passes, g_now.cur, vs);
    const DkViewport *const vp = &q->rs.view.port[0];
    o2n_pt_draw_vp(&g_passes, g_now.cur, fp_round(vp->width), fp_round(vp->height));
}

/* A barrier with these NVN bits on q. */
static void fp_barrier(const NvnQueueHost *q, uint32_t bits)
{
    if (!fp_on(q)) {
        return;
    }
    g_passes.e[g_now.cur].barriers++;
    const bool asked = (bits & NVN_BARRIER_INVALIDATE_L2_CACHE) != 0;
    const uint32_t reads = NVN_BARRIER_INVALIDATE_TEXTURE | NVN_BARRIER_INVALIDATE_SHADER;
    const bool added = g_barrier_l2.on && (bits & reads);
    g_fp.w.l2_asked += asked;
    g_fp.w.l2 += asked || added;
}

/* A clear about to be recorded on q: work of the bound targets, as a draw is. */
static void fp_clear(NvnQueueHost *q)
{
    if (fp_on(q)) {
        ds_mark(q, O2N_DT_NONE); /* the draw before ends here */
        fp_switch(q, g_now.rt_cur);
        g_passes.e[g_now.cur].clears++;
    }
}

/* A copy: it stays with what its GPU time is charged to. */
static void fp_copy(NvnQueueHost *q)
{
    if (fp_on(q)) {
        ds_mark(q, O2N_DT_NONE);
        g_passes.e[g_now.cur].copies++;
    }
}

/* For the lines below: a value as the printf argument of %lu, one in tenths
   as those of %lu.%lu, one in hundredths as those of %lu.%02lu. The last two
   evaluate v twice. */
#define UL(v) ((unsigned long)(v))
#define TENTHS(v) UL((v) / 10), UL((v) % 10)
#define HUNDREDTHS(v) UL((v) / 100), UL((v) % 100)

/* CPU ticks or ns summed over n frames, in tenths of a millisecond a frame. */
static uint64_t ns_ms10(uint64_t ns, uint64_t n)
{
    return ns / n / 100000u;
}

static uint64_t ms10(uint64_t ticks, uint64_t n)
{
    return ns_ms10(armTicksToNs(ticks), n);
}

/* CPU ticks in whole milliseconds, for %lu. */
static unsigned long fp_ms(uint64_t ticks)
{
    return UL(ms10(ticks, 1) / 10);
}

/* What a running total grew by since the last call for it. */
static uint64_t grown(uint64_t *last, uint64_t now)
{
    const uint64_t by = now - *last;
    *last = now;
    return by;
}

static uint64_t grown_at(uint64_t *last, const uint64_t *total)
{
    return grown(last, __atomic_load_n(total, __ATOMIC_RELAXED));
}

/* GPU ticks over n frames, in tenths of a millisecond a frame; in tenths of
   1000 ticks as long as no window has given the rate. */
static uint64_t gpu_ms10(uint64_t ticks, uint64_t n)
{
    return ticks / n * 10 / (g_fp.tpm ? g_fp.tpm : 1000);
}

/* GPU ticks over n frames, in hundredths of a millisecond a frame. */
static uint64_t gpu_ms100(uint64_t ticks, uint64_t n)
{
    return ticks * 100 / n / (g_fp.tpm ? g_fp.tpm : 1);
}

/* In microseconds, 0 as long as the rate is not known. */
static uint64_t fp_gpu_us(uint64_t ticks)
{
    return g_fp.tpm ? ticks * 1000 / g_fp.tpm : 0;
}

/* A line put together from parts. What does not fit is cut off. */
typedef struct {
    char *s;
    size_t size, len;
} Text;

static Text text_in(char *buf, size_t size)
{
    buf[0] = 0;
    return (Text){buf, size, 0};
}

static __attribute__((format(printf, 2, 3))) void text_add(Text *t, const char *fmt, ...)
{
    if (t->len + 1 >= t->size) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(t->s + t->len, t->size - t->len, fmt, ap);
    va_end(ap);
    if (n > 0) {
        t->len += (size_t)n;
        t->len = t->len < t->size ? t->len : t->size - 1;
    }
}

/* Is there room for a part of up to n characters? */
static bool text_room(const Text *t, size_t n)
{
    return t->len + n < t->size;
}

/* The n call kinds with the most service time in ns[], most first, NC_OPS
   where there is none. Presents and sync polls are left out: they have their
   own figures. */
static void fp_top_ops(const uint64_t ns[NC_OPS], uint32_t *top, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        top[i] = NC_OPS;
    }
    for (uint32_t op = 0; op < NC_OPS; op++) {
        if (op == NC_PRESENT || op == NC_SYNC_POLL || !ns[op]) {
            continue;
        }
        uint32_t at = n;
        while (at > 0 && (top[at - 1] == NC_OPS || ns[op] > ns[top[at - 1]])) {
            at--;
            if (at + 1 < n) {
                top[at + 1] = top[at];
            }
        }
        if (at < n) {
            top[at] = op;
        }
    }
}

/* What a site of WriteTexels or ReadTexels did in a window. */
typedef struct {
    const NvnTexelSite *site;
    uint64_t calls, texels, ns;
} TexelUse;

static void fp_texel_site_line(const TexelUse *u, uint64_t frames)
{
    static const char *const k_how[] = {"linear, a CPU copy", "block-linear, a GPU copy waited for",
                                        "block-linear, read on the CPU"};
    const NvnTexelSite *const e = u->site;
    const uint32_t how = e->kind >> 1;
    const uint64_t us = frames ? u->ns / frames / 1000u : 0;
    const uint64_t c100 = frames ? u->calls * 100 / frames : 0;
    char from[48];
    o2n_gate_describe(e->lr, from, sizeof(from));
    O2N_INFO("frame pacing:   %lu calls (%lu.%02lu a frame) with %lu texels, %lu.%03lu ms a "
             "frame: %s %s texture %u (%ux%u, format 0x%x), %s; the last region was %ux%u; %lu "
             "calls since the start",
             UL(u->calls), HUNDREDTHS(c100), UL(u->texels), UL(us / 1000), UL(us % 1000), from,
             e->kind & 1 ? "reads" : "writes", e->slot, e->width, e->height, e->format,
             k_how[how <= 2 ? how : 0], e->rw, e->rh,
             UL(__atomic_load_n(&e->calls_all, __ATOMIC_RELAXED)));
}

/* NvnTexelSite.state: a game thread fills a free site in and makes it ready. */
enum { SITE_FREE, SITE_FILLING, SITE_READY };

static void texel_site_free(NvnTexelSite *e)
{
    uint32_t from = SITE_READY;
    (void)__atomic_compare_exchange_n(&e->state, &from, SITE_FREE, false, __ATOMIC_ACQ_REL,
                                      __ATOMIC_RELAXED);
}

/* The game's calls to WriteTexels and ReadTexels by where they come from
   (nvn_priv.h NvnTexelSite): the busiest six of the window, and the counts
   start again.
     A site without a call in the window makes room, or the uploads of one
   loading screen would fill the table for good. A game thread that finds the
   site at that moment may be counted wrong, which is fine here. */
static void fp_texel_sites_log(uint64_t frames)
{
    enum { LINES = 6 };
    TexelUse top[LINES]; /* most calls first */
    uint32_t used = 0;
    for (NvnTexelSite *e = g_nvn_texel_sites; e < g_nvn_texel_sites + NVN_TEXEL_SITES; e++) {
        if (__atomic_load_n(&e->state, __ATOMIC_ACQUIRE) != SITE_READY) {
            continue;
        }
        TexelUse u = {.site = e, .calls = __atomic_exchange_n(&e->calls, 0, __ATOMIC_RELAXED)};
        if (!u.calls) {
            texel_site_free(e);
            continue;
        }
        u.texels = __atomic_exchange_n(&e->texels, 0, __ATOMIC_RELAXED);
        u.ns = __atomic_exchange_n(&e->ns, 0, __ATOMIC_RELAXED);
        uint32_t at = used < LINES ? used : LINES;
        used++;
        while (at && top[at - 1].calls < u.calls) {
            if (at < LINES) {
                top[at] = top[at - 1];
            }
            at--;
        }
        if (at < LINES) {
            top[at] = u;
        }
    }
    const uint64_t full = __atomic_exchange_n(&g_nvn_texel_sites_full, 0, __ATOMIC_RELAXED);
    if (used || full) {
        O2N_INFO("frame pacing: WriteTexels and ReadTexels were called from %u place(s)%s; those "
                 "with the most calls:",
                 used, full ? ", and from more that the table had no room for" : "");
    }
    for (uint32_t i = 0; i < used && i < LINES; i++) {
        fp_texel_site_line(&top[i], frames);
    }
}

/* The name of entry i of the pass table. */
static void fp_pass_name(uint32_t i, char *name, size_t size)
{
    const O2nPassEnt *const e = &g_passes.e[i];
    const O2nPassShape *const s = &e->shape;
    Text t = text_in(name, size);
    if (i == O2N_PT_NONE) {
        text_add(&t, "before the first render-target bind");
    } else if (i == O2N_PT_OTHER) {
        text_add(&t, "sets that found no entry (%u kept)", O2N_PT_SHAPES - O2N_PT_FIRST);
    } else if (i == O2N_PT_LATE) {
        text_add(&t, "whatever came after a frame's last timestamp");
    } else if (s->cs) {
        text_add(&t, "compute shader %016lx", UL(s->cs));
    } else {
        /* Targets the game makes anew at each resolution step share an entry:
           the sizes they had since the last summary, once there were two. */
        const Size2 lo = {e->sizes.min.w, e->sizes.min.h}, hi = {e->sizes.max.w, e->sizes.max.h};
        const bool several = hi.w && (lo.w != hi.w || lo.h != hi.h);
        if (several) {
            text_add(&t, "%ux%u..%ux%u", lo.w, lo.h, hi.w, hi.h);
        } else {
            text_add(&t, "%ux%u", s->w, s->h);
        }
        if (s->ncolor) {
            text_add(&t, " %u colour (0x%x)%s", s->ncolor, s->cfmt, s->dfmt ? " + depth" : "");
        } else {
            text_add(&t, " depth only (0x%x)", s->dfmt);
        }
        text_add(&t, " #%u", s->nth + 1);
    }
}
