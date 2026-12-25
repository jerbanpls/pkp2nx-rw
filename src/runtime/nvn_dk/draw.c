/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* What the frame timings hear of the replay's work, told right before it is
   recorded. pacing.c and log_gpu.c have them: those need the replay's own
   tables, so they come after it. */
static void fp_bind(NvnQueueHost *q, uint32_t n, uint32_t colour_slot, uint32_t depth_slot);
static void fp_draw(NvnQueueHost *q);
static void fp_dispatch(NvnQueueHost *q, uint64_t key, const uint32_t groups[3]);
static void fp_clear(NvnQueueHost *q);
static void fp_copy(NvnQueueHost *q);
static void fp_barrier(const NvnQueueHost *q, uint32_t bits);
static DkGpuAddr oq_start(NvnQueueHost *q, uint64_t key);
static void oq_end(NvnQueueHost *q, DkGpuAddr end);
static void oq_big(void);

/* --- draws and program binds -------------------------------------------------- */

/* A pass-through geometry shader (O2N_PACK_GS_PASSTHROUGH) hands on only
   those attributes that its pack build saw go from the stage before it to a
   pixel shader. If the game pairs shaders in a way the extraction did not
   see in one container, the pixel shader may read more, and gets undefined
   values. Nothing to be done about it here; each such geometry shader is
   logged once. */
static SELDOM void gs_short_check(const NvnReplayState *rs, NvnShader *gs)
{
    static uint32_t told;
    const NvnShader *before = rs->prog.shader[DkStage_TessEval];
    before = before ? before : rs->prog.shader[DkStage_Vertex];
    const NvnShader *ps = rs->prog.shader[DkStage_Fragment];
    const uint32_t lost = before && ps ? before->attr_out & ps->attr_in & ~gs->attr_out : 0;
    if (!lost) {
        return;
    }
    gs->gs_short = 1;
    if (++told <= 8) {
        O2N_ERR("NVN: pass-through geometry shader %016lx passes attributes 0x%x only; shader "
                "%016lx writes and pixel shader %016lx reads 0x%x more, undefined now (not in the "
                "extraction's programs.tsv)%s",
                (unsigned long)gs->key, gs->attr_out, (unsigned long)before->key,
                (unsigned long)ps->key, lost, told == 8 ? " (later ones are not logged)" : "");
    }
}

/* The key of a program's shader for a deko3d stage, 0 for none. Also for a
   program that did not load to its end. */
static uint64_t stage_key(uint32_t prog, uint32_t st)
{
    const NvnShader *const s = prog_shader(nvn_prog_host(prog), st);
    return s ? s->key : 0;
}

/* --- gpu_marks (o2n/gfx.h) ------------------------------------------------------
 *
 * The GPU writes a timestamp to a ring before each draw and dispatch of every
 * queue, once all work before it is done, and the CPU keeps what that draw or
 * dispatch was. After a GPU fault the last mark passed tells the failed work:
 * what comes after it. The thread that reports the fault reads all this
 * without a lock: a mark in the making costs it a wrong line. */
#define MK_N (1u << 13)
#define MK_ARGS 5u /* words of an indirect draw's arguments */
_Static_assert(MK_N && !(MK_N & (MK_N - 1)), "a mark's number wraps with its place");

struct MkSlot {
    uint64_t rec;         /* its record */
    uint64_t a, b, g;     /* vertex, pixel and geometry shader; dispatch: 0, the shader, 0 */
    uint64_t ind;         /* where an indirect one's arguments are, else 0 */
    uint32_t count, inst; /* a direct draw's vertices or indices, and instances */
    uint64_t pool;        /* the texture pool, */
    uint32_t npool;       /* and the ids in it */
    uint8_t q;
    uint8_t at;           /* not 0: a step of the present, not a draw (k_mk_at) */
    MkTex t;
};

/* What an indirect draw or dispatch found as its arguments, and room. */
typedef uint32_t MkArgs[8];

static struct {
    bool failed;      /* no memory: g_mk_want counts no longer */
    uint32_t next;    /* marks made */
    struct MkSlot *w; /* MK_N of them, made with the first mark */
    GpuMem times;     /* ProgSlot[MK_N], what the GPU reports */
    /* MkArgs[MK_N], copied by the GPU right before it uses them. Cached by
       neither side: the copy can be read even when the GPU hangs right
       behind it. */
    GpuMem args;
} g_mk;

/* MkSlot.at: marks around what the present itself draws, the copy of the
   game's picture and then the strip, probes and dump. */
static const char *const k_mk_at[] = {
    "", /* a draw or dispatch */
    "before the present's copy",
    "once the picture is copied (and the status strip, probes and screen dump are still to come)",
    "after the present's own work",
};

