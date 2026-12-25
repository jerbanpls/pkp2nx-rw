/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- frame pacing ------------------------------------------------------------ */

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
#define FP_RING 16u
#define FP_LAG 8u
/* A long frame's line of profile probes begins this many frames earlier. */
#define FP_PROBE_BACK 4u
_Static_assert(FP_PROBE_BACK < FP_RING - FP_LAG, "the ring still has the probes of the frames "
                                                 "before a long one");
/* Timestamps a frame has room for: 256 are enough for submits and early
   lists, not for the binds and compute shaders of a busy frame. In a frame
   that runs out, the rest is O2N_PT_LATE's. */
#define FP_MARKS 256u
#define FP_MARKS_DIAG 768u
#define FP_REPORTS (1u + O2N_PT_CTRS) /* of each mark: the timestamp and the counters */
#define FP_PASS_LINES 32u             /* sets and compute shaders in a summary */
#define FP_NTH_MAX 15u                /* binds of one shape in a frame told apart */
#define FP_NTH_SHAPES 48u             /* shapes counted for that */
#define FP_CONTROL_EVERY 16u
#define FP_NO_SET 0xFFu /* the set of a mark in a frame without pass timestamps */
#define FP_WINDOW 600u
#define FP_PARTIAL_MIN 60u /* o2n_nvn_window_flush: fewer frames are not summed up */
#define FP_HITCH_MS 100u
#define FP_HITCH_LINES 16u /* long frames told in a window */
/* SVCs of the game counted by number: ArbitrateLock and Unlock, the address
   waits under light events and job queues, and SleepThread for yields. */
#define FP_SVC_KINDS 5u
static const uint8_t k_fp_svc[FP_SVC_KINDS] = {0x1A, 0x1B, 0x34, 0x35, 0x0B};

/* What the GPU writes for a counter report. */
typedef struct {
    uint64_t value, ts;
} FpMark;

/* A block for such reports, GPU cached and CPU uncached. */
typedef struct {
    volatile FpMark *cpu;
    DkGpuAddr gpu;
} MarkBlock;

