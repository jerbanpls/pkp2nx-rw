/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* The pools' descriptor sets; an address of 0 leaves the one bound. */
static inline void op_pool(NvnQueueHost *q, uint32_t op, const RecPool *r)
{
    if (!r->addr) {
        return;
    }
    uint64_t *bound;
    if (op == OP_TEX_POOL) {
        dkCmdBufBindImageDescriptorSet(q->cb, r->addr, r->n);
        bound = q->rs.bound.tex_pool;
    } else {
        dkCmdBufBindSamplerDescriptorSet(q->cb, r->addr, r->n);
        bound = q->rs.bound.samp_pool;
    }
    bound[0] = r->addr;
    bound[1] = r->n;
}

/* A direct draw, indexed or not. The two records share the place of the
   fields both have (asserted). */
#define DRAW_FIELD(f) (offsetof(RecDraw, f) == offsetof(RecDrawIdx, f))
_Static_assert(DRAW_FIELD(prim) && DRAW_FIELD(count) && DRAW_FIELD(base_instance) &&
                   DRAW_FIELD(instances) &&
                   offsetof(RecDraw, first) == offsetof(RecDrawIdx, type),
               "op_draw reads both records");
#undef DRAW_FIELD
static inline void op_draw(NvnQueueHost *q, uint32_t op, const void *pl)
{
    const RecDrawIdx *const x = pl; /* without indices: type is the first vertex */
    const bool indexed = op == OP_DRAW_IDX;
    q->rs.rt.written = 1;
    if (!draw_ready(q)) {
        if (g_skip_last) {
            skip_log_draw(q, op, pl);
        }
        return;
    }
    if (g_o2n_gfx.diagnostics && indexed && own_first(&q->rs)) {
        draw_log(q, op, pl, "own constants");
    }
    mk_counts(x->count, x->instances);
    const bool stretch = (g_o2n_gfx.scene_upscale || g_o2n_gfx.scene_fxaa) &&
                         scene_stretch_begin(q, x->count, x->instances);
    if (indexed) {
        dkCmdBufBindIdxBuffer(q->cb, (DkIdxFormat)x->type, x->ib);
        note_buffer(x->ib, USED_AS_INDEX);
    }
    c0_base_instance(q->cb, &q->rs, x->base_instance);
    if (indexed) {
        dkCmdBufDrawIndexed(q->cb, (DkPrimitive)x->prim, x->count, x->instances, 0, x->base_vertex,
                            x->base_instance);
    } else {
        dkCmdBufDraw(q->cb, (DkPrimitive)x->prim, x->count, x->instances, x->type,
                     x->base_instance);
    }
    scene_draw_note(&q->rs.view.port[0]);
    if (stretch) {
        scene_stretch_end(q);
    }
    if (g_hls.state == HLS_TAKING) {
        hls_after_draw(q, op, pl);
    }
}

static inline void op_draw_indirect(NvnQueueHost *q, bool indexed, const RecDrawIndirect *r)
{
    q->rs.rt.written = 1;
    (void)draw_indirect_at(q, indexed, r);
}

/* What became of a dispatch: it counts as a draw, or as skipped (it cannot
   run), or as nothing here (it is left out on purpose, or counted already). */
typedef enum { DISPATCH_RUNS, DISPATCH_SKIPPED, DISPATCH_LEFT_OUT } Dispatch;

/* The compute shader of the bound program, *cs, for a dispatch of these
   groups (NULL: indirect). A program without one has NULL and runs. */
static Dispatch dispatch_shader(NvnQueueHost *q, const uint32_t *groups, NvnShader **cs)
{
    const NvnProgHost *const p = nvn_prog_host(q->rs.prog.compute);
    *cs = NULL;
    if (!p || p->state != 1) {
        return DISPATCH_SKIPPED;
    }
    for (NvnShader *const *s = p->sh, *const *const end = s + p->n; s < end; s++) {
        *cs = (*s)->dk_stage == DkStage_Compute ? *s : *cs;
    }
    if (*cs && g_bisect_phase && bisect_shader(*cs)) {
        g_bisect_left_out++;
        return DISPATCH_LEFT_OUT;
    }
    if (*cs && g_skip_n && skip_shader(*cs)) {
        if (++g_skip_left_out == 1) {
            O2N_INFO("NVN: gpu_skip: here the first dispatch goes missing, for a shader in the "
                     "list");
        }
        skip_log_dispatch(q, *cs, groups);
        return DISPATCH_LEFT_OUT;
    }
    return DISPATCH_RUNS;
}