BOOT_OPTION(o2n_nvn_set_marks, bool, g_mk_want)

/* The memory of the marks, with the first one. */
static SELDOM bool mk_init(void)
{
    g_mk.w = calloc(MK_N, sizeof(*g_mk.w));
    if (!g_mk.w || !gpu_mem_make(&g_mk.times, MK_N * sizeof(ProgSlot), MEM_COMMON)) {
        O2N_ERR("NVN: gpu_marks is off, as there is no memory for the marks");
        free(g_mk.w);
        g_mk.w = NULL;
        g_mk.failed = true;
        g_mk_want = false;
        return false;
    }
    /* Without these the marks do, but for the arguments the GPU found. */
    (void)gpu_mem_make(&g_mk.args, MK_N * sizeof(MkArgs),
                       DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached);
    O2N_INFO("NVN: gpu_marks: from now on the GPU finishes all earlier work before each draw and "
             "dispatch and writes a timestamp, in a ring of %u. After a GPU fault the report names "
             "the last mark it passed and the textures of the draw behind it",
             MK_N);
    return true;
}

/* The time in the k-th entry of the ring; 0: the GPU did not come there. */
static volatile uint64_t *mk_time(uint32_t k)
{
    return &((volatile ProgSlot *)g_mk.times.cpu)[k].ts;
}

/* Marks the place in q's commands. Returns the mark, for what the caller
   adds, or NULL without memory for them. */
static SELDOM struct MkSlot *mk_make(NvnQueueHost *q, bool compute)
{
    if (!g_mk.w && !mk_init()) {
        return NULL;
    }
    const uint32_t qi = queue_index(q), k = g_mk.next++ % MK_N;
    const NvnReplayState *const rs = &q->rs;
    struct MkSlot *const m = &g_mk.w[k];
    *m = (struct MkSlot){
        .rec = g_rec_now.index,
        .q = (uint8_t)qi,
        .pool = rs->bound.tex_pool[0],
        .npool = rs->bound.tex_pool[1] < UINT32_MAX ? (uint32_t)rs->bound.tex_pool[1] : UINT32_MAX,
        .t = compute ? g_mk_bound[qi].compute : g_mk_bound[qi].gfx,
    };
    if (compute) {
        m->b = stage_key(rs->prog.compute, DkStage_Compute);
    } else {
        m->a = stage_key(rs->prog.gfx[DkStage_Vertex], DkStage_Vertex);
        m->b = stage_key(rs->prog.gfx[DkStage_Fragment], DkStage_Fragment);
        m->g = stage_key(rs->prog.gfx[DkStage_Geometry], DkStage_Geometry);
    }
    *mk_time(k) = 0; /* from a round of the ring ago */
    /* The barrier makes a passed mark mean that all draws before it are
       done and the one after it has not begun. */
    dkCmdBufBarrier(q->cb, DkBarrier_Primitives, 0);
    dkCmdBufReportCounter(q->cb, DkCounter_Timestamp,
                          g_mk.times.gpu + (uint64_t)k * sizeof(ProgSlot));
    return m;
}

/* Before a draw or dispatch on q. */
static inline struct MkSlot *mk_mark(NvnQueueHost *q, bool compute)
{
    return g_mk_want && !g_mk.failed ? mk_make(q, compute) : NULL;
}

/* A mark at a step of the present (k_mk_at). */
static void mk_present(NvnQueueHost *q, uint8_t step)
{
    struct MkSlot *const m = mk_mark(q, false);
    if (m) {
        m->at = step;
    }
}

/* The newest mark, NULL without any. */
static inline struct MkSlot *mk_newest(void)
{
    return g_mk.w && g_mk.next ? &g_mk.w[(g_mk.next - 1) % MK_N] : NULL;
}

/* The newest mark is of indirect work with its arguments at addr. The copy
   for the report reads all ones until the GPU has made it. */
static void mk_indirect(const NvnQueueHost *q, uint64_t addr)
{
    struct MkSlot *const m = mk_newest();
    if (!m) {
        return;
    }
    m->ind = addr;
    if (g_mk.args.cpu) {
        const size_t k = (size_t)(m - g_mk.w);
        volatile uint32_t *const copy = ((volatile MkArgs *)g_mk.args.cpu)[k];
        for (uint32_t i = 0; i < MK_ARGS; i++) {
            copy[i] = ~0u;
        }
        dkCmdBufCopyBuffer(q->cb, addr, g_mk.args.gpu + k * sizeof(MkArgs), MK_ARGS * 4);
    }
}

/* The newest mark is of a direct draw. */
static inline void mk_counts(uint32_t count, uint32_t inst)
{
    struct MkSlot *m = mk_newest();
    if (m) {
        m->count = count;
        m->inst = inst;
    }
}

