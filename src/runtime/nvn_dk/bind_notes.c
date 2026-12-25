/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- shader bindings -------------------------------------------------------- */

/* What one graphics stage binds. Gathered first, so that neighbouring slots
   go out in one deko3d call: each call costs the CPU its set-up, and one for
   textures a macro on the GPU as well. A slot is valid where its bit in the
   mask is set; the rest is never written (a clear of all of it for each
   stage of each draw would cost more than the binds). */
typedef struct {
    DkBufExtents ubo[DK_NUM_UNIFORM_BUFS], sbuf[DK_NUM_STORAGE_BUFS];
    DkResHandle tex[DK_NUM_TEXTURE_BINDINGS], img[DK_NUM_IMAGE_BINDINGS];
    uint32_t ubo_m, sbuf_m, tex_m, img_m;
} StageBinds;

/* Takes the lowest run of set bits out of *m (not 0). */
static inline uint32_t bind_run(uint32_t *m, uint32_t *len)
{
    /* Adding the lowest bit carries through the run and sets the bit
       behind it, bit 32 at most. */
    const uint64_t carried = (uint64_t)*m + (*m & -*m);
    const uint32_t first = (uint32_t)__builtin_ctz(*m);
    *len = (uint32_t)__builtin_ctzll(carried) - first;
    *m &= (uint32_t)carried;
    g_sum.bind_calls++;
    return first;
}

static void bc_send(DkCmdBuf cb, DkStage st, const StageBinds *w)
{
    uint32_t m, at, len;
    for (m = w->ubo_m; m;) {
        at = bind_run(&m, &len);
        dkCmdBufBindUniformBuffers(cb, st, at, w->ubo + at, len);
    }
    for (m = w->sbuf_m; m;) {
        at = bind_run(&m, &len);
        dkCmdBufBindStorageBuffers(cb, st, at, w->sbuf + at, len);
    }
    for (m = w->tex_m; m;) {
        at = bind_run(&m, &len);
        dkCmdBufBindTextures(cb, st, at, w->tex + at, len);
    }
    for (m = w->img_m; m;) {
        at = bind_run(&m, &len);
        dkCmdBufBindImages(cb, st, at, w->img + at, len);
    }
}

/* One binding: into the stage's gathered ones, or sent at once without any
   (compute) and for a slot deko3d does not have. */
static void bind_ubo(DkCmdBuf cb, StageBinds *w, DkStage st, uint32_t b, DkBufExtents e)
{
    if (w && b < DK_NUM_UNIFORM_BUFS) {
        w->ubo_m |= 1u << b;
        w->ubo[b] = e;
    } else {
        g_sum.bind_calls++;
        dkCmdBufBindUniformBuffers(cb, st, b, &e, 1);
    }
}

static void bind_sbuf(DkCmdBuf cb, StageBinds *w, DkStage st, uint32_t b, DkBufExtents e)
{
    if (w && b < DK_NUM_STORAGE_BUFS) {
        w->sbuf_m |= 1u << b;
        w->sbuf[b] = e;
    } else {
        g_sum.bind_calls++;
        dkCmdBufBindStorageBuffers(cb, st, b, &e, 1);
    }
}

static void bind_tex(DkCmdBuf cb, StageBinds *w, DkStage st, uint32_t b, DkResHandle h)
{
    if (w && b < DK_NUM_TEXTURE_BINDINGS) {
        w->tex_m |= 1u << b;
        w->tex[b] = h;
    } else {
        g_sum.bind_calls++;
        dkCmdBufBindTextures(cb, st, b, &h, 1);
    }
}

static void bind_img(DkCmdBuf cb, StageBinds *w, DkStage st, uint32_t b, DkResHandle h)
{
    if (w && b < DK_NUM_IMAGE_BINDINGS) {
        w->img_m |= 1u << b;
        w->img[b] = h;
    } else {
        g_sum.bind_calls++;
        dkCmdBufBindImages(cb, st, b, &h, 1);
    }
}

/* The shader of p for deko3d stage st (there is one at most), NULL for none.
   A program that did not load to its end has some of them. */
static NvnShader *prog_shader(const NvnProgHost *p, uint32_t st)
{
    for (uint32_t i = 0; p && i < p->n; i++) {
        if (p->sh[i] && p->sh[i]->dk_stage == st) {
            return p->sh[i];
        }
    }
    return NULL;
}

/* The same for a program slot, and only if the program is loaded. */
static NvnShader *prog_stage_shader(uint32_t slot, uint32_t st)
{
    const NvnProgHost *const p = nvn_prog_host(slot);
    return p && p->state == 1 ? prog_shader(p, st) : NULL;
}