/* The compute bindings for a dispatch. They are sent when something changed,
   another queue took the slots, or the shader reads its group counts and
   those are others; if not, the slots are in use for longer. */
static void dispatch_bind(NvnQueueHost *q, const NvnShader *cs, const uint32_t *groups)
{
    const bool due = c0_want_groups(cs, groups) || (q->rs.dirty & NVN_DIRTY_COMPUTE);
    if (due || !cs_bound_use(queue_index(q))) {
        bind_compute(q);
    }
}

/* The dispatch itself: of these groups, or (NULL) of those at GPU address
   args. The order against earlier compute work is the caller's. */
static void dispatch_send(NvnQueueHost *q, uint64_t key, const uint32_t *groups, uint64_t args)
{
    mk_mark(q, true);
    if (!groups) {
        mk_indirect(q, args);
    }
    const DkGpuAddr end = oq_start(q, key);
    if (groups) {
        dkCmdBufDispatchCompute(q->cb, groups[0], groups[1], groups[2]);
    } else {
        dkCmdBufDispatchComputeIndirect(q->cb, args);
    }
    oq_end(q, end);
    q->draws++;
    compute_open(q, key);
}

static Dispatch dispatch_direct(NvnQueueHost *q, const uint32_t groups[3])
{
    NvnShader *cs;
    const Dispatch d = dispatch_shader(q, groups, &cs);
    if (d != DISPATCH_RUNS) {
        return d;
    }
    dispatch_bind(q, cs, groups);
    if (q->rs.sbuf_missing & NVN_DIRTY_COMPUTE) {
        sbuf_skip(q, "dispatch");
        return DISPATCH_LEFT_OUT;
    }
    if (cs && cs->scratch > q->scratch) {
        oq_big();
        const bool ran = big_dispatch(q, cs, groups);
        q->draws += ran;
        return ran ? DISPATCH_RUNS : DISPATCH_SKIPPED;
    }
    const uint64_t key = cs ? cs->key : 0;
    compute_before_dispatch(q, key);
    fp_dispatch(q, key, groups);
    dispatch_send(q, key, groups, 0);
    return DISPATCH_RUNS;
}

static __attribute__((noinline)) void op_dispatch(NvnQueueHost *q, const RecWords *r)
{
    const uint32_t *g = r->words;
    if (!g[0] || !g[1] || !g[2]) {
        return; /* no work; whether the GPU takes a job with a zero grid size is not known */
    }
    q->skipped_draws += dispatch_direct(q, g) == DISPATCH_SKIPPED;
}

static Dispatch dispatch_indirect(NvnQueueHost *q, uint64_t args)
{
    if (!args || (args & 3)) {
        return DISPATCH_SKIPPED;
    }
    NvnShader *cs;
    const Dispatch d = dispatch_shader(q, NULL, &cs);
    if (d != DISPATCH_RUNS) {
        return d;
    }
    if (cs && cs->scratch > q->scratch) {
        /* The big-scratch queue wants the grid size, and it is in GPU memory. */
        ONCE("NVN: an indirect dispatch is not run: its shader's scratch is above the 0x%x per "
             "warp of the queue",
             q->scratch);
        return DISPATCH_SKIPPED;
    }
    dispatch_bind(q, cs, NULL);
    if (q->rs.sbuf_missing & NVN_DIRTY_COMPUTE) {
        sbuf_skip(q, "indirect dispatch");
        return DISPATCH_LEFT_OUT;
    }
    const uint64_t key = cs ? cs->key : 0;
    compute_before_dispatch(q, key);
    c0_copy_groups(q->cb, cs, args);
    dispatch_send(q, key, NULL, args);
    return DISPATCH_RUNS;
}