static bool marks_make(MarkBlock *b, uint32_t count)
{
    const uint32_t size = count * (uint32_t)sizeof(FpMark);
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, g_nvn.dev, size);
    maker.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    DkMemBlock mem = memblock_create(&maker);
    if (!mem) {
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

/* The busiest game threads of the last CPU report (fp_cpu_log). Presents note
   their CPU time, for the lines of a long frame. */
enum { FP_FRAME_TOP = 8 };
static struct {
    Handle h;
    uint64_t id; /* the thread's */
} g_fp_top[FP_FRAME_TOP];

/* What a present notes of its frame. */
typedef struct {
    uint64_t no;   /* the presents before it */
    uint64_t tick; /* its present on the CPU, when all below was noted */
    uint64_t tot[TOT_COUNT];
    uint64_t topc[FP_FRAME_TOP]; /* ticks g_fp_top's threads ran, 0: not readable */
    uint32_t probe[O2N_PROBE_SLOTS]; /* the profile probes' hits so far */
    /* The longest since the present before: a service call, a memory callback,
       a request to a system service (o2n/ipc.h). Ticks. */
    uint64_t wait_max, cb_max, ipc_long;
    uint32_t ipc_handle, ipc_cmd;
    uint32_t marks;  /* its timestamps */
    uint32_t group;  /* the frames it ended for the present gate, 0: none */
    bool l2, cs, tb; /* gpu_barrier_l2, gpu_clear_skip, gpu_target_barrier were on */
    bool valid;      /* presented */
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
    uint64_t probe[O2N_PROBE_SLOTS];
    uint32_t probe_frames[O2N_PROBE_SLOTS]; /* frames with a hit */
    uint64_t busy;    /* GPU ticks */
    uint64_t late;    /* frames without readable timestamps */
    uint64_t untimed; /* submits without room for theirs */
    /* The busy ticks again, without [0] and with [1] pass timestamps. */
    uint64_t with_frames[2], with_busy[2];
    uint64_t gpu0, gpu1, tick0, tick1; /* first and last frame end on GPU and CPU */
    /* A frame's GPU end less its present, both in ns: how far the GPU is
       behind, if both clocks began at one time. Games do rely on that (one
       may subtract a CPU tick from a GPU report's time). */
    int64_t clk_min, clk_max;
    uint64_t clk_n;
    uint64_t binds, binds_untimed;
    uint64_t l2, l2_asked; /* barriers that flushed the L2 cache; that asked for it */
    uint64_t l2_frames, cs_frames, tb_frames; /* frames with those switches on */
    /* GPU ticks without timed work on the queue: before early lists (and
       the part of that in frames not shown), between the game's submits,
       and from one frame's end to the next one's start. */
    uint64_t gap_n, gap_split, gap_split_un, gap_submit, edge_n, gap_edge;
} FpWindow;

static struct {
    MarkBlock marks; /* FP_REPORTS x FP_RING x cap */
    uint32_t cap;    /* a frame's marks: FP_MARKS or FP_MARKS_DIAG */
    bool failed;     /* no memory for the block: no report */
    uint32_t q;      /* the slot of the queue that presents */
    uint64_t frame;  /* the frame being recorded */
    FpFrame f[FP_RING];
    uint64_t tpm; /* GPU ticks in a CPU millisecond, 0 before the first window's end */
    uint32_t hitches;
    /* Of each mark: O2N_PT_ kind, the set or shader whose work it ends, and
       for a submit's start where that came from. The last is for the gaps
       report only, not for what the game's resolution controller is told. */
    uint8_t kind[FP_RING][FP_MARKS_DIAG], shape[FP_RING][FP_MARKS_DIAG];
    uint8_t from[FP_RING][FP_MARKS_DIAG];
    bool open;       /* inside a timed submit */
    bool over;       /* it had no room for a bind's mark */
    uint32_t cur;    /* the entry of pt that work goes to now: rt_cur or a compute shader */
    uint32_t rt_cur; /* the bound targets' entry */
    O2nPassTable pt;
    /* This frame's binds of each shape, for O2nPassShape.nth. */
    struct {
        uint64_t frame;
        uint32_t used;
        O2nPassShape shape[FP_NTH_SHAPES];
        uint8_t n[FP_NTH_SHAPES];
    } nth;
    uint64_t gap_r, gap_end; /* the frame the gaps were last read in, and its GPU end */
    FpWindow w;
} g_fp;

static FpFrame *fp_cur(void)
{
    return &g_fp.f[g_fp.frame % FP_RING];
}

/* The frame's turn to go without pass timestamps. */
static bool fp_control_slot(uint64_t frame)
{
    return (frame + 1) % FP_CONTROL_EVERY == 0;
}

static bool fp_control(uint64_t frame)
{
    return fp_control_slot(frame) || !g_o2n_gfx.diagnostics;
}

/* Is q the queue that presents, with a report under way? */
static bool fp_queue(const NvnQueueHost *q)
{
    return g_fp.marks.cpu && g_fp.q == (uint32_t)(q - g_nvn.queues) + 1;
}

/* Entries of the pass table used before this frame have no mark in the ring
   any more. */
static uint64_t fp_keep_after(void)
{
    return g_fp.frame > FP_RING ? g_fp.frame - FP_RING : 0;
}

/* Whether a mark of this kind has its place in frame f, and is one to make: a
   start and a bind leave room for the submit's end, and nothing is marked
   between a submit without a start and the next. */
static bool fp_mark_place(const FpFrame *f, uint32_t kind)
{
    const uint32_t after = f->marks + (kind == O2N_PT_SUBMIT_END ? 1 : 2);
    const bool room = after <= g_fp.cap;
    if (kind == O2N_PT_SUBMIT_START) {
        /* The submit before may still be open, if deko3d failed in it. */
        g_fp.open = room;
        g_fp.over = false;
        g_fp.w.untimed += !room;
        return room;
    }
    const bool was_open = g_fp.open;
    if (was_open && room && kind == O2N_PT_SUBMIT_END) {
        g_fp.open = false;
    }
    if (was_open && !room && kind == O2N_PT_BIND) {
        /* From here to the end of the submit the work is of several sets. */
        g_fp.over = true;
    }
    return was_open && room;
}

/* A timestamp on the queue that presents: a submit's start or end, or a bind
   within. False without one. */
static bool fp_mark(NvnQueueHost *q, uint32_t kind)
{
    static const DkCounter k_counters[O2N_PT_CTRS] = {
        [O2N_PT_CTR_CLIP_OUT] = DkCounter_ClipperOutputPrimitives,
        [O2N_PT_CTR_CLIP_IN] = DkCounter_ClipperInputPrimitives,
        [O2N_PT_CTR_PRIMS] = DkCounter_InputPrimitives,
        [O2N_PT_CTR_VERTS] = DkCounter_InputVertices,
        [O2N_PT_CTR_FS] = DkCounter_FragmentShaderInvocations,
        [O2N_PT_CTR_VS] = DkCounter_VertexShaderInvocations,
    };
    if (!g_o2n_gfx.frame_timestamps || !fp_queue(q) || !fp_mark_place(fp_cur(), kind)) {
        return false;
    }
    const uint32_t slot = (uint32_t)(g_fp.frame % FP_RING), k = fp_cur()->marks++;
    const uint32_t at = slot * g_fp.cap + k;
    const bool counters = !fp_control(g_fp.frame);
    uint32_t set = FP_NO_SET;
    if (counters) {
        set = g_fp.over ? O2N_PT_LATE : g_fp.cur;
    }
    g_fp.shape[slot][k] = (uint8_t)set;
    g_fp.kind[slot][k] = (uint8_t)kind;
    g_fp.from[slot][k] =
        (uint8_t)(O2N_PT_FROM_SUBMIT | (q->rs.unshown ? O2N_PT_FROM_UNSHOWN : 0));
    g_fp.pt.e[g_fp.cur].last = g_fp.frame; /* named in the ring: not to be reused */
    mark_report(q, &g_fp.marks, DkCounter_Timestamp, at);
    for (uint32_t c = 0; counters && c < O2N_PT_CTRS; c++) {
        mark_report(q, &g_fp.marks, k_counters[c], (c + 1) * FP_RING * g_fp.cap + at);
    }
    return true;
}

/* Where the submit start just marked came from (O2N_PT_FROM_*). */
static void fp_mark_from(uint8_t from)
{
    const uint32_t n = fp_cur()->marks;
    if (n) {
        uint8_t *last = &g_fp.from[g_fp.frame % FP_RING][n - 1];
        *last = (uint8_t)((*last & O2N_PT_FROM_UNSHOWN) | from);
    }
}

/* Ends the timed part of a submit at an early list, unless there is no room
   for the next part's marks as well. */
static bool fp_split_end(NvnQueueHost *q)
{
    return fp_queue(q) && g_fp.open && fp_cur()->marks + 4 <= g_fp.cap &&
           fp_mark(q, O2N_PT_SUBMIT_END);
}

/* Nobody reads the pass table: no summary (info lines are off) and no pass
   timestamps. Then draws, dispatches and binds are not entered in it, which
   saves the service thread the time. */
static bool fp_unread(void)
{
    return (__atomic_load_n(&g_rx.bits, __ATOMIC_RELAXED) & (RX_DIAG | RX_FR)) == 0;
}

/* How often this frame has bound targets of that shape already: passes that
   draw into targets of one shape get an entry each. */
static uint32_t fp_nth(const O2nPassShape *shape)
{
    if (g_fp.nth.frame != g_fp.frame) {
        g_fp.nth.frame = g_fp.frame;
        g_fp.nth.used = 0;
    }
    for (uint32_t i = 0; i < g_fp.nth.used; i++) {
        if (memcmp(&g_fp.nth.shape[i], shape, sizeof(*shape)) == 0) {
            const uint32_t before = g_fp.nth.n[i]++;
            return before < FP_NTH_MAX ? before : FP_NTH_MAX;
        }
    }
    if (g_fp.nth.used < FP_NTH_SHAPES) {
        g_fp.nth.shape[g_fp.nth.used] = *shape;
        g_fp.nth.n[g_fp.nth.used++] = 1;
    }
    return 0;
}

/* The replay bound render targets on q: the work before was of others. */
static void fp_bind(NvnQueueHost *q, const RecRenderTargets *r, uint32_t n, bool has_depth)
{
    const bool ours = fp_queue(q);
    if (!ours) {
        return;
    }
    g_fp.w.binds++;
    ds_mark(q, O2N_DT_NONE, DS_MID);
    if (g_fp.open && !fp_control(g_fp.frame)) {
        g_fp.w.binds_untimed += !fp_mark(q, O2N_PT_BIND);
    }
    if (fp_unread()) {
        return;
    }
    const NvnTexHost *colour = n ? nvn_tex_host(r->color[0].tex) : NULL;
    const NvnTexHost *depth = has_depth ? nvn_tex_host(r->depth.tex) : NULL;
    O2nPassShape shape = {.w = g_rt_w,
                          .h = g_rt_h,
                          .cfmt = colour ? colour->format : 0,
                          .dfmt = depth ? depth->format : 0,
                          .ncolor = n};
    shape.nth = fp_nth(&shape);
    const uint32_t e = o2n_pt_find(&g_fp.pt, &shape, g_fp.frame, fp_keep_after());
    g_fp.cur = g_fp.rt_cur = e;
    g_fp.pt.e[e].binds++;
}

/* Work goes to entry e from here on; what came before is ended by a mark. */
static void fp_switch(NvnQueueHost *q, uint32_t e)
{
    if (e != g_fp.cur) {
        if (g_fp.open && !fp_control(g_fp.frame)) {
            (void)fp_mark(q, O2N_PT_BIND);
        }
        g_fp.cur = e;
    }
}

static void ds_draw(NvnQueueHost *q, uint64_t vs, uint64_t ps);
static void ds_dispatch(NvnQueueHost *q, uint64_t key);

/* A dispatch on q of the shader with that key (0: not known). A compute shader
   has an entry as render targets do, for the dispatches up to the next draw,
   bind or other compute shader. */
static void fp_dispatch(NvnQueueHost *q, uint64_t key, const uint32_t groups[3])
{
    const bool counted = fp_queue(q) && !fp_unread();
    if (!counted) {
        return;
    }
    const O2nPassShape shape = {.cs = key ? key : 1};
    fp_switch(q, o2n_pt_find(&g_fp.pt, &shape, g_fp.frame, fp_keep_after()));
    ds_dispatch(q, shape.cs);
    o2n_pt_dispatch(&g_fp.pt, g_fp.cur, (uint64_t)groups[0] * groups[1] * groups[2]);
}

/* The key of the bound program's shader for graphics stage st, 0 if none. */
static uint64_t fp_stage_key(const NvnQueueHost *q, uint32_t st)
{
    const NvnProgHost *p = nvn_prog_host(q->rs.prog.gfx[st]);
    if (!p || p->state != 1) {
        return 0;
    }
    for (uint32_t i = p->n; i-- > 0;) {
        if (p->sh[i] && p->sh[i]->dk_stage == st) {
            return p->sh[i]->key;
        }
    }
    return 0;
}

static inline uint32_t fp_round(float f)
{
    return f > 0.0f ? (uint32_t)(f + 0.5f) : 0;
}

/* A draw about to be recorded on q, with the shaders draw_ready found. */
static void fp_draw(NvnQueueHost *q)
{
    if (!fp_queue(q) || fp_unread()) {
        return;
    }
    const NvnReplayState *rs = &q->rs;
    fp_switch(q, g_fp.rt_cur);
    ds_draw(q, rs->prog.key_vs, rs->prog.key_ps);
    o2n_pt_draw(&g_fp.pt, g_fp.cur, rs->prog.key_ps);
    o2n_pt_draw_vs(&g_fp.pt, g_fp.cur, rs->prog.key_vs);
    const DkViewport *const vp = &rs->view.port[0];
    o2n_pt_draw_vp(&g_fp.pt, g_fp.cur, fp_round(vp->width), fp_round(vp->height));
}

/* A barrier with these NVN bits on q, or a dispatch. */
static void fp_count(const NvnQueueHost *q, bool barrier, uint32_t bits)
{
    O2nPassEnt *const e = fp_queue(q) ? &g_fp.pt.e[g_fp.cur] : NULL;
    if (!e) {
        return;
    }
    e->barriers += barrier;
    e->dispatches += !barrier;
    if (!barrier) {
        return;
    }
    const bool asked = (bits & NVN_BARRIER_INVALIDATE_L2_CACHE) != 0;
    const bool added =
        g_barrier_l2 && (bits & (NVN_BARRIER_INVALIDATE_TEXTURE | NVN_BARRIER_INVALIDATE_SHADER));
    g_fp.w.l2_asked += asked;
    g_fp.w.l2 += asked || added;
}

/* A clear or a copy about to be recorded on q. A clear is work of the bound
   targets, as a draw is; a copy stays with what its GPU time is charged to. */
static void fp_note(NvnQueueHost *q, bool copy)
{
    const bool ours = fp_queue(q);
    if (!ours) {
        return;
    }
    ds_mark(q, O2N_DT_NONE, DS_MID); /* the draw before ends here */
    if (copy) {
        g_fp.pt.e[g_fp.cur].copies++;
    } else {
        fp_switch(q, g_fp.rt_cur);
        g_fp.pt.e[g_fp.cur].clears++;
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

static uint64_t fp_ms(uint64_t ticks)
{
    return armTicksToNs(ticks) / 1000000u;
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

/* GPU ticks in tenths of a millisecond; in tenths of 1000 ticks as long as no
   window has given the rate. */
static uint64_t fp_gpu_x10(uint64_t ticks)
{
    return g_fp.tpm ? ticks * 10 / g_fp.tpm : ticks / 100;
}

/* GPU ticks over n frames, in hundredths of a millisecond a frame. */
static uint64_t gpu_ms100(uint64_t ticks, uint64_t n)
{
    return ticks * 100 / n / (g_fp.tpm ? g_fp.tpm : 1);
}

/* In microseconds, 0 as long as the rate is not known. */
static uint64_t fp_gpu_us(uint64_t ticks)
{
    return g_fp.tpm ? ticks * 1000u / g_fp.tpm : 0;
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

static const char *fp_op_name(uint32_t op)
{
    return op < NC_OPS && k_nc_names[op] ? k_nc_names[op] : "none";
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
        uint32_t ready = 2;
        if (__atomic_load_n(&e->state, __ATOMIC_ACQUIRE) != ready) {
            continue; /* free, or being filled in */
        }
        TexelUse u = {.site = e, .calls = __atomic_exchange_n(&e->calls, 0, __ATOMIC_RELAXED)};
        if (!u.calls) {
            __atomic_compare_exchange_n(&e->state, &ready, 0, false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_RELAXED);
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
    const O2nPassEnt *const e = &g_fp.pt.e[i];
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
        const Size2 lo = {e->sz_min_w, e->sz_min_h}, hi = {e->sz_max_w, e->sz_max_h};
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

/* draw_timing (o2n/passtime.h): GPU time by draw. One frame in DS_EVERY has a
   timestamp and the vertex and pixel shader counters before each draw on the
   queue that presents, and wherever else the work changes. The tiled cache
   flush of each report makes that frame slower than others: the summary says
   how long it was. */
#define DS_EVERY 150u
#define DS_MARKS 4096u                /* in one frame at most */
#define DS_REPORTS (1u + O2N_DT_CTRS) /* at each mark */
enum { DS_LINES = 24, DS_PASS_LINES = 16 }; /* a summary's lines of draws and of passes */

static struct {
    MarkBlock marks; /* DS_REPORTS x DS_MARKS */
    bool failed;
    bool active;  /* the frame being recorded is timed */
    bool open;    /* inside one of its submits */
    bool full;    /* it has no room left: the draws to come are not timed */
    bool pending; /* a frame is waiting to be read */
    uint64_t frame;
    uint32_t n;             /* its marks: */
    uint16_t ent[DS_MARKS]; /* the draw entry whose work starts there */
    bool start[DS_MARKS];   /* a submit's start */
    uint64_t dropped;       /* frames given up, as the GPU took too long */
    uint64_t marks_read;    /* marks of the frames in dt */
    O2nDrawTable dt;
} g_ds;

/* In a timed frame: work of entry ent starts here (O2N_DT_NONE: no draw's).
   Two marks stay free for the submit's end; the last one before them ends the
   draw it follows, and nothing after it is timed. */
static void ds_mark(NvnQueueHost *q, uint16_t ent, int kind)
{
    static const struct {
        uint8_t report, counter;
    } k_reports[] = {
        {0, DkCounter_Timestamp},
        {1 + O2N_DT_CTR_VS, DkCounter_VertexShaderInvocations},
        {1 + O2N_DT_CTR_FS, DkCounter_FragmentShaderInvocations},
    };
    const bool starts = kind == DS_START;
    if (!g_ds.active || !(starts || g_ds.open) || !fp_queue(q)) {
        return;
    }
    if (kind != DS_END) {
        const bool last = !g_ds.full && g_ds.n + 3 > DS_MARKS;
        g_ds.full |= last;
        if (g_ds.full && (starts || !last)) {
            return;
        }
        ent = last ? O2N_DT_NONE : ent;
    }
    g_ds.open = kind != DS_END;
    const uint32_t k = g_ds.n++;
    g_ds.start[k] = starts;
    g_ds.ent[k] = ent;
    for (uint32_t i = 0; i < sizeof(k_reports) / sizeof(k_reports[0]); i++) {
        mark_report(q, &g_ds.marks, (DkCounter)k_reports[i].counter,
                    k_reports[i].report * DS_MARKS + k);
    }
}

/* A draw with these shaders is next. */
static void ds_draw(NvnQueueHost *q, uint64_t vs, uint64_t ps)
{
    const bool room = g_ds.open && !g_ds.full;
    g_ds.dt.lost += g_ds.active && !room;
    if (!g_ds.active || !room) {
        return;
    }
    const uint16_t e = o2n_dt_find(&g_ds.dt, (uint8_t)g_fp.rt_cur, vs, ps, g_fp.frame);
    g_ds.dt.lost += e == O2N_DT_NONE;
    ds_mark(q, e, DS_MID); /* also without an entry: it ends the draw before */
}

/* A dispatch is next: a draw of the shader in fp_dispatch's entry. */
static void ds_dispatch(NvnQueueHost *q, uint64_t key)
{
    const bool timed = g_ds.active && g_ds.open && !g_ds.full;
    ds_mark(q, timed ? o2n_dt_find(&g_ds.dt, (uint8_t)g_fp.cur, 0, key, g_fp.frame) : O2N_DT_NONE,
            DS_MID);
}

/* The block for a timed frame's marks, at the first one. */
static bool ds_ready(void)
{
    if (g_ds.marks.cpu) {
        return true;
    }
    if (!marks_make(&g_ds.marks, DS_REPORTS * DS_MARKS)) {
        O2N_ERR("NVN: draw timing is off, as it got no memory block for its timestamps");
        g_ds.failed = true;
        return false;
    }
    O2N_INFO("NVN: draw timing is on: each draw of one frame in %u gets a timestamp (%u marks "
             "at most), and the frame pacing summaries list those with the most GPU time",
             DS_EVERY, DS_MARKS);
    o2n_dt_init(&g_ds.dt);
    return true;
}

/* Frame g_fp.frame starts: is it one to time? Not in the control slot, whose
   GPU time stands for a frame without reports; the diagnostics setting is not
   needed. */
static void ds_begin(void)
{
    const uint64_t frame = g_fp.frame;
    const bool turn = frame % DS_EVERY == DS_EVERY / 2 && !fp_control_slot(frame);
    const bool can = g_o2n_gfx.draw_timing && !g_ds.pending && !g_ds.failed;
    g_ds.active = turn && can && ds_ready();
    if (g_ds.active) {
        marks_clear(&g_ds.marks, 0, DS_REPORTS * DS_MARKS);
        g_ds.pending = true;
        g_ds.frame = frame;
        g_ds.open = g_ds.full = false;
        g_ds.n = 0;
    }
}

/* At each present: adds up the timed frame when the GPU is done with it, or
   gives it up. */
static void ds_read(void)
{
    static uint64_t ts[DS_MARKS], values[O2N_DT_CTRS][DS_MARKS];
    const uint64_t *counters[O2N_DT_CTRS];
    const uint64_t age = g_ds.pending ? g_fp.frame - g_ds.frame : 0;
    if (age < FP_LAG) {
        return;
    }
    const uint32_t n = g_ds.n;
    const volatile FpMark *m = g_ds.marks.cpu;
    for (uint32_t i = 0; i < n; i++) {
        ts[i] = m[i].ts;
    }
    for (uint32_t c = 0; c < O2N_DT_CTRS; c++) {
        m += DS_MARKS; /* the reports of one counter after another */
        for (uint32_t i = 0; i < n; i++) {
            values[c][i] = m[i].value;
        }
        counters[c] = values[c];
    }
    const O2nDrawStamps stamps = {
        .n = n, .ts = ts, .start = g_ds.start, .draw = g_ds.ent, .ctr = counters};
    if (o2n_dt_charge(&g_ds.dt, &stamps)) {
        g_ds.marks_read += n;
        g_ds.pending = false;
    } else if (age > FP_RING) {
        g_ds.dropped++;
        g_ds.pending = false;
    }
}

/* The draws that took the most GPU time, then the passes: one with many pairs
   of shaders (a G-buffer) is spread over many draw lines. */
static void ds_log(void)
{
    const bool on = g_o2n_gfx.draw_timing && !g_ds.failed;
    if (!on) {
        return;
    }
    O2nDrawTable *const t = &g_ds.dt;
    const uint64_t nf = t->frames;
    if (!nf) {
        O2N_INFO("frame pacing: GPU time by draw: no frame was timed and read since the last "
                 "summary (%lu dropped so far)",
                 UL(g_ds.dropped));
        return;
    }
    O2N_INFO_LONG("frame pacing: GPU time by draw (draw_timing), most first, from %lu frames with "
                  "a timestamp at each draw. They had %lu marks each, which slow them: the GPU "
                  "was busy for %lu.%02lu ms a frame. %lu draws were not timed; dropped so far: "
                  "%lu frames",
                  UL(nf), UL(g_ds.marks_read / nf), HUNDREDTHS(gpu_ms100(t->busy, nf)), UL(t->lost),
                  UL(g_ds.dropped));
    char name[72];
    uint16_t order[DS_LINES];
    const uint32_t draws = o2n_dt_order(t, order, DS_LINES);
    for (uint32_t i = 0; i < draws; i++) {
        const O2nDrawEnt *const e = &t->e[order[i]];
        const uint64_t part = t->busy ? e->ticks * 100 / t->busy : 0;
        fp_pass_name(e->pass, name, sizeof(name));
        O2N_INFO("frame pacing:   %lu.%02lu ms a frame (%lu%%) for %lu.%lu draws in %s, vs %016lx "
                 "ps %016lx, with %luk vertex and %luk pixel shader invocations a frame",
                 HUNDREDTHS(gpu_ms100(e->ticks, nf)), UL(part), TENTHS(e->draws * 10 / nf), name,
                 UL(e->vs), UL(e->ps), UL(e->ctr[O2N_DT_CTR_VS] / nf / 1000),
                 UL(e->ctr[O2N_DT_CTR_FS] / nf / 1000));
    }
    static O2nDrawPassSum passes[256];
    uint64_t in_draws = 0;
    const uint32_t np = o2n_dt_by_pass(t, passes, &in_draws);
    const uint64_t rest = t->busy > in_draws ? t->busy - in_draws : 0;
    O2N_INFO("frame pacing: GPU time by pass in the same frames, most first: all draws of a pass, "
             "or a compute shader's dispatches as its draws. Clears, copies and other work took "
             "%lu.%02lu ms a frame",
             HUNDREDTHS(gpu_ms100(rest, nf)));
    for (uint32_t i = 0; i < np && i < DS_PASS_LINES; i++) {
        const O2nDrawPassSum *p = &passes[i];
        fp_pass_name(p->pass, name, sizeof(name));
        O2N_INFO("frame pacing:   %s took %lu.%02lu ms a frame (%lu%%) for %lu.%lu draws by %u "
                 "shader pairs, which ran %luk times a frame for vertices and %luk times for "
                 "pixels",
                 name, HUNDREDTHS(gpu_ms100(p->ticks, nf)),
                 UL(t->busy ? p->ticks * 100 / t->busy : 0), TENTHS(p->draws * 10 / nf),
                 p->entries, UL(p->ctr[O2N_DT_CTR_VS] / nf / 1000),
                 UL(p->ctr[O2N_DT_CTR_FS] / nf / 1000));
    }
    o2n_dt_reset(t, fp_keep_after());
    g_ds.marks_read = 0;
}