/* The arguments of mark s's indirect work, at m->ind: what memory has now,
   then what the GPU found. */
static void mk_args_lines(const struct MkSlot *m, uint32_t s)
{
    _Static_assert(MK_ARGS == 5, "both lines name five words");
    uint32_t a[MK_ARGS];
    const uint8_t *now = gpu_cpu_any(m->ind, sizeof(a));
    if (now) {
        armDCacheFlush((void *)(uintptr_t)now, sizeof(a));
        memcpy(a, now, sizeof(a));
        O2N_ERR("NVN: gpu_marks:   now 0x%lx has these arguments for it: %x %x %x %x %x",
                LU(m->ind), a[0], a[1], a[2], a[3], a[4]);
    } else {
        O2N_ERR("NVN: gpu_marks:   no CPU address for its arguments, 0x%lx", LU(m->ind));
    }
    if (!g_mk.args.cpu) {
        return;
    }
    uint32_t unwritten = 0; /* words still as mk_indirect left them */
    for (uint32_t i = 0; i < MK_ARGS; i++) {
        a[i] = ((volatile MkArgs *)g_mk.args.cpu)[s % MK_N][i];
        unwritten += a[i] == ~0u;
    }
    O2N_ERR("NVN: gpu_marks:   and just before it began the GPU read %x %x %x %x %x%s",
            a[0], a[1], a[2], a[3], a[4],
            unwritten == MK_ARGS ? " (all ones: not copied)" : "");
}

/* Mark s in a fault report; what: passed or not. */
static void mk_line(const char *what, uint32_t s, const struct MkSlot *m)
{
    const uint32_t queue = m->q + 1u;
    if (m->at) {
        O2N_ERR("NVN: gpu_marks: %s mark: %u, %s (on queue %u, record %lu came before it)", what, s,
                k_mk_at[m->at], queue, LU(m->rec));
        return;
    }
    char geometry[40] = "";
    if (m->g) {
        o2n_snprintf(geometry, sizeof(geometry), ", geometry %016lx", LU(m->g));
    }
    O2N_ERR("NVN: gpu_marks: %s mark: %u; after it queue %u ran record %lu (%s %016lx "
            "%016lx%s; %u x %u)",
            what, s, queue, LU(m->rec), m->a ? "draw" : "dispatch", LU(m->a), LU(m->b), geometry,
            m->count, m->inst);
    if (m->ind) {
        mk_args_lines(m, s);
    }
}

/* What the shaders behind mark m read: its textures and images, with their
   descriptors as they are now. */
static void mk_handles_log(const struct MkSlot *m)
{
    const MkTex *const t = &m->t;
    const uint32_t kept = t->total < MK_HANDLES ? t->total : MK_HANDLES;
    if (!t->total) {
        O2N_ERR("NVN: gpu_marks:   no textures or images are bound for it");
        return;
    }
    O2N_ERR("NVN: gpu_marks:   bound for it: %u texture(s) and image(s), from the pool at 0x%lx "
            "with %u ids",
            t->total, LU(m->pool), m->npool);
    for (uint32_t i = 0; i < kept; i++) {
        const char *kind = t->img & (1u << i) ? "image" : "texture";
        const uint32_t h = t->h[i], id = h & 0xFFFFFu;
        const bool in_pool = m->pool && id < m->npool;
        const uint32_t *d =
            in_pool ? (const uint32_t *)gpu_cpu_any(m->pool + id * 32ull, 32) : NULL;
        if (d) {
            char why[64];
            snprintf(why, sizeof(why), "(%s handle 0x%08x)", kind, h);
            tic_log(m->q, id, d, why);
        } else {
            O2N_ERR("NVN: gpu_marks:   %s handle 0x%08x: descriptor %u %s", kind, h, id,
                    in_pool ? "cannot be read" : "is past the pool");
        }
    }
    if (t->total > kept) {
        O2N_ERR("NVN: gpu_marks:   and %u more", t->total - kept);
    }
}

/* The last mark the GPU passed, the one with the newest time, and its number
   in *seq. NULL when there is none. For any thread. */
static const struct MkSlot *mk_passed(uint32_t *seq)
{
    const uint32_t made = g_mk.next;
    uint64_t newest = 0;
    uint32_t at = 0;
    for (uint32_t k = 0; g_mk.times.cpu && k < made && k < MK_N; k++) {
        const uint64_t ts = *mk_time(k);
        if (ts > newest) {
            newest = ts;
            at = k;
        }
    }
    if (!newest) {
        return NULL;
    }
    const uint32_t last = made - 1;
    *seq = last - (last - at) % MK_N;
    return &g_mk.w[at];
}

/* For a GPU fault report: the last mark passed, what the work behind it
   reads, and up to 12 marks not passed. */