/* The NVN stage a deko3d stage stands for (k_dk_stage the other way). */
static const uint8_t k_nvn_stage[DkStage_Compute + 1] = {
    [DkStage_Vertex] = NVN_STAGE_VERTEX,     [DkStage_TessCtrl] = NVN_STAGE_TESS_CONTROL,
    [DkStage_TessEval] = NVN_STAGE_TESS_EVALUATION, [DkStage_Geometry] = NVN_STAGE_GEOMETRY,
    [DkStage_Fragment] = NVN_STAGE_FRAGMENT, [DkStage_Compute] = NVN_STAGE_COMPUTE,
};

/* The handle behind a shader's texture binding. A texture query on an image
   (TXQ) names an image slot: its handle works as a texture's, sampler 0. */
static inline DkResHandle tex_handle(const NvnReplayState *rs, uint32_t ns, uint32_t slot)
{
    return (DkResHandle)(slot & O2N_PACK_TEX_FROM_IMAGE ? rs->bound.img[ns][slot & 7]
                                                        : rs->bound.tex[ns][slot & 31]);
}

/* --- diagnostics: what the shaders of a draw or dispatch read ----------------- */

/* Whether this is the first draw of a program whose vertex shader reads its
   own constants (32 programs at most). */
static SELDOM bool own_first(const NvnReplayState *rs)
{
    static uint64_t seen[32];
    static uint32_t n;
    const uint32_t slot = rs->prog.gfx[DkStage_Vertex];
    const NvnShader *vs = slot && n < 32 ? prog_stage_shader(slot, DkStage_Vertex) : NULL;
    return vs && reads_bank(vs, O2N_PACK_CBUF_OWN) && key_note(seen, &n, 32, slot);
}

/* A shader whose bindings are logged. tag tells why: "gpu_skip" for work left
   out (the first 8 draws and 8 dispatches), "own constants" for own_first. */
typedef struct {
    const char *tag;
    const NvnReplayState *rs;
    const NvnShader *s;
    uint32_t ns; /* its stage as NVN counts them */
} ReadLog;

