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
    uint32_t ubo_m, sbuf_m, tex_m, img_m;
    DkBufExtents ubo[DK_NUM_UNIFORM_BUFS], sbuf[DK_NUM_STORAGE_BUFS];
    DkResHandle tex[DK_NUM_TEXTURE_BINDINGS], img[DK_NUM_IMAGE_BINDINGS];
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
    g_bc_calls++;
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
        g_bc_calls++;
        dkCmdBufBindUniformBuffers(cb, st, b, &e, 1);
    }
}

static void bind_sbuf(DkCmdBuf cb, StageBinds *w, DkStage st, uint32_t b, DkBufExtents e)
{
    if (w && b < DK_NUM_STORAGE_BUFS) {
        w->sbuf_m |= 1u << b;
        w->sbuf[b] = e;
    } else {
        g_bc_calls++;
        dkCmdBufBindStorageBuffers(cb, st, b, &e, 1);
    }
}

static void bind_tex(DkCmdBuf cb, StageBinds *w, DkStage st, uint32_t b, DkResHandle h)
{
    if (w && b < DK_NUM_TEXTURE_BINDINGS) {
        w->tex_m |= 1u << b;
        w->tex[b] = h;
    } else {
        g_bc_calls++;
        dkCmdBufBindTextures(cb, st, b, &h, 1);
    }
}

static void bind_img(DkCmdBuf cb, StageBinds *w, DkStage st, uint32_t b, DkResHandle h)
{
    if (w && b < DK_NUM_IMAGE_BINDINGS) {
        w->img_m |= 1u << b;
        w->img[b] = h;
    } else {
        g_bc_calls++;
        dkCmdBufBindImages(cb, st, b, &h, 1);
    }
}

/* The shader for deko3d stage st in program slot (there is one at most).
   NULL: none, or the program is not loaded. */