static void mk_report(void)
{
    const uint32_t made = g_mk.next;
    if (!made) {
        return;
    }
    uint32_t s;
    const struct MkSlot *const m = mk_passed(&s);
    if (!m) {
        O2N_ERR("NVN: gpu_marks: %u marks, and the GPU has come by none of them", made);
        return;
    }
    O2N_ERR("NVN: gpu_marks: of %u marks the GPU came past %u. What failed follows the last of "
            "these: most likely the draw or dispatch there, else something else up to the next "
            "mark",
            made, s + 1);
    mk_line("passed", s, m);
    if (!m->at) {
        mk_handles_log(m);
    }
    for (uint32_t left = made - 1 - s, i = 1; i <= left && i <= 12; i++) {
        mk_line("not passed", s + i, &g_mk.w[(s + i) % MK_N]);
    }
}

/* Draws whose vertex attributes come from a buffer slot without a buffer: the
   GPU fetches those from address 0. The first ones are logged. */
#define VTX_LINES 8u
static uint32_t g_vtx_told;

/* The attributes it is so for, a bit each. */
static uint32_t vtx_without(const NvnReplayState *rs)
{
    uint32_t bad = 0;
    for (uint32_t i = 0; i < rs->vtx.nattr && i < 32; i++) {
        const uint32_t w = rs->vtx.attr[i], slot = w & 31u;
        const bool fixed = w & 0x40u; /* a constant value, no fetch */
        if (!fixed && slot < 16 && !rs->vtx.addr[slot]) {
            bad |= 1u << i;
        }
    }
    return bad;
}

/* A set of attributes and buffers found good is not looked at again
   (vtx.ok). */
static void vtx_check(NvnQueueHost *q)
{
    NvnReplayState *const rs = &q->rs;
    const uint32_t bad = vtx_without(rs);
    if (!bad) {
        rs->vtx.ok = 1;
        return;
    }
    g_vtx_told++;
    const uint32_t first = (uint32_t)__builtin_ctz(bad);
    O2N_ERR("NVN: queue %u record %lu: vertex shader %016lx draws with attributes 0x%x whose buffer "
            "slots have no buffer. The first is attribute %u, slot %u; %u attributes are bound, "
            "first %08x %08x %08x %08x",
            queue_index(q) + 1, LU(g_rec_now.index),
            LU(stage_key(rs->prog.gfx[DkStage_Vertex], DkStage_Vertex)), bad, first,
            rs->vtx.attr[first] & 31u, rs->vtx.nattr, rs->vtx.attr[0], rs->vtx.attr[1],
            rs->vtx.attr[2], rs->vtx.attr[3]);
}

/* Counts a draw or dispatch left out because a shader's storage buffer has
   neither an address nor the stand-in. uam's code does not look at a
   buffer's size: the GPU would go to address 0, or to what the binding was
   before, and a fault there ends the channel. */
static SELDOM void sbuf_skip(NvnQueueHost *q, const char *what)
{
    static uint32_t left_out;
    q->skipped_draws++;
    if (++left_out <= 4) {
        O2N_ERR("NVN: a %s is left out: the game gave no address for a storage buffer that its "
                "shader reads, and the block to stand in for it is missing too (that makes %u; for "
                "the slot see the shader's lines above)",
                what, left_out);
    }
}

/* Looks at the graphics programs again, after a bind or after any program
   changed: every bound one must be loaded, one must have a vertex shader,
   and the queue enough scratch for all. Finds each stage's shader (prog.shader) and
   marks the stages whose bindings the GPU no longer has. */
static bool programs_ready(NvnQueueHost *q)
{
    NvnReplayState *rs = &q->rs;
    NvnShader *sh[DkStage_MaxGraphics];
    bool over = false;
    for (uint32_t st = 0; st < DkStage_MaxGraphics; st++) {
        const NvnProgHost *p = nvn_prog_host(rs->prog.gfx[st]);
        if (rs->prog.gfx[st] && (!p || p->state != 1)) {
            return false;
        }
        sh[st] = p ? prog_stage_shader(rs->prog.gfx[st], st) : NULL;
        over |= p && rs->prog.over[st];
    }
    if (!sh[DkStage_Vertex]) {
        return false;
    }
    if (over) {
        ONCE("NVN: queue %u: draws that need shader scratch beyond 0x%x a warp are left out here; "
             "the first queue alone has more, 0x%x",
             queue_index(q) + 1, q->scratch, g_first_queue.scratch);
        return false;
    }
    /* After a load or a free, a shader at the same address may be another
       one: nothing bound counts any more. */
    uint32_t redo = rs->prog.ready_gen != g_prog_gen ? (1u << DkStage_MaxGraphics) - 1u : 0;
    uint32_t raw = 0;
    for (uint32_t st = 0; st < DkStage_MaxGraphics; st++) {
        const NvnShader *s = sh[st];
        redo |= (uint32_t)(s != rs->prog.shader[st]) << st;
        rs->prog.shader[st] = sh[st];
        for (uint32_t k = 0; s && k < s->nsbuf; k++) {
            const uint32_t slot = s->sbuf[k].slot;
            raw |= (uint32_t)(slot >= O2N_PACK_SBUF_POOLS && slot <= O2N_PACK_SBUF_RAW2) << st;
        }
    }
    if (redo) {
        rs->prog.dirty |= (uint8_t)redo;
        rs->dirty |= NVN_DIRTY_GFX;
    }
    rs->prog.raw = (uint8_t)raw;
    rs->prog.key_vs = sh[DkStage_Vertex]->key;
    rs->prog.key_ps = sh[DkStage_Fragment] ? sh[DkStage_Fragment]->key : 0;
    rs->prog.ready_gen = g_prog_gen;
    rs->prog.ready = 1;
    return true;
}