static __attribute__((noinline)) void op_dispatch_indirect(NvnQueueHost *q, const RecBuffer *r)
{
    q->skipped_draws += dispatch_indirect(q, r->addr) == DISPATCH_SKIPPED;
}

/* The host sync a fence or wait record names, or NULL. */
static inline NvnSyncHost *rec_sync(const RecWords *r)
{
    const uint32_t i = r->words[0] - 1; /* 0 wraps */
    return i < NVN_MAX_SYNCS ? &g_nvn.syncs[i] : NULL;
}

static inline void op_fence(NvnQueueHost *q, const RecWords *r)
{
    NvnSyncHost *s = rec_sync(r);
    if (!s) {
        return;
    }
    if (g_pools_through_l2) {
        /* The game reads its GPU-uncached pools once the sync has passed, but
           they are in the GPU's L2 here, which deko3d writes back at the next
           submit only: so the work before the sync is waited for and written
           back now. */
        dkCmdBufBarrier(q->cb, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    }
    compute_wait(q);
    dkCmdBufSignalFence(q->cb, &s->fence, true);
    __atomic_store_n(&s->state, 1, __ATOMIC_RELEASE);
}

static inline void op_wait(NvnQueueHost *q, const RecWords *r)
{
    NvnSyncHost *s = rec_sync(r);
    if (s && s->state == 1) {
        dkCmdBufWaitFence(q->cb, &s->fence);
    }
}

/* The bytes in GPU memory that region r of a texel buffer covers: its texels
   are one line, so copies to and from it are buffer copies. *t: the texel
   buffer, NULL when the target is none; a size of 0: r does not fit it. */
static uint32_t texel_line(const RecTarget *target, const NvnCopyRegion *r, const NvnTexHost **t,
                           uint64_t *gpu)
{
    const NvnTexHost *h = nvn_tex_host(target->tex);
    *t = h && h->ok && h->buffer && h->tbuf_bpp ? h : NULL;
    if (!*t || r->x < 0 || r->width <= 0 || r->height > 1 || r->depth > 1 ||
        (uint64_t)r->x + (uint64_t)r->width > h->width) {
        return 0;
    }
    *gpu = h->gpu + (uint64_t)r->x * h->tbuf_bpp;
    return (uint32_t)r->width * h->tbuf_bpp;
}

/* The buffer side of a copy with an image. deko3d's rowLength and
   imageHeight are strides in bytes (0: packed), as NVN's row and image
   strides are. */
static DkCopyBuf copy_buf(uint64_t gpu, int64_t row, int64_t image)
{
    return (DkCopyBuf){gpu, row > 0 ? (uint32_t)row : 0, image > 0 ? (uint32_t)image : 0};
}

/* A copy between a buffer and a texture region, in either direction. */
typedef struct {
    const RecTarget *tex;
    const NvnCopyRegion *region;
    uint64_t buf;
    int64_t row, image; /* the buffer's strides */
    uint32_t flags;     /* NVN_COPY_* */
    bool to_buf;
} LinearCopy;

/* The one with a texel buffer in the texture's place, which has no image:
   plain bytes. False: it is a texture. */
static bool copy_texels(NvnQueueHost *q, const LinearCopy *c)
{
    const NvnTexHost *line;
    uint64_t at;
    const uint32_t bytes = texel_line(c->tex, c->region, &line, &at);
    if (bytes) {
        dkCmdBufCopyBuffer(q->cb, c->to_buf ? at : c->buf, c->to_buf ? c->buf : at, bytes);
        return true;
    }
    if (!line) {
        return false;
    }
    static bool told[2];
    if (!told[c->to_buf]) {
        told[c->to_buf] = true;
        O2N_ERR("NVN: copy %s a buffer left out: texels %d+%d (x %d x %d) are not all in the texel "
                "buffer, which has %u",
                c->to_buf ? "to" : "from", c->region->x, c->region->width, c->region->height,
                c->region->depth, line->width);
    }
    return true;
}

/* Cuts such a copy to what the texture has, as copy_fit does one between
   textures. The buffer keeps the strides of the whole region, also where the
   game left them out (packed). Blocks count whole, for the small levels of a
   compressed texture. False: nothing left to copy. */
static bool linear_fit(const LinearCopy *c, DkImageRect *at, DkCopyBuf *buf)
{
    static uint32_t told;
    const uint32_t format = copy_format(c->tex);
    const NvnTexHost *const t = nvn_tex_host(c->tex->tex);
    const O2nTexelRows whole = o2n_nvn_texel_rows(format, c->region->width, c->region->height);
    if (!whole.row_bytes || t->target == NVN_TARGET_1D_ARRAY) { /* there y is a layer */
        return true;
    }
    const uint32_t bw = whole.block.w, bh = whole.block.h;
    const Size2 want = {at->width, at->height}, has = copy_extent(c->tex);
    const Size2 fits = {copy_inside(at->x, want.w, (has.w + bw - 1) / bw * bw),
                        copy_inside(at->y, want.h, (has.h + bh - 1) / bh * bh)};
    if (fits.w == want.w && fits.h == want.h) {
        return true;
    }
    if (told++ < 4) {
        O2N_INFO("NVN: only %ux%u of a copy of %ux%u %s a buffer are inside texture %u (%ux%u "
                 "there): the rest is left out",
                 fits.w, fits.h, want.w, want.h, c->to_buf ? "to" : "from", c->tex->tex, has.w,
                 has.h);
    }
    buf->rowLength = buf->rowLength ? buf->rowLength : (uint32_t)whole.row_bytes;
    buf->imageHeight = buf->imageHeight ? buf->imageHeight : buf->rowLength * whole.rows;
    at->width = fits.w;
    at->height = fits.h;
    return fits.w && fits.h;
}

/* True: an image was copied. */
static __attribute__((noinline)) bool linear_copy(NvnQueueHost *q, const LinearCopy *c)
{
    fp_copy(q); /* also if nothing comes of the copy */
    if (copy_texels(q, c)) {
        return false;
    }
    DkImageView view;
    if (!target_view(c->tex, &view)) {
        static bool told[2];
        if (!told[c->to_buf]) {
            told[c->to_buf] = true;
            O2N_ERR("NVN: skipped: a %s copy, as its texture has no image",
                    c->to_buf ? "texture-to-buffer" : "buffer-to-texture");
        }
        return false;
    }
    DkCopyBuf buf = copy_buf(c->buf, c->row, c->image);
    const uint32_t flips = copy_flags(c->flags) & DkBlitFlag_Flip_Mask;
    DkImageRect at = rect(c->region);
    if (!linear_fit(c, &at, &buf)) {
        return false;
    }
    at.z += view_slices(c->tex).first;
    if (c->to_buf) {
        wlog_buf(q, W_BUF, c->buf, 0);
        dkCmdBufCopyImageToBuffer(q->cb, &view, &at, &buf, flips);
    } else {
        wlog_tex(q, W_B2T, c->tex, c->region);
        color_seen_note(q, c->tex);
        dkCmdBufCopyBufferToImage(q->cb, &buf, &view, &at, flips);
    }
    return true;
}

static __attribute__((noinline)) void op_copy_b2t(NvnQueueHost *q, const RecCopyB2T *r)
{
    const LinearCopy c = {&r->dst, &r->r, r->src, r->row, r->image, r->flags, false};
    (void)linear_copy(q, &c);
}

/* The other way: the game reads a texture region back into a buffer. */
static __attribute__((noinline)) void op_copy_t2b(NvnQueueHost *q, const RecCopyT2B *r)
{
    static uint32_t told;
    const LinearCopy c = {&r->src, &r->r, r->dst, r->row, r->image, r->flags, true};
    if (linear_copy(q, &c) && told++ < 4) {
        const NvnCopyRegion *const from = &r->r;
        const Size2 has = copy_extent(&r->src);
        O2N_INFO("NVN: the game reads a texture back: texture %u (%ux%u at that level, 0x0: not "
                 "known), region %d,%d,%d %dx%dx%d, into a buffer with strides %ld/%ld",
                 r->src.tex, has.w, has.h, from->x, from->y, from->z, from->width, from->height,
                 from->depth, r->row, r->image);
    }
}

/* Texture copies with a block-compressed texture on either side. A region is
   given in texels by NVN. deko3d 0.5.0 hands the numbers of
   dkCmdBufCopyImage to the copy engine as they are, which reads them as
   blocks (BlitCopyEngine multiplies x and width by a block's bytes); deko3d
   converts only in its buffer copies. So the conversion is done here, for
   each side with its own block size, and that also makes raw copies fit
   between a compressed texture and one with a texel for each block.
   dkCmdBufBlitImage would not help, because it replaces the source origin by
   the one of the destination. */
static void copy_blocks(NvnQueueHost *q, const RecCopyT2T *r, CopySide *src, CopySide *dst)
{
    rect_to_blocks(&src->r, src->bw, src->bh);
    rect_to_blocks(&dst->r, dst->bw, dst->bh);
    DkImageRect *const sr = &src->r, *const dr = &dst->r;
    if (sr->width != dr->width || sr->height != dr->height) {
        ONCE("NVN: a copy between block-compressed textures cannot scale (%ux%u blocks to %ux%u): "
             "only what both have is copied",
             sr->width, sr->height, dr->width, dr->height);
        dr->width = sr->width = sr->width < dr->width ? sr->width : dr->width;
        dr->height = sr->height = sr->height < dr->height ? sr->height : dr->height;
    }
    ONCE_INFO("NVN: block-compressed textures are copied in blocks (first copy: %ux%u of them, "
              "texels a block %ux%u -> %ux%u, from %u,%u to %u,%u)",
              sr->width, sr->height, src->bw, src->bh, dst->bw, dst->bh, sr->x, sr->y, dr->x,
              dr->y);
    wlog_tex(q, W_COPY, &r->dst, &r->dr);
    copy_image(q, src, dst, copy_flags(r->flags));
}

static __attribute__((noinline)) void op_copy_t2t(NvnQueueHost *q, const RecCopyT2T *r)
{
    fp_copy(q);
    const RecTarget *s = &r->src, *d = &r->dst;
    DkImageView sv, dv;
    if (!target_view(s, &sv) || !target_view(d, &dv)) {
        ONCE("NVN: copy between textures left out: one of them is without an image");
        return;
    }
    color_seen_note(q, d);
    const bool dlss = r->mark == REC_T2T_DLSS;
    if (dlss && (g_o2n_gfx.scene_upscale || g_o2n_gfx.scene_fxaa) && dlss_upscale(q, r)) {
        wlog_tex(q, W_DLSS, d, &r->dr);
        return;
    }
    DkImageRect sr = rect(&r->sr), dr = rect(&r->dr);
    if (!copy_fit(s, &sr, d, &dr)) {
        return;
    }
    sr.z += view_slices(s).first;
    dr.z += view_slices(d).first;
    CopySide from = {.t = s, .v = &sv, .r = sr}, to = {.t = d, .v = &dv, .r = dr};
    copy_block(s, &from.bw, &from.bh);
    copy_block(d, &to.bw, &to.bh);
    const bool converts = copy_converts(s, d); /* logs a pair of formats once, blocks or not */
    if (from.bw * from.bh > 1 || to.bw * to.bh > 1) {
        copy_blocks(q, r, &from, &to);
        return;
    }
    const bool raw = !converts && !(r->flags & NVN_COPY_ENGINE_2D) && sr.width == dr.width &&
                     sr.height == dr.height;
    wlog_tex(q, dlss ? W_DLSS : raw ? W_COPY : W_BLIT, d, &r->dr);
    if (raw) {
        copy_image(q, &from, &to, copy_flags(r->flags));
    } else {
        blit_image(q, &from, &to, copy_flags(r->flags));
    }
}

static inline void op_copy_buf(NvnQueueHost *q, const RecCopyBuf *r)
{
    fp_copy(q);
    if (r->size && r->size <= UINT32_MAX) {
        wlog_buf(q, W_BUF, r->dst, r->size);
        dkCmdBufCopyBuffer(q->cb, r->src, r->dst, (uint32_t)r->size);
    }
}

static __attribute__((noinline)) void op_depth_bounds(NvnQueueHost *q, const RecWords *r)
{
    const bool on = r->words[0] != 0;
    float lim[2];
    memcpy(lim, &r->words[1], sizeof(lim));
    if (on) {
        ONCE("NVN: the game uses the depth bounds test for the first time, from %d/1000 to %d/1000",
             (int)(lim[0] * 1000.0f), (int)(lim[1] * 1000.0f));
    }
    dkCmdBufSetDepthBounds(q->cb, on, lim[0], lim[1]);
    q->rs.depth.bounds = on;
}

/* NVN's patches have 1 to 32 vertices. deko3d puts the size unchecked into
   an inline method (13 bits), where a larger one would break the command
   word. */
static inline void op_patch_size(NvnQueueHost *q, const RecWords *r)
{
    uint32_t n = r->words[0];
    if (n - 1 > 31) {
        ONCE("NVN: SetPatchSize(%u): outside 1..32; clamped", n);
        n = n ? 32 : 1;
    }
    dkCmdBufSetPatchSize(q->cb, n);
}

static inline void op_poly_offset(NvnQueueHost *q, const RecWords *r)
{
    if (held_back(q->rs.unshown)) {
        o2n_held_depth_bias(&q->rs.held, r->words);
    } else {
        depth_bias_send(q->cb, r->words);
    }
}

/* Stencil value mask (0), reference (1) or write mask of the faces named;
   deko3d sets a face's three together. */
static inline void op_stencil(NvnQueueHost *q, const RecWords *r)
{
    NvnReplayState *rs = &q->rs;
    const uint32_t what = r->words[0], faces = r->words[1];
    uint8_t *field = what == 0   ? rs->depth.stencil_mask
                     : what == 1 ? rs->depth.stencil_ref
                                 : rs->depth.stencil_vmask;
    const bool hold = held_back(rs->unshown);
    for (uint32_t left = faces & 3; left; left &= left - 1) {
        const uint32_t face = (uint32_t)__builtin_ctz(left);
        field[face] = (uint8_t)r->words[2];
        if (!hold) {
            stencil_send(q->cb, rs, face);
        }
    }
    if (hold) {
        o2n_held_stencil(&rs->held, faces);
    }
}

/* Counter reports: a 64-bit value and a 64-bit timestamp, 16 bytes in both
   APIs. The table is in the order of NVN's counter types. */
static __attribute__((noinline)) void op_counter(NvnQueueHost *q, const RecBuffer *r)
{
    static const uint8_t k_counter[] = {
        DkCounter_Timestamp,
        DkCounter_SamplesPassed,
        DkCounter_InputVertices,
        DkCounter_InputPrimitives,
        DkCounter_VertexShaderInvocations,
        DkCounter_TessControlShaderInvocations,
        DkCounter_TessEvaluationShaderInvocations,
        DkCounter_GeometryShaderInvocations,
        DkCounter_FragmentShaderInvocations,
        DkCounter_TessEvaluationShaderPrimitives,
        DkCounter_GeometryShaderPrimitives,
        DkCounter_ClipperInputPrimitives,
        DkCounter_ClipperOutputPrimitives,
        DkCounter_PrimitivesGenerated,
        DkCounter_TransformFeedbackPrimitivesWritten,
        DkCounter_ZcullStats,
        DkCounter_TimestampPipelineTop,
    };
    uint32_t type = r->stage;
    const bool known = type < sizeof(k_counter);
    if (r->slot == 1) { /* ResetCounter; for the timestamps deko3d resets samples passed */
        if (known) {
            dkCmdBufResetCounter(q->cb, (DkCounter)k_counter[type]);
        } else {
            ONCE("NVN: ResetCounter type %u is unknown; skipped", type);
        }
        return;
    }
    if (!known) {
        ONCE("NVN: ReportCounter: type %u is not one the runtime knows; the game gets a timestamp",
             type);
        type = 0;
    }
    wlog_buf(q, W_REPORT, r->addr, 16);
    dkCmdBufReportCounter(q->cb, (DkCounter)k_counter[type], r->addr);
    ts_note(q, r->addr, type);
}

/* deko3d's constant update takes the buffer's size in units of 256 bytes. */
static inline void op_update_ubo(NvnQueueHost *q, const RecUpdateUbo *r)
{
    const uint32_t whole = (r->ubo_size + 0xFF) & ~0xFFu;
    const bool buf_ok = r->ubo && !(r->ubo & 0xFF) && whole <= 0x10000;
    const bool part_ok = !((r->off | r->size) & 3) && r->size && r->size <= 0x7FFC &&
                         r->off + r->size <= whole;
    if (!buf_ok || !part_ok) {
        ONCE("NVN: skipped: a uniform buffer update of 0x%x bytes at offset 0x%x of the 0x%x at "
             "0x%lx, whose alignment deko3d does not take",
             r->size, r->off, r->ubo_size, LU(r->ubo));
        return;
    }
    dkCmdBufPushConstants(q->cb, r->ubo, whole, r->off, r->size, r->data);
}

/* One side of a multisample resolve; all 0 without a texture. */
typedef struct {
    Size2 size; /* at the level that is bound */
    uint32_t samples, target;
} ResolveSide;

static ResolveSide resolve_side(const RecTarget *t)
{
    const NvnTexHost *const h = nvn_tex_host(t->tex);
    return (ResolveSide){target_size(t), h ? h->samples : 0, h ? h->target : 0};
}

static __attribute__((noinline)) void op_resolve(NvnQueueHost *q, const RecResolve *r)
{
    const ResolveSide s = resolve_side(&r->src), d = resolve_side(&r->dst);
    /* deko3d resolves one 2D image into another. */
    const bool layered = nvn_tex_host(r->src.tex) &&
                         (s.target == NVN_TARGET_2D_MULTISAMPLE_ARRAY ||
                          d.target == NVN_TARGET_2D_ARRAY || d.target == NVN_TARGET_1D_ARRAY);
    const bool same = s.size.w == d.size.w && s.size.h == d.size.h;
    DkImageView from, to;
    if (s.samples <= 1 || d.samples != 1 || layered || !same || !target_view(&r->src, &from) ||
        !target_view(&r->dst, &to)) {
        ONCE("NVN: skipped: a multisample resolve that is none for deko3d: %u sample(s) %ux%u to "
             "%u sample(s) %ux%u (layered: %d)",
             s.samples, s.size.w, s.size.h, d.samples, d.size.w, d.size.h, layered);
        return;
    }
    fp_copy(q);
    wlog_tex(q, W_RESOLVE, &r->dst, NULL);
    color_seen_note(q, &r->dst);
    dkCmdBufResolveImage(q->cb, &from, &to);
}

/* Commands with no way on the Switch 1: named once each. */
static __attribute__((noinline)) void op_unsupported(const RecWords *r)
{
    static uint32_t told;
    const uint32_t what = r->words[0] < U_COUNT ? r->words[0] : 0;
    if (!(told >> what & 1)) {
        told |= 1u << what;
        O2N_ERR("NVN: the Switch 1 has nothing for %s; the command is passed over",
                unsupported_name(what));
    }
    g_nvn.unsupported[what]++;
}

/* The colour state is one word, as in the record. */
static inline void op_color(DkCmdBuf cb, const RecWords *w)
{
    DkColorState state;
    memcpy(&state, w->words, sizeof(uint32_t));
    dkCmdBufBindColorState(cb, &state);
}

static inline void op_vattrib(NvnQueueHost *q, const RecWords *w)
{
    NvnReplayState *rs = &q->rs;
    if (held_back(rs->unshown)) {
        o2n_held_vattrib(&rs->held, w->words, w->n); /* until a draw is done after all */
    } else {
        attribs_send(rs, q->cb, w->words, w->n);
    }
}

static void op_report_value(NvnQueueHost *q, const RecBuffer *r)
{
    const bool aligned = !(r->addr & 3);
    if (r->addr && aligned) {
        wlog_buf(q, W_REPORT, r->addr, 4);
        dkCmdBufReportValue(q->cb, r->slot, r->addr);
    }
}