static NvnShader *prog_stage_shader(uint32_t slot, uint32_t st)
{
    const NvnProgHost *p = nvn_prog_host(slot);
    const uint32_t n = p && p->state == 1 ? p->n : 0;
    for (uint32_t i = 0; i < n; i++) {
        if (p->sh[i]->dk_stage == st) {
            return p->sh[i];
        }
    }
    return NULL;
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

/* A constant bank of the shader: its first 8 words. */
static void skip_log_cbuf(const NvnReplayState *rs, const char *tag, uint32_t st, uint32_t ns,
                          const NvnShader *s, const NvnBind *b)
{
    uint64_t at = 0, size = 0;
    const void *cpu = NULL;
    const uint32_t game = b->slot - O2N_PACK_CBUF_GAME;
    if (b->slot == O2N_PACK_CBUF_OWN) {
        at = s->c1_gpu;
        size = s->c1_size;
        cpu = at ? c1_cpu(at) : NULL;
    } else if (game < 16) {
        at = rs->bound.ubo[ns][game][0];
        size = rs->bound.ubo[ns][game][1];
        cpu = at && size >= 32 ? gpu_cpu_any(at, 32) : NULL;
    }
    uint32_t w[8] = {0};
    if (cpu && size >= sizeof(w)) {
        memcpy(w, cpu, sizeof(w));
    }
    O2N_INFO("NVN: %s:   stage %u shader %016lx binding %u = bank %u at 0x%lx (0x%lx "
             "bytes)%s %08x %08x %08x %08x %08x %08x %08x %08x",
             tag, st, (unsigned long)s->key, (unsigned)b->binding, (unsigned)b->slot,
             (unsigned long)at, (unsigned long)size, cpu ? ":" : ", words not readable:", w[0],
             w[1], w[2], w[3], w[4], w[5], w[6], w[7]);
}

/* A storage buffer from a game slot (or a uniform one read as such): its
   first 4 words and the pool it is in, -1 for one not known. */
static void skip_log_sbuf(const NvnReplayState *rs, const char *tag, uint32_t st, uint32_t ns,
                          const NvnShader *s, const NvnBind *b)
{
    const bool uniform = (b->slot & ~15u) == O2N_PACK_SBUF_FROM_UBO;
    if (!uniform && b->slot >= 16) {
        return;
    }
    const uint32_t slot = b->slot & 15u;
    const uint64_t *buf = uniform ? rs->bound.ubo[ns][slot] : rs->bound.ssbo[ns][slot];
    const void *cpu = buf[0] && buf[1] >= 16 ? gpu_cpu_any(buf[0], 16) : NULL;
    const int pool = buf[0] ? o2n_nvn_gpu_pool(buf[0]) : 0;
    uint32_t w[4] = {0};
    if (cpu) {
        memcpy(w, cpu, sizeof(w));
    }
    O2N_INFO("NVN: %s:   stage %u shader %016lx storage binding %u = %s slot %u at "
             "0x%lx (0x%lx bytes, pool %d flags 0x%x)%s %08x %08x %08x %08x",
             tag, st, (unsigned long)s->key, (unsigned)b->binding,
             uniform ? "uniform buffer" : "storage buffer", slot, (unsigned long)buf[0],
             (unsigned long)buf[1], pool, pool > 0 ? g_nvn.pools[pool - 1].flags : 0u,
             cpu ? ":" : ", words not readable:", w[0], w[1], w[2], w[3]);
}

/* A texture: its handle, and what the descriptor in the bound pool says. */
static void skip_log_tex(const NvnReplayState *rs, const char *tag, uint32_t st, uint32_t ns,
                         const NvnShader *s, const NvnBind *b)
{
    const uint32_t h = (uint32_t)tex_handle(rs, ns, b->slot), id = h & 0xFFFFFu;
    const uint32_t *d = NULL;
    if (rs->bound.tex_pool[0] && id < rs->bound.tex_pool[1]) {
        d = (const uint32_t *)gpu_cpu_any(rs->bound.tex_pool[0] + id * 32ull, 32);
    }
    O2N_INFO("NVN: %s:   stage %u shader %016lx texture binding %u: handle 0x%08x, "
             "descriptor %u: image at 0x%lx, %ux%u%s",
             tag, st, (unsigned long)s->key, (unsigned)b->binding, h, id,
             d ? (unsigned long)tic_addr(d) : 0ul, d ? (d[4] & 0xFFFFu) + 1 : 0,
             d ? (d[5] & 0xFFFFu) + 1 : 0, d ? "" : " (descriptor not readable)");
}

/* All a shader reads. tag tells why: "gpu_skip" for work left out (the first
   8 draws and 8 dispatches), "own constants" for own_first. */
static SELDOM void skip_log_shader(const NvnQueueHost *q, const char *tag, uint32_t st,
                            const NvnShader *s)
{
    const NvnReplayState *rs = &q->rs;
    const uint32_t ns = k_nvn_stage[st];
    for (uint32_t k = 0; k < s->ncbuf; k++) {
        skip_log_cbuf(rs, tag, st, ns, s, &s->cbuf[k]);
    }
    for (uint32_t k = 0; k < s->nsbuf; k++) {
        skip_log_sbuf(rs, tag, st, ns, s, &s->sbuf[k]);
    }
    for (uint32_t k = 0; k < s->ntex; k++) {
        skip_log_tex(rs, tag, st, ns, s, &s->tex[k]);
    }
}

/* The shaders of the programs bound for graphics. */
static SELDOM void skip_log_stages(const NvnQueueHost *q, const char *tag)
{
    for (uint32_t st = 0; st < DkStage_MaxGraphics; st++) {
        const NvnShader *s = prog_stage_shader(q->rs.prog.gfx[st], st);
        if (s) {
            skip_log_shader(q, tag, st, s);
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

/* An indexed draw: its first indices, then its shaders. */
static SELDOM void skip_log_idx(NvnQueueHost *q, const RecDrawIdx *r, const char *tag)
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
    skip_log_stages(q, tag);
}

/* A direct draw gpu_skip left out: logged when its vertices times instances
   are more than twice the most logged so far. Shows whether the draws of a
   listed shader ever ask for far more work than usual. */
static SELDOM void skip_big(const NvnQueueHost *q, uint32_t count, uint32_t inst)
{
    static uint64_t most;
    const uint64_t work = (uint64_t)count * (inst ? inst : 1);
    if (work <= 2 * most) {
        return;
    }
    most = work;
    O2N_INFO("NVN: gpu_skip: queue %u: no larger draw was left out until now than %u vertices in "
             "%u instances",
             queue_index(q) + 1, count, inst);
}

/* A dispatch gpu_skip left out, the first 8. groups NULL: indirect. */
static SELDOM void skip_log_dispatch(const NvnQueueHost *q, const NvnShader *cs, const uint32_t *groups)
{
    static uint32_t told;
    if (told == 8) {
        return;
    }
    told++;
    static const uint32_t none[3];
    const uint32_t *g = groups ? groups : none;
    O2N_INFO("NVN: gpu_skip: queue %u: compute shader %016lx did not run for %u x %u x %u groups%s",
             queue_index(q) + 1, (unsigned long)cs->key, g[0], g[1], g[2],
             groups ? "" : " (indirect)");
    skip_log_shader(q, "gpu_skip", DkStage_Compute, cs);
}

/* gpu_marks: the handles each queue bound last, [0] for its graphics stages
   and [1] for compute. A mark takes them along for the draw or dispatch
   behind it. */
#define MK_TEX 6u
typedef struct {
    uint32_t h[MK_TEX]; /* the first of them */
    uint8_t n, total; /* handles kept, and bound */
    uint8_t img;      /* bit i: h[i] is an image's */
} MkTex;
static MkTex g_mk_cur[NVN_MAX_QUEUES][2];
static bool g_mk_want;

static void mk_tex(uint32_t qi, bool compute, uint32_t h, bool image)
{
    if (!g_mk_want || qi >= NVN_MAX_QUEUES) {
        return;
    }
    MkTex *m = &g_mk_cur[qi][compute];
    if (m->n < MK_TEX) {
        m->h[m->n] = h;
        m->img |= (uint8_t)(image << m->n);
        m->n++;
    }
    m->total += m->total < UINT8_MAX;
}

/* What is wrong with descriptor id of the bound texture pool: the end of a
   sentence, or NULL if nothing is or the CPU cannot tell. */
static SELDOM const char *tic_fault(const NvnReplayState *rs, uint32_t id)
{
    if (id >= rs->bound.tex_pool[1]) {
        return "is past the bound pool";
    }
    const uint32_t *const d = tic_words(rs, id);
    if (!d || tic_addr(d)) {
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
   Once for each shader and binding, TEX0_MAX lines at most. */
#define TEX0_MAX 24u
static uint64_t g_tex0_seen[TEX0_MAX];
static uint32_t g_tex0_n;
static SELDOM void tex0_check(const NvnReplayState *rs, const NvnShader *s, uint32_t binding,
                       uint32_t slot, uint32_t h, bool image)
{
    const uint32_t id = h & 0xFFFFFu;
    const bool look = g_tex0_n < TEX0_MAX && rs->bound.tex_pool[0];
    const char *const fault = look ? tic_fault(rs, id) : NULL;
    if (!fault) {
        return;
    }
    const uint64_t place = (uint64_t)binding << 56 ^ (uint64_t)image << 63;
    if (key_note(g_tex0_seen, &g_tex0_n, TEX0_MAX, s->key ^ place)) {
        O2N_ERR("NVN: shader %016lx (deko3d stage %u) uses %s binding %u, in the game slot 0x%x, "
                "with handle 0x%08x, but descriptor %u %s",
                (unsigned long)s->key, s->dk_stage, image ? "image" : "texture", binding, slot, h,
                id, fault);
    }
}

static uint64_t g_presents_seen; /* the game's presents so far (pass_present) */