/* Every program is loaded and its shaders are known. For each draw, so
   nothing is looked up again before a program changes. */
static inline bool draw_programs(NvnQueueHost *q)
{
    NvnReplayState *const rs = &q->rs;
    const bool known = rs->prog.ready && rs->prog.ready_gen == g_prog_gen;
    if (!known && !programs_ready(q)) {
        return false;
    }
    if (rs->prog.check_gs) {
        NvnShader *const gs = rs->prog.shader[DkStage_Geometry];
        rs->prog.check_gs = 0;
        if (gs && gs->gs_pt && !gs->gs_short) {
            gs_short_check(rs, gs);
        }
    }
    return true;
}

/* gpu_skip has this draw's shader in its list. */
static SELDOM bool draw_listed(const NvnReplayState *rs)
{
    if (!skip_leaves_out(rs)) {
        return false;
    }
    if (g_skip_draws_left_out++ == 0) {
        O2N_INFO("NVN: gpu_skip: here the first draw goes missing, for a shader in the list");
    }
    return true;
}

/* Whether q's draw is made at all: its programs are there, and no diagnostic
   leaves it out. */
static inline bool draw_wanted(NvnQueueHost *q)
{
    NvnReplayState *const rs = &q->rs;
    g_skip_last = false;
    if (!draw_programs(q)) {
        q->skipped_draws++;
        return false;
    }
    if (g_bisect_phase && bisect_leaves_out(rs)) {
        g_bisect_left_out++;
        return false;
    }
    if (!rs->vtx.ok && g_vtx_told < VTX_LINES) {
        vtx_check(q);
    }
    g_skip_last = g_skip_n && draw_listed(rs); /* the caller tells which draw it was */
    return !g_skip_last;
}

/* Makes q ready for a draw: programs, bindings, counters. False: the draw is
   left out. */
static bool draw_ready(NvnQueueHost *q)
{
    if (!draw_wanted(q)) {
        return false;
    }
    if (q->rs.dirty & NVN_DIRTY_GFX) {
        bind_graphics(q);
    }
    if (q->rs.sbuf_missing & NVN_DIRTY_GFX) {
        sbuf_skip(q, "draw");
        return false;
    }
    compute_before_draw(q); /* first: what it finds out is about the work before */
    q->draws++;
    fp_draw(q);
    (void)mk_mark(q, false); /* last: right in front of the draw */
    return true;
}

/* Graphics stages (a mask of deko3d's) run program slot prog from now on. */
static void stages_point(NvnReplayState *rs, uint32_t stages, uint32_t prog)
{
    if (!stages) {
        return;
    }
    for (uint32_t left = stages; left; left &= left - 1) {
        const uint32_t st = (uint32_t)__builtin_ctz(left);
        rs->prog.gfx[st] = prog;
        rs->prog.over[st] = 0;
    }
    rs->prog.dirty |= (uint8_t)stages;
    rs->dirty |= NVN_DIRTY_GFX;
    rs->prog.ready = 0;
    rs->prog.check_gs = 1;
}