/* A constant bank of the shader: its first 8 words. */
static void read_log_cbuf(const ReadLog *l, const NvnBind *b)
{
    const NvnShader *const s = l->s;
    uint64_t at = 0, size = 0;
    const void *cpu = NULL;
    const uint32_t game = b->slot - O2N_PACK_CBUF_GAME;
    if (b->slot == O2N_PACK_CBUF_OWN) {
        at = s->c1_gpu;
        size = s->c1_size;
        cpu = at ? c1_cpu(at) : NULL;
    } else if (game < 16) {
        at = l->rs->bound.ubo[l->ns][game][0];
        size = l->rs->bound.ubo[l->ns][game][1];
        cpu = at && size >= 32 ? gpu_cpu_any(at, 32) : NULL;
    }
    uint32_t w[8] = {0};
    if (cpu && size >= sizeof(w)) {
        memcpy(w, cpu, sizeof(w));
    }
    O2N_INFO("NVN: %s: stage %u, shader %016lx: binding %u is constant bank %u (at 0x%lx, %lu "
             "bytes)%s %08x %08x %08x %08x %08x %08x %08x %08x",
             l->tag, s->dk_stage, LU(s->key), b->binding, b->slot, LU(at), LU(size),
             cpu ? ":" : ", words not readable:", w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
}

/* A storage buffer from a game slot (or a uniform one read as such): its
   first 4 words and the pool it is in, -1 for one not known. */
static void read_log_sbuf(const ReadLog *l, const NvnBind *b)
{
    const bool uniform = (b->slot & ~15u) == O2N_PACK_SBUF_FROM_UBO;
    if (!uniform && b->slot >= 16) {
        return;
    }
    const uint32_t slot = b->slot & 15u;
    const uint64_t *buf = (uniform ? l->rs->bound.ubo : l->rs->bound.ssbo)[l->ns][slot];
    const void *cpu = buf[0] && buf[1] >= 16 ? gpu_cpu_any(buf[0], 16) : NULL;
    const int pool = buf[0] ? o2n_nvn_gpu_pool(buf[0]) : 0;
    uint32_t w[4] = {0};
    if (cpu) {
        memcpy(w, cpu, sizeof(w));
    }
    O2N_INFO("NVN: %s: stage %u, shader %016lx: binding %u is %s %u of the game (at 0x%lx, %lu "
             "bytes, in pool %d with flags 0x%x)%s %08x %08x %08x %08x",
             l->tag, l->s->dk_stage, LU(l->s->key), b->binding,
             uniform ? "uniform buffer" : "storage buffer", slot, LU(buf[0]), LU(buf[1]), pool,
             pool > 0 ? g_nvn.pools[pool - 1].flags : 0u, cpu ? ":" : ", words not readable:",
             w[0], w[1], w[2], w[3]);
}

/* A texture: its handle, and what the descriptor in the bound pool says. */
static void read_log_tex(const ReadLog *l, const NvnBind *b)
{
    const uint64_t *const pool = l->rs->bound.tex_pool; /* address, count */
    const uint32_t h = (uint32_t)tex_handle(l->rs, l->ns, b->slot), id = h & 0xFFFFFu;
    const uint32_t *d = NULL;
    if (pool[0] && id < pool[1]) {
        d = gpu_cpu_any(pool[0] + id * 32ull, 32);
    }
    O2N_INFO("NVN: %s: stage %u, shader %016lx: binding %u is a texture with handle 0x%08x; its "
             "descriptor %u names an image at 0x%lx of %ux%u%s",
             l->tag, l->s->dk_stage, LU(l->s->key), b->binding, h, id, d ? LU(tex_header(d).addr) : 0ul,
             d ? (d[4] & 0xFFFFu) + 1 : 0, d ? (d[5] & 0xFFFFu) + 1 : 0,
             d ? "" : " (descriptor not readable)");
}

/* All that shader s reads: a line each. */
static SELDOM void read_log(const NvnReplayState *rs, const NvnShader *s, const char *tag)
{
    const ReadLog l = {tag, rs, s, k_nvn_stage[s->dk_stage]};
    const struct {
        void (*line)(const ReadLog *l, const NvnBind *b);
        const NvnBind *first;
        uint32_t n;
    } kinds[] = {
        {read_log_cbuf, s->cbuf, s->ncbuf},
        {read_log_sbuf, s->sbuf, s->nsbuf},
        {read_log_tex, s->tex, s->ntex},
    };
    for (uint32_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
        for (uint32_t i = 0; i < kinds[k].n; i++) {
            kinds[k].line(&l, &kinds[k].first[i]);
        }
    }
}

/* Up to IDX_SHOWN indices at ib as text, each after a space. */
#define IDX_SHOWN 12u
#define IDX_TEXT (IDX_SHOWN * 11u + 1) /* " 4294967295" */
static void idx_text(char text[IDX_TEXT], const uint8_t *ib, uint32_t width, uint32_t n)
{
    char *end = text;
    *end = 0;
    for (const uint8_t *last = ib + (size_t)n * width; ib < last; ib += width) {
        uint32_t index = 0;
        memcpy(&index, ib, width);
        end += snprintf(end, (size_t)(text + IDX_TEXT - end), " %u", index);
    }
}

/* An indexed draw, with its first indices. */
static SELDOM void draw_log_indexed(const NvnQueueHost *q, const RecDrawIdx *r, const char *tag)
{
    static const uint8_t k_width[] = {1, 2}; /* DkIdxFormat; what follows has 4 */
    const uint32_t width = r->type < 2 ? k_width[r->type] : 4;
    const uint32_t n = r->count < IDX_SHOWN ? r->count : IDX_SHOWN;
    const uint8_t *const ib = r->ib ? gpu_cpu_any(r->ib, (uint64_t)n * width) : NULL;
    char text[IDX_TEXT] = " not readable";
    if (ib) {
        idx_text(text, ib, width, n);
    }
    O2N_INFO("NVN: %s: on queue %u, %u indices of type %u at 0x%lx (%s), %u instances beginning "
             "with %u, base vertex %d",
             tag, queue_index(q) + 1, r->count, r->type, LU(r->ib), *text ? text + 1 : "",
             r->instances, r->base_instance, r->base_vertex);
}

/* A direct draw, and what the shaders of the programs bound for it read. */
static SELDOM void draw_log(const NvnQueueHost *q, uint32_t op, const void *pl, const char *tag)
{
    if (op == OP_DRAW_IDX) {
        draw_log_indexed(q, pl, tag);
    } else {
        const RecDraw *const r = pl;
        O2N_INFO("NVN: %s: queue %u, a draw of %u instances (from %u) with %u vertices (from %u)",
                 tag, queue_index(q) + 1, r->instances, r->base_instance, r->count, r->first);
    }
    for (uint32_t stage = 0; stage < DkStage_MaxGraphics; stage++) {
        const NvnShader *const s = prog_stage_shader(q->rs.prog.gfx[stage], stage);
        if (s) {
            read_log(&q->rs, s, tag);
        }
    }
}

/* What was told of the work gpu_skip left out: the first 8 direct draws and
   the first 8 dispatches; and of a later draw its size, when its vertices
   times instances are more than twice the most logged so far, which shows
   whether the draws of a listed shader ever ask for far more work than
   usual. */
static struct {
    uint64_t largest_draw;
    uint32_t draws, dispatches;
} g_skip_told;

static SELDOM void skip_big(const NvnQueueHost *q, uint32_t count, uint32_t inst)
{
    const uint64_t work = (uint64_t)count * (inst ? inst : 1);
    if (work <= 2 * g_skip_told.largest_draw) {
        return;
    }
    g_skip_told.largest_draw = work;
    O2N_INFO("NVN: gpu_skip: queue %u: no larger draw was left out until now than %u vertices in "
             "%u instances",
             queue_index(q) + 1, count, inst);
}

/* A direct draw was left out. */
static SELDOM void skip_log_draw(const NvnQueueHost *q, uint32_t op, const void *pl)
{
    if (g_skip_told.draws < 8) {
        g_skip_told.draws++;
        draw_log(q, op, pl, "gpu_skip");
    }
    const RecDrawIdx *const x = pl; /* what both kinds of draws have, as in op_draw */
    skip_big(q, x->count, x->instances);
}

/* groups NULL: indirect. */
static SELDOM void skip_log_dispatch(const NvnQueueHost *q, const NvnShader *cs,
                                     const uint32_t *groups)
{
    if (g_skip_told.dispatches == 8) {
        return;
    }
    g_skip_told.dispatches++;
    static const uint32_t none[3];
    const uint32_t *g = groups ? groups : none;
    O2N_INFO("NVN: gpu_skip: queue %u: compute shader %016lx did not run for %u x %u x %u groups%s",
             queue_index(q) + 1, LU(cs->key), g[0], g[1], g[2], groups ? "" : " (indirect)");
    read_log(&q->rs, cs, "gpu_skip");
}

/* gpu_marks: the handles each queue bound last, for its graphics stages and
   for compute. A mark takes them along for the draw or dispatch behind it. */
typedef struct {
    uint32_t h[6]; /* the first of them: enough to know a draw by */
    uint8_t total; /* bound in all, as far as a byte counts */
    uint8_t img;   /* bit i: h[i] is an image's */
} MkTex;
#define MK_HANDLES (sizeof(((MkTex *)0)->h) / sizeof(uint32_t))

static struct {
    MkTex gfx, compute;
} g_mk_bound[NVN_MAX_QUEUES];
static bool g_mk_want; /* the setting is on */

/* A full set of bindings is about to go out: where to note its handles, NULL
   when nobody wants them. qi NVN_MAX_QUEUES: the big-scratch queue, which has
   no marks. */
static inline MkTex *mk_handles_begin(uint32_t qi, bool compute)
{
    if (!g_mk_want || qi == NVN_MAX_QUEUES) {
        return NULL;
    }
    MkTex *const t = compute ? &g_mk_bound[qi].compute : &g_mk_bound[qi].gfx;
    *t = (MkTex){0};
    return t;
}

static inline void mk_handle(MkTex *t, uint32_t h, bool image)
{
    if (t->total < MK_HANDLES) {
        t->h[t->total] = h;
        t->img |= (uint8_t)(image << t->total);
    }
    t->total += t->total < UINT8_MAX;
}

/* What is wrong with descriptor id of the bound texture pool: the end of a
   sentence, or NULL if nothing is or the CPU cannot tell. */
static SELDOM const char *tic_fault(const NvnReplayState *rs, uint32_t id)
{
    if (id >= rs->bound.tex_pool[1]) {
        return "is past the bound pool";
    }
    const uint32_t *const d = tic_words(rs, id);
    if (!d || tex_header(d).addr) {
        return NULL;
    }
    uint32_t any = 0;
    for (uint32_t i = 0; i < 6; i++) { /* the last two: levels and filter options */
        any |= d[i];
    }
    return any ? "has image address 0" : "is empty (image address 0)";
}

/* With diagnostics on: logs a texture or image binding whose handle leads
   nowhere: its descriptor has image address 0 (number 0, an empty one, one
   never written), where the GPU then reads, or is not in the bound pool.
   Once for each shader and binding, while the list has room. */
static struct {
    uint64_t seen[24];
    uint32_t n;
} g_bad_handles;
#define BAD_HANDLES_MAX (sizeof(g_bad_handles.seen) / sizeof(uint64_t))

/* slot: the game's, or 0x100 and a word of bank 2. */
static SELDOM void handle_check(const NvnReplayState *rs, const NvnShader *s, uint32_t binding,
                                uint32_t slot, uint32_t h, bool image)
{
    if (g_bad_handles.n == BAD_HANDLES_MAX || !rs->bound.tex_pool[0]) {
        return;
    }
    const uint32_t id = h & 0xFFFFFu;
    const char *const fault = tic_fault(rs, id);
    if (!fault) {
        return;
    }
    const uint64_t place = (uint64_t)binding << 56 ^ (uint64_t)image << 63;
    if (key_note(g_bad_handles.seen, &g_bad_handles.n, BAD_HANDLES_MAX, s->key ^ place)) {
        O2N_ERR("NVN: shader %016lx (deko3d stage %u) uses %s binding %u, in the game slot 0x%x, "
                "with handle 0x%08x, but descriptor %u %s",
                LU(s->key), s->dk_stage, image ? "image" : "texture", binding, slot, h, id, fault);
    }
}