static void bind_program(NvnQueueHost *q, const RecProgram *r)
{
    NvnReplayState *const rs = &q->rs;
    uint32_t asked = 0; /* the game's stages as deko3d's */
    for (uint32_t ns = 0; ns < NVN_STAGES; ns++) {
        asked |= (r->stages >> ns & 1) << k_dk_stage[ns];
    }
    /* The compute stage is a bind point of its own: a bind changes it, the
       graphics stages, or both. */
    if (asked & DkStageFlag_Compute) {
        rs->prog.compute = r->prog;
        rs->dirty |= NVN_DIRTY_COMPUTE;
    }
    stages_point(rs, asked & DkStageFlag_GraphicsMask, r->prog);
    NvnProgHost *const p = nvn_prog_host(r->prog);
    if (!p || !prog_load(p)) {
        return; /* the slots stay as named: draws with it are left out */
    }
    const DkShader *gfx[NVN_STAGES], *compute = NULL;
    uint32_t ngfx = 0, left_out = 0;
    for (NvnShader *const *it = p->sh, *const *const end = it + p->n; it < end; it++) {
        const NvnShader *const s = *it;
        const uint32_t stage = s->dk_stage;
        if (!(asked >> stage & 1)) {
            continue;
        }
        const bool graphics = stage < DkStage_MaxGraphics;
        if (s->scratch > q->scratch) {
            /* Not on this queue. A compute shader goes to the big-scratch
               queue at each dispatch; draws are left out (prog.over). */
            left_out |= 1u << stage;
            if (graphics) {
                rs->prog.over[stage] = 1;
            }
        } else if (graphics) {
            gfx[ngfx++] = &s->shader;
        } else {
            compute = &s->shader;
        }
    }
    /* Two calls: given a mask with the compute bit, deko3d binds one compute
       shader and ignores the rest, and a game may bind graphics programs
       with all bits (0xff). And none for the graphics stages when the
       program has only a compute shader: deko3d would switch them off, which
       the game did not ask for. */
    const uint32_t mask = asked & ~left_out & DkStageFlag_GraphicsMask;
    if (mask && (ngfx || !compute)) {
        dkCmdBufBindShaders(q->cb, mask, gfx, ngfx);
    }
    if (compute) {
        dkCmdBufBindShaders(q->cb, DkStageFlag_Compute, &compute, 1);
    }
}

/* The deko3d barrier for the four order bits of a game barrier: the
   strongest one asked for. */
#define BARRIER_WAIT(b)                                                                            \
    ((b) & NVN_BARRIER_ORDER_INDIRECT_DATA     ? DkBarrier_Full                                    \
     : (b) & NVN_BARRIER_ORDER_PRIMITIVES      ? DkBarrier_Primitives                              \
     : (b) & NVN_BARRIER_ORDER_FRAGMENTS       ? DkBarrier_Fragments                               \
     : (b) & NVN_BARRIER_ORDER_FRAGMENTS_TILED ? DkBarrier_Tiles                                   \
                                               : DkBarrier_None)
#define BARRIER_WAIT4(b)                                                                           \
    BARRIER_WAIT(b), BARRIER_WAIT((b) + 1), BARRIER_WAIT((b) + 2), BARRIER_WAIT((b) + 3)
static const uint8_t k_barrier_wait[16] = {BARRIER_WAIT4(0), BARRIER_WAIT4(4), BARRIER_WAIT4(8),
                                           BARRIER_WAIT4(12)};
_Static_assert((NVN_BARRIER_ORDER_PRIMITIVES | NVN_BARRIER_ORDER_FRAGMENTS |
                NVN_BARRIER_ORDER_FRAGMENTS_TILED | NVN_BARRIER_ORDER_INDIRECT_DATA) == 15u,
               "barrier order bits");
_Static_assert(NVN_BARRIER_INVALIDATE_TEXTURE == DkInvalidateFlags_Image << 4 &&
                   NVN_BARRIER_INVALIDATE_SHADER == DkInvalidateFlags_Shader << 4 &&
                   NVN_BARRIER_INVALIDATE_TEXTURE_DESCRIPTOR == DkInvalidateFlags_Descriptors << 4 &&
                   NVN_BARRIER_INVALIDATE_ZCULL == DkInvalidateFlags_Zcull << 4,
               "barrier cache bits");

/* The caches a game barrier invalidates, as deko3d's bits. */
static uint32_t barrier_caches(uint32_t bits)
{
    /* The four single caches are the same bits in deko3d, 4 further down. */
    const uint32_t shaded = DkInvalidateFlags_Image | DkInvalidateFlags_Shader;
    const uint32_t others = DkInvalidateFlags_Descriptors | DkInvalidateFlags_Zcull;
    const uint32_t asked = bits >> 4 & (shaded | others);
    const bool l2 =
        (bits & NVN_BARRIER_INVALIDATE_L2_CACHE) || (g_barrier_l2.on && (asked & shaded));
    return l2 ? asked | DkInvalidateFlags_L2Cache : asked;
}

/* A barrier of the game's, with the meaning the Switch 1 driver gives it:
   invalidating the texture or shader cache touches that cache only, and the
   L2 is flushed and invalidated just for the bit that says so (0x100). With
   gpu_barrier_l2 the other two flush the L2 as well. What the CPU writes and
   reads does not depend on it: every submit ends in a queue flush, where
   deko3d invalidates the L2, and syncs are signalled with a cache flush. */
static void barrier(NvnQueueHost *q, uint32_t bits)
{
    const uint32_t for_compute = NVN_BARRIER_ORDER_PRIMITIVES | NVN_BARRIER_ORDER_INDIRECT_DATA;
    const uint32_t for_draws = for_compute | NVN_BARRIER_ORDER_FRAGMENTS;
    if ((bits & NVN_BARRIER_INVALIDATE_TEXTURE) && (bits & for_draws)) {
        /* The targets drawn so far can be read: no gpu_target_barrier. */
        q->rs.rt.written = 0;
    }
    if (q->compute.open) {
        /* Compute work before it: waited for here, or it stays open. */
        const bool waited = bits & for_compute;
        q->compute.bits |= waited ? 0 : bits;
        q->compute.open = !waited;
        g_sum.compute.waited += waited;
    }
    DkBarrier wait = (DkBarrier)k_barrier_wait[bits & 15u];
    uint32_t caches = barrier_caches(bits);
    const uint32_t l2 = DkInvalidateFlags_L2Cache;
    if ((caches & l2) && (g_l2_wait & L2_WAIT_IN_LIST)) {
        /* gpu_l2_wait: the L2 flush on its own, behind a SetReference. */
        dkCmdBufBarrier(q->cb, wait, caches & ~l2);
        wait = DkBarrier_Full;
        caches = l2;
    }
    dkCmdBufBarrier(q->cb, wait, caches);
}

/* --- texture copies ------------------------------------------------------------ */

/* The flags of a copy of the game's (NVN_COPY_*) as deko3d's. */
static uint32_t copy_flags(uint32_t nvn)
{
    return (nvn & NVN_COPY_LINEAR_FILTER ? DkBlitFlag_FilterLinear : 0u) |
           (nvn & NVN_COPY_MIRROR_X ? DkBlitFlag_FlipX : 0u) |
           (nvn & NVN_COPY_MIRROR_Y ? DkBlitFlag_FlipY : 0u) |
           (nvn & NVN_COPY_MIRROR_Z ? DkBlitFlag_FlipZ : 0u);
}

static DkImageRect rect(const NvnCopyRegion *r)
{
    return (DkImageRect){
        .x = (uint32_t)r->x,
        .y = (uint32_t)r->y,
        .z = (uint32_t)r->z,
        .width = (uint32_t)r->width,
        .height = (uint32_t)r->height,
        .depth = (uint32_t)r->depth,
    };
}

/* The NVN format one side of a copy is taken as, 0 for no texture. */
static uint32_t copy_format(const RecTarget *t)
{
    if (t->view.set & NVN_VIEW_FORMAT) {
        return t->view.format;
    }
    const NvnTexHost *h = nvn_tex_host(t->tex);
    return h ? h->format : 0;
}

/* The block size that format has: what a copy region counts in. */
static void copy_block(const RecTarget *t, uint32_t *bw, uint32_t *bh)
{
    o2n_nvn_block_size(copy_format(t), bw, bh);
}

/* Do blocks of two NVN formats have the same size in texels? */
static bool same_blocks(uint32_t a, uint32_t b)
{
    uint32_t aw, ah, bw, bh;
    o2n_nvn_block_size(a, &aw, &ah);
    o2n_nvn_block_size(b, &bw, &bh);
    return aw == bw && ah == bh;
}

/* The size in texels of one side of a copy, at its level. 0 x 0 if not
   known: no texture, or taken as a format with other blocks, so that the
   region counts something else. */
static Size2 copy_extent(const RecTarget *t)
{
    const NvnView *const v = &t->view;
    const NvnTexHost *const x = nvn_tex_host(t->tex);
    if (!x || ((v->set & NVN_VIEW_FORMAT) && !same_blocks(v->format, x->format))) {
        return (Size2){0, 0};
    }
    /* The game counts levels from its first; the image starts at level cut. */
    const uint32_t asked = (v->set & NVN_VIEW_LEVELS) ? v->base_level : 0;
    const uint32_t level = asked > x->cut ? asked - x->cut : 0;
    return (Size2){level_side(x->width, level), level_side(x->height, level)};
}

/* How much of len texels from at on lies inside a side of size texels (0:
   not known, all of it). */
static inline uint32_t copy_inside(uint32_t at, uint32_t len, uint32_t size)
{
    if (!size || at + len <= size) {
        return len;
    }
    return at < size ? size - at : 0;
}

/* Cuts an unscaled copy to what both textures have. A size patch
   (scene_size) can shrink a texture but not the region the game copies, and
   the copy engine would write past the end. False: nothing left to copy.
   Scaled ones go as they are: the 2D engine clips to its surfaces. */
static bool copy_fit(const RecTarget *s, DkImageRect *sr, const RecTarget *d, DkImageRect *dr)
{
    static uint32_t told;
    const Size2 want = {sr->width, sr->height};
    if (dr->width != want.w || dr->height != want.h) {
        return true;
    }
    const Size2 from = copy_extent(s), to = copy_extent(d);
    const Size2 fits = {copy_inside(dr->x, copy_inside(sr->x, want.w, from.w), to.w),
                        copy_inside(dr->y, copy_inside(sr->y, want.h, from.h), to.h)};
    if ((fits.w != want.w || fits.h != want.h) && told++ < 4) {
        O2N_INFO("NVN: only %ux%u of a texture copy of %ux%u are inside both textures (%ux%u -> "
                 "%ux%u): the rest is left out",
                 fits.w, fits.h, want.w, want.h, from.w, from.h, to.w, to.h);
    }
    sr->width = dr->width = fits.w;
    sr->height = dr->height = fits.h;
    return fits.w && fits.h;
}

/* Whether the 2D engine can work in an NVN format: deko3d gives no 2D usage
   to block-compressed and RGB32 images (nvn.c o2n_nvn_layout). */
static bool format_2d_ok(uint32_t format)
{
    const O2nNvnFormat *f = o2n_nvn_format(format);
    if (!f || !f->image) {
        return false;
    }
    uint32_t bw, bh;
    o2n_nvn_block_size(format, &bw, &bh);
    const bool rgb32 = f->image >= DkImageFormat_RGB32_Float && f->image <= DkImageFormat_RGB32_Sint;
    return bw * bh <= 1 && !rgb32;
}

/* Whether it can take one side of a copy: the texture as it was made, and as
   what the copy takes it for. Not a texel buffer. (A 3D texture has no 2D
   usage either; its slices pass through 2D images: blit_image.) */
static bool copy_2d_ok(const RecTarget *side)
{
    const NvnTexHost *const x = nvn_tex_host(side->tex);
    return x && !x->buffer && format_2d_ok(x->format) && format_2d_ok(copy_format(side));
}

/* Whether a texture to texture copy must convert. NVN converts between
   formats: the Switch 1 driver sends all such copies through the 2D engine,
   each side in its own format (with the codes of deko3d's engine2dFmt:
   integer and depth formats as others of the same size). Copies within one
   format, unscaled or not filtered, keep their bytes, and use the copy
   engine here. So does a pair the 2D engine cannot do, wrongly; each pair
   is logged once. */
static bool copy_converts(const RecTarget *src, const RecTarget *dst)
{
    const uint32_t from = copy_format(src), to = copy_format(dst);
    if (from == to) {
        return false;
    }
    const bool ok = copy_2d_ok(src) && copy_2d_ok(dst);
    static uint64_t pairs[16];
    static uint32_t npairs;
    if (!key_note(pairs, &npairs, 16, from << 16 | to)) {
        return ok;
    }
    if (!ok) {
        O2N_ERR("NVN: the 2D engine cannot convert a texture copy from NVN format 0x%x to 0x%x "
                "(textures %u to %u; one is block-compressed, RGB32 or a texel buffer): the raw "
                "bytes are copied as they are",
                from, to, src->tex, dst->tex);
        return false;
    }
    O2N_INFO("NVN: a texture copy that also converts, by the 2D engine: format 0x%x to 0x%x, "
             "texture %u to %u (told once)",
             from, to, src->tex, dst->tex);
    return true;
}

/* Turns a rectangle of texels into one of blocks of bw x bh; those cut
   through at its far sides count. */
static void rect_to_blocks(DkImageRect *r, uint32_t bw, uint32_t bh)
{
    r->x /= bw;
    r->y /= bh;
    r->width = (r->width + bw - 1) / bw;
    r->height = (r->height + bh - 1) / bh;
}

static bool g_copy_blocks_seen; /* a block-compressed copy was logged */

/* What an OP_UNSUPPORTED record stands for. */
static const char *unsupported_name(uint32_t what)
{
    switch (what) {
    case U_XFB_BEGIN:
        return "transform feedback begin";
    case U_XFB_END:
        return "transform feedback end";
    case U_XFB_BIND:
        return "transform feedback buffer";
    case U_XFB_DRAW:
        return "transform feedback draw";
    case U_XFB_PAUSE:
        return "transform feedback pause";
    case U_XFB_RESUME:
        return "transform feedback resume";
    case U_DRAW_TEXTURE:
        return "draw texture";
    case U_SUBROUTINES:
        return "shader subroutines";
    case U_CONDITIONAL:
        return "conditional rendering";
    default:
        return "?";
    }
}
