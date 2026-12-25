/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* The destination-alpha capture starts with the record of q in replay, a blend
   state, for the texture that queue qi draws into. */
static void hl_start(const NvnQueueHost *q, uint32_t qi)
{
    g_hl.state = HL_RUNS;
    g_hl.tex = g_hl.bound[qi].tex;
    O2N_INFO("NVN cap: here is the first blend that reads destination alpha (record %lu, queue %u, "
             "into colour texture %u): next come the %u records that led to it and what else this "
             "frame records for that target",
             LU(q->records), qi + 1, g_hl.tex, HL_BEFORE);
    if (g_cap.kind == CAP_NONE) { /* else the capture that runs logs them */
        cap_start(CAP_ALPHA, 1, g_pres.seen + 1);
        hl_led_to(q, HL_BEFORE);
    }
}

/* What a blend state has to do with the target's alpha: it reads it, or it
   leaves the colour alone, as the draws of the mask do (they come before). */
enum { HL_READS = 1, HL_KEEPS_COLOUR = 2 };
static uint32_t hl_blend_use(const RecWords *r)
{
    DkBlendState b;
    _Static_assert(sizeof(b) == sizeof(r->words[0]), "a blend state in a record");
    memcpy(&b, &r->words[1], sizeof(b));
    /* The alpha factors are the third and fourth of these. */
    const uint32_t of[4] = {b.srcColorBlendFactor, b.dstColorBlendFactor, b.srcAlphaBlendFactor,
                            b.dstAlphaBlendFactor};
    uint32_t use = 0;
    for (uint32_t i = 0; i < 4; i++) {
        if (of[i] == DkBlendFactor_DstAlpha || of[i] == DkBlendFactor_InvDstAlpha) {
            use = HL_READS;
        }
    }
    if (of[0] == DkBlendFactor_Zero && of[1] == DkBlendFactor_One &&
        b.colorBlendOp == DkBlendOp_Add) {
        use |= HL_KEEPS_COLOUR;
    }
    return use;
}

/* What queue qi has bound now, of what that capture asks for: colour target 0
   and vertex buffer 0. */
static void hl_follow(uint32_t qi, const CapRec *rec)
{
    if (rec->op == OP_RENDER_TARGETS) {
        const RecRenderTargets *const r = rec->pl;
        g_hl.bound[qi] = r->ncolor ? r->color[0] : (RecTarget){0};
    } else if (rec->op == OP_VBUF) {
        const RecBuffer *const r = rec->pl;
        if (r->slot == 0) {
            g_hl.vb.addr = r->addr;
            g_hl.vb.size = r->size;
        }
    } else if (rec->op == OP_VSTREAM) {
        const RecWords *const r = rec->pl;
        g_hl.vb.stride = r->n ? r->words[0] : 0;
    }
}

/* For each record until that capture is over: looks for the blend state. */
static void hl_watch(NvnQueueHost *q, const CapRec *rec)
{
    const uint32_t qi = queue_index(q);
    hl_follow(qi, rec);
    if (rec->op != OP_BLEND || g_hl.state != HL_WAITS || !g_hl.bound[qi].tex) {
        return;
    }
    const uint32_t use = hl_blend_use(rec->pl);
    /* The pictures only in a window's texture, where the interface is drawn
       last: the targets of 3D passes get alpha alone too, and are not
       meant. */
    if (use && g_o2n_gfx.diagnostics && g_hls.state == HLS_WATCHING &&
        window_tex(g_hl.bound[qi].tex)) {
        hls_begin(q, qi);
    }
    if (use & HL_READS) {
        hl_start(q, qi);
    }
}

/* Why target_view had nothing for a texture the record names. */
static const char *no_image_why(const NvnTexHost *h)
{
    if (!h) {
        return "no such texture";
    }
    if (!h->used) {
        return "it was finalized by the game well before this command came to run";
    }
    return h->ok ? "no image could be made for the view it wants" : "its image was not made";
}

/* The images of a record's targets, for rt_bind. list points into colour: it
   stays where it was made. */
typedef struct {
    DkImageView colour[8], depth;
    const DkImageView *list[8];
    uint32_t n; /* colour targets to bind */
    bool has_depth;
} TargetViews;

/* The slot named by colour target i has no image: the bind goes without it. */
static __attribute__((noinline)) void colour_missing_log(const RecTarget *t, uint32_t i)
{
    static const NvnTexHost k_none;
    const NvnTexHost *const h = nvn_tex_host(t->tex), *const x = h ? h : &k_none;
    ONCE("NVN: no image for render target %u (texture %u, NVN format 0x%x, %ux%u, pool %u: "
         "%s); neither it nor any target after it is bound",
         i, t->tex, x->format, x->width, x->height, x->pool, no_image_why(h));
}

static __attribute__((noinline)) void not_depth_log(const RecTarget *t)
{
    static uint32_t left = 4; /* lines */
    if (!left) {
        return;
    }
    left--;
    static const NvnTexHost k_none;
    const NvnTexHost *const h = nvn_tex_host(t->tex), *const x = h ? h : &k_none;
    O2N_ERR("NVN: no depth target is bound: the one asked for is texture %u (%ux%u%s) of NVN "
            "format 0x%x, which has no depth or stencil, and the GPU would stop the channel",
            t->tex, x->width, x->height, x->fini ? ", finalized" : "", x->format);
}

static void note_uncached_target(const RecTarget *t, uint32_t i)
{
    const NvnTexHost *const h = nvn_tex_host(t->tex);
    if (h) {
        note_uncached(h->pool, 1ull << 63 | (uint64_t)h->width << 24 | h->height << 8 | h->format,
                      "colour target %u (%ux%u, NVN format 0x%x)", i, h->width, h->height,
                      h->format);
    }
}

/* Makes the views of a record's targets. deko3d reads every entry it is
   given, so the list stops at the first colour target without an image and
   the ones behind it are not bound.
     The depth target must have a depth or stencil format. Records name
   textures by slot: targets kept to be bound again (after a texture clear)
   can name a slot that went from a finalized depth texture to another
   texture, and a colour format as the depth target fails the GPU channel
   (method 0x3fa DepthTargetFormat) with everything after it in the list
   lost. targets_restore leaves such slots out by their generation
   (rt.last_gen); this test is the second line. */
static void rt_views(const RecRenderTargets *r, TargetViews *v)
{
    const uint32_t want = r->ncolor < 8 ? r->ncolor : 8;
    uint32_t n = 0;
    while (n < want && target_view(&r->color[n], &v->colour[n])) {
        v->list[n] = &v->colour[n];
        if (g_o2n_gfx.diagnostics) {
            note_uncached_target(&r->color[n], n);
        }
        n++;
    }
    v->n = n;
    if (n < want && r->color[n].tex) {
        colour_missing_log(&r->color[n], n);
    }
    v->has_depth = target_view(&r->depth, &v->depth);
    if (v->has_depth && !depth_format(copy_format(&r->depth))) {
        not_depth_log(&r->depth);
        v->has_depth = false;
    }
}

/* v: the 32-bit word at gpu, if block mb of size bytes from base on has it. */
static bool word_in_block(DkVariable *v, uint64_t gpu, DkMemBlock mb, uint64_t base, uint64_t size)
{
    if (!mb || gpu < base || gpu - base + sizeof(uint32_t) > size) {
        return false;
    }
    dkVariableInitialize(v, mb, (uint32_t)(gpu - base));
    return true;
}

/* An event's 32-bit word at gpu as a deko3d variable: its block is a whole
   pool's or one of a pool's windows. Service thread only (the window lists). */
static bool event_word(uint64_t gpu, DkVariable *v)
{
    const NvnPoolHost *const end = g_nvn.pools + nvn_pools_top();
    bool found = false;
    for (const NvnPoolHost *p = g_nvn.pools; p < end && !found; p++) {
        if (!p->used) {
            continue;
        }
        found = __atomic_load_n(&p->state, __ATOMIC_ACQUIRE) == 1 &&
                word_in_block(v, gpu, p->mb, p->gpu, p->size);
        for (const NvnRange *w = p->part.list; w && !found; w = w->next) {
            found = word_in_block(v, gpu, w->mb, w->gpu, w->hi - w->lo);
        }
    }
    return found;
}

/* Slices of a 3D texture, count 0: it is not one, or the view names none. */
typedef struct {
    uint32_t first, count;
} Slices;

/* target_view gives a 3D texture's whole volume; these are the slices the
   game's view asked for. Copies add the first to z, rt_bind binds them. */
static Slices view_slices(const RecTarget *t)
{
    const NvnView *const v = &t->view;
    const bool some = (v->set & NVN_VIEW_LAYERS) && t->tex && is_3d(nvn_tex_host(t->tex));
    return some ? (Slices){v->min_layer, v->nlayers ? v->nlayers : 1} : (Slices){0, 0};
}

/* deko3d binds a 3D colour target at slice 0 and leaves the hardware's base
   layer register alone, so that is written behind a bind
   (o2n_dk_extra.cpp). The register keeps its value over the next one: the
   colour targets not in `sliced` that had a slice before get 0 again. */
static void rt_unslice(NvnQueueHost *q, uint32_t sliced)
{
    for (uint32_t left = q->rs.rt.layered & ~sliced; left; left &= left - 1) {
        o2nCmdBufSetColorTargetLayer(q->cb, (uint32_t)__builtin_ctz(left), 0, 0);
    }
    q->rs.rt.layered = (uint8_t)sliced;
}

/* Binds the targets of record r, of which v are the views. */
static void rt_bind(NvnQueueHost *q, const RecRenderTargets *r, const TargetViews *v)
{
    uint32_t sliced = 0;
    dkCmdBufBindRenderTargets(q->cb, v->list, v->n, v->has_depth ? &v->depth : NULL);
    for (uint32_t i = 0; i < v->n; i++) {
        const Slices s = view_slices(&r->color[i]);
        if (s.first) {
            o2nCmdBufSetColorTargetLayer(q->cb, i, s.first, s.count);
            sliced |= 1u << i;
        }
    }
    rt_unslice(q, sliced);
}

/* Binds one of the runtime's own targets, alone. */
static void rt_bind_own(NvnQueueHost *q, const DkImageView *v)
{
    dkCmdBufBindRenderTargets(q->cb, &v, 1, NULL);
    rt_unslice(q, 0);
}

/* The game's render conditions, by gpu_render_condition (o2n/config.h). Those
   that are left out do not reach the GPU and everything is drawn. */
static struct {
    uint32_t mode; /* O2N_RENDER_COND_* */
    bool left_out; /* now, for ALTERNATE (fp_alternate) */
    uint64_t sets; /* conditions set since the last frame pacing summary */
} g_rc;

BOOT_OPTION(o2n_nvn_set_render_cond, uint32_t, g_rc.mode)

static bool rc_counts(void)
{
    return g_rc.mode != O2N_RENDER_COND_OFF && !g_rc.left_out;
}

/* One slice of a rectangle in blocks of bw x bh texels, in texels. */
static DkImageRect slice_texels(const DkImageRect *r, uint32_t bw, uint32_t bh, uint32_t z)
{
    return (DkImageRect){r->x * bw, r->y * bh, z, r->width * bw, r->height * bh, 1};
}

/* The first of a source's n slices from z on that is taken; backwards from the
   last with flip. */
static uint32_t slice_start(uint32_t z, uint32_t n, bool flip)
{
    return flip ? z + n - 1 : z;
}

/* A side of a copy: the rectangle r of view v of a texture, in blocks of
   bw x bh texels (1 x 1 uncompressed). */
typedef struct {
    const RecTarget *t; /* the texture; copy_slices does not need it */
    const DkImageView *v;
    DkImageRect r;
    uint32_t bw, bh;
} CopySide;

/* Copies src's slices one by one through the queue's staging block: image to
   buffer, buffer to image. For 3D textures, where dkCmdBufCopyImage of deko3d
   0.5.0 takes the source from the view's first slice whatever srcRect->z says
   (dk_image.cpp: srcZ = z); its buffer copies do add z, and want texels. bpb
   is a source block's bytes. flip_z takes the source's last slice first, as
   dkCmdBufCopyImage does. False: no staging memory. */
static bool copy_slices(NvnQueueHost *q, const CopySide *src, const CopySide *dst, uint32_t bpb,
                        bool flip_z)
{
    QueueBlock *const stage = &g_rings[queue_index(q)].side[SIDE_SLICES];
    const uint64_t bytes = (uint64_t)src->r.width * src->r.height * bpb;
    if (!bytes || !queue_block(stage, bytes, "a copy from slices of a 3D texture")) {
        return false;
    }
    const DkCopyBuf buf = {.addr = dkMemBlockGetGpuAddr(stage->blocks[0])}; /* strides 0: packed */
    const uint32_t n = src->r.depth ? src->r.depth : 1;
    DkImageRect to = slice_texels(&dst->r, dst->bw, dst->bh, dst->r.z);
    DkImageRect from = slice_texels(&src->r, src->bw, src->bh, slice_start(src->r.z, n, flip_z));
    for (const uint32_t end = to.z + n; to.z != end; to.z++) {
        /* First nobody may still read the block, then the slice is in it. */
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
        dkCmdBufCopyImageToBuffer(q->cb, src->v, &from, &buf, 0);
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
        dkCmdBufCopyBufferToImage(q->cb, &buf, dst->v, &to, 0);
        from.z += flip_z ? -1u : 1u;
    }
    return true;
}

/* The DkImageFormat a side of a copy is taken as, 0 if unknown: that of its
   view too (o2n_nvn_view). */
static uint32_t side_format(const RecTarget *t)
{
    const O2nNvnFormat *const f = o2n_nvn_format(copy_format(t));
    return f ? f->image : 0;
}

/* Bytes of one of its blocks. */
static uint32_t side_block_bytes(const RecTarget *t)
{
    uint32_t bw, bh;
    return o2n_dk_format_block(side_format(t), &bw, &bh);
}

static bool layered_target(uint32_t target)
{
    switch (target) {
    case NVN_TARGET_1D_ARRAY:
    case NVN_TARGET_2D_ARRAY:
    case NVN_TARGET_CUBEMAP:
    case NVN_TARGET_CUBEMAP_ARRAY:
    case NVN_TARGET_2D_MULTISAMPLE_ARRAY:
        return true;
    default:
        return false;
    }
}

/* A copy's source from layer r->z on, in texture h: the view starts there
   instead, which deko3d does heed. False (logged): the texture has not got
   those layers. Any other than a layered texture is left as it is. */
static bool view_layers_moved(DkImageView *v, DkImageRect *r, const NvnTexHost *h)
{
    if (!layered_target(h->target)) {
        return true;
    }
    const uint32_t count = r->depth ? r->depth : 1;
    const uint32_t first = v->layerOffset + r->z, end = first + count;
    if (h->layers && end > h->layers) {
        ONCE("NVN: a copy names layers %u to %u, but the texture has only %u; it is not made",
             first, end - 1, h->layers);
        return false;
    }
    v->layerOffset = (uint16_t)first;
    v->layerCount = (uint16_t)count;
    r->z = 0;
    return true;
}

/* dkCmdBufCopyImage that heeds the source's z, which deko3d ignores (see
   copy_slices). A layered source: its view is moved to that layer, whole
   layers being what deko3d does move by. With a 3D texture on a side (and,
   for a 3D source alone, a slice past the first): copy_slices, as an image to
   image copy does not write a 3D destination's later slices either.
   FlipZ is the one flag dkCmdBufCopyImage has. */
static void copy_image(NvnQueueHost *q, const CopySide *src, const CopySide *dst, uint32_t flags)
{
    const uint32_t flip_z = flags & DkBlitFlag_FlipZ;
    DkImageRect sr = src->r;
    const bool into_3d = is_3d(nvn_tex_host(dst->t->tex));
    const NvnTexHost *h = sr.z || into_3d ? nvn_tex_host(src->t->tex) : NULL;
    if (h && (into_3d || is_3d(h))) {
        ONCE_INFO("NVN: slices of 3D textures are copied one by one through a buffer (first copy: "
                  "%ux%ux%u, slice %u to slice %u)",
                  sr.width, sr.height, sr.depth, sr.z, dst->r.z);
        if (!copy_slices(q, src, dst, side_block_bytes(src->t), flip_z != 0)) {
            ONCE("NVN: skipped for lack of staging memory: a copy with slices of a 3D texture "
                 "(format 0x%x, from slice %u)",
                 h->format, sr.z);
        }
        return;
    }
    DkImageView sv = *src->v;
    if (h && !view_layers_moved(&sv, &sr, h)) {
        return;
    }
    dkCmdBufCopyImage(q->cb, &sv, &sr, dst->v, &dst->r, flip_z);
}

/* A w x h 2D image in a queue block, for the slices of 3D textures. *align
   gets the layout's alignment when that is what a block cannot give, else 0.
   Any earlier use of the block is the caller's to wait for. */
static bool slice_image(QueueBlock *b, uint32_t format, uint32_t flags, uint32_t w, uint32_t h,
                        const char *what, DkImage *img, DkImageView *view, uint32_t *align)
{
    DkImageLayoutMaker maker;
    dkImageLayoutMakerDefaults(&maker, g_nvn.dev);
    maker.format = (DkImageFormat)format;
    maker.flags = flags;
    maker.dimensions[0] = w;
    maker.dimensions[1] = h;
    DkImageLayout layout;
    dkImageLayoutInitialize(&layout, &maker);
    *align = dkImageLayoutGetAlignment(&layout);
    if (*align > DK_MEMBLOCK_ALIGNMENT) {
        return false;
    }
    *align = 0;
    if (!queue_block(b, dkImageLayoutGetSize(&layout), what)) {
        return false;
    }
    dkImageInitialize(img, &layout, b->blocks[0], 0);
    dkImageViewDefaults(view, img);
    return true;
}

/* A side of a blit with a 3D texture on one. The slice that is blitted, in the
   texture; and for a 3D texture the 2D image that is blitted in its place. */
typedef struct {
    CopySide slice, flat;
    bool by_flat;
    uint32_t bpb; /* bytes of a block, for the copies between the two */
    DkImage img;
    DkImageView view; /* flat's */
} BlitSide;

/* s: side of a blit, at its slice z. Its 2D image, if it needs one, is in b.
   False: no memory for that. */
static bool blit_side(BlitSide *s, const CopySide *side, uint32_t z, QueueBlock *b)
{
    const DkImageRect *const r = &side->r;
    s->slice = (CopySide){.v = side->v, .r = slice_texels(r, 1, 1, z), .bw = 1, .bh = 1};
    s->by_flat = is_3d(nvn_tex_host(side->t->tex));
    if (!s->by_flat) {
        return true;
    }
    const uint32_t format = side_format(side->t);
    uint32_t align;
    s->flat = (CopySide){.v = &s->view, .r = {0, 0, 0, r->width, r->height, 1}, .bw = 1, .bh = 1};
    s->bpb = side_block_bytes(side->t);
    return format && slice_image(b, format, DkImageFlags_Usage2DEngine, r->width, r->height,
                                 "a blit with slices of a 3D texture", &s->img, &s->view, &align);
}

static const CopySide *blit_end(const BlitSide *s)
{
    return s->by_flat ? &s->flat : &s->slice;
}

/* Blits one slice to one. False: no staging memory. */
static bool blit_slice(NvnQueueHost *q, const BlitSide *from, const BlitSide *to, uint32_t flags)
{
    dkCmdBufBarrier(q->cb, DkBarrier_Full, 0); /* the slice before used the same images */
    if (from->by_flat) {
        if (!copy_slices(q, &from->slice, &from->flat, from->bpb, false)) {
            return false;
        }
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
    }
    const CopySide *const src = blit_end(from), *const dst = blit_end(to);
    dkCmdBufBlitImage(q->cb, src->v, &src->r, dst->v, &dst->r, flags, 0);
    if (to->by_flat) {
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
        return copy_slices(q, &to->flat, &to->slice, to->bpb, false);
    }
    return true;
}

/* dkCmdBufBlitImage, or for 3D textures a blit for every slice through 2D
   images of the queue's. deko3d steps from slice to slice of a 3D image by
   its layer size, the size of the whole volume (fromImageView: m_layerStride
   = m_layerSize), and so leaves the texture at the second slice or with a
   first one past 0; and nvn.c gives 3D images no 2D engine use at all. A 3D
   source's slice is copied into the one image before the blit, a 3D
   destination's comes out of the other after it (copy_slices). */
static void blit_image(NvnQueueHost *q, const CopySide *src, const CopySide *dst, uint32_t flags)
{
    const DkImageRect *const sr = &src->r, *const dr = &dst->r;
    if (!is_3d(nvn_tex_host(src->t->tex)) && !is_3d(nvn_tex_host(dst->t->tex))) {
        dkCmdBufBlitImage(q->cb, src->v, sr, dst->v, dr, flags, 0);
        return;
    }
    ONCE_INFO("NVN: slices of 3D textures are blitted one by one through 2D images (first blit: "
              "%ux%ux%u at slice %u to %ux%ux%u at slice %u)",
              sr->width, sr->height, sr->depth, sr->z, dr->width, dr->height, dr->depth, dr->z);
    QueueBlock *const own = g_rings[queue_index(q)].side;
    const uint32_t n = dr->depth ? dr->depth : 1;
    const bool flip = flags & DkBlitFlag_FlipZ; /* done here, by the order of the slices */
    BlitSide from, to;
    if (!blit_side(&from, src, slice_start(sr->z, n, flip), &own[SIDE_BLIT_FROM]) ||
        !blit_side(&to, dst, dr->z, &own[SIDE_BLIT_INTO])) {
        ONCE("NVN: slices of a 3D texture are not blitted: the 2D images to do it with got no "
             "memory");
        return;
    }
    for (uint32_t left = n; left; left--) {
        if (!blit_slice(q, &from, &to, flags & ~(uint32_t)DkBlitFlag_FlipZ)) {
            return;
        }
        from.slice.r.z += flip ? -1u : 1u;
        to.slice.r.z++;
    }
    /* Samplers must not see texture cache lines from before. */
    dkCmdBufBarrier(q->cb, DkBarrier_Full, DkInvalidateFlags_Image);
}

/* So many texture clears of a run are told in full. */
#define CLEARS_TOLD 8u

/* A texture clear once it is known to be possible. */
typedef struct {
    const NvnTexHost *tex;
    uint32_t format; /* deko3d's, of the view's format */
    RecTarget to;    /* the record's texture, with the layers the region names */
    DkImageView view;
    DkImageRect box; /* z and depth, the slices: only for a 3D texture */
    uint32_t told;   /* the clear's number in the log if more is told of it, else 0 */
} ClearPlan;

/* Clears box of the image behind v, which becomes the only target. The game's
   targets and scissor 0 are the caller's to put back. */
static void clear_view(NvnQueueHost *q, const DkImageView *v, const DkImageRect *box,
                       uint32_t mask, const uint32_t rgba[4])
{
    const DkScissor inside = {box->x, box->y, box->width, box->height};
    rt_bind_own(q, v);
    dkCmdBufSetScissors(q->cb, 0, &inside, 1);
    dkCmdBufClearColor(q->cb, 0, mask & DkColorMask_RGBA, rgba);
}

/* The queue's 2D image for slice clears, as large as want says. If that is
   what clear_has names, the block is large enough and stays. False (logged):
   there is none. */
static bool clear_image(QueueRing *r, const ClearFill *want, DkImage *img, DkImageView *flat)
{
    uint32_t align = 0;
    const bool made = slice_image(&r->side[SIDE_CLEAR], want->format, DkImageFlags_UsageRender,
                                  want->width, want->height, "ClearTexture of 3D slices", img,
                                  flat, &align);
    if (align) {
        ONCE("NVN: slices of a 3D texture are not cleared: format %u needs an image that begins at "
             "a multiple of %u bytes",
             want->format, align);
    }
    return made;
}

/* Does the game clear slices when it loads a scene, or every frame? A line at
   64 slices and whenever the count passes the next power of two. */
static void clear_slices_count(uint32_t n)
{
    static uint64_t cleared, line_at = 64;
    cleared += n;
    if (cleared < line_at) {
        return;
    }
    while (line_at <= cleared) {
        line_at *= 2;
    }
    O2N_INFO("NVN: 3D textures: %lu slices were cleared in %lu presents", LU(cleared),
             LU(g_pres.seen));
}

/* Clears the plan's slices of a 3D texture. deko3d has no render target of one
   slice here, and an image to image copy does not write the later slices of a
   3D texture: a 2D image of the queue's is cleared instead and goes into every
   slice by copy_slices, as texel uploads do. With only some channels to clear,
   each slice comes into the image first, for the channels that stay. */
static void clear_slices(NvnQueueHost *q, const ClearPlan *p, uint32_t mask,
                         const uint32_t rgba[4])
{
    QueueRing *const r = &g_rings[queue_index(q)];
    const DkImageRect *const box = &p->box;
    const ClearFill want = {
        p->format, box->width, box->height, {rgba[0], rgba[1], rgba[2], rgba[3]}};
    DkImage img;
    DkImageView flat;
    if (!clear_image(r, &want, &img, &flat)) {
        return;
    }
    clear_slices_count(box->depth);
    const bool masked = (mask & DkColorMask_RGBA) != DkColorMask_RGBA;
    /* Volumes are often cleared slice by slice: the colour may still be there. */
    bool filled = !masked && !memcmp(&r->clear_has, &want, sizeof(want));
    if (p->told) {
        O2N_INFO("NVN:   texture clear %u: slices %u+%u, %ux%u at %u,%u, by a 2D image at gpu "
                 "0x%lx%s%s",
                 p->told, box->z, box->depth, box->width, box->height, box->x, box->y,
                 LU(dkMemBlockGetGpuAddr(r->side[SIDE_CLEAR].blocks[0])),
                 masked ? ", with each slice read first (channels masked)" : "",
                 filled ? ", which still has this colour" : "");
    }
    uint32_t bw, bh;
    const uint32_t bytes = o2n_dk_format_block(p->format, &bw, &bh);
    const CopySide image = {
        .v = &flat, .r = {0, 0, 0, want.width, want.height, 1}, .bw = 1, .bh = 1};
    CopySide slice = {.v = &p->view, .r = slice_texels(box, 1, 1, box->z), .bw = 1, .bh = 1};
    r->clear_has.format = 0;
    bool ok = true;
    for (const uint32_t end = box->z + box->depth; ok && slice.r.z < end; slice.r.z++) {
        if (!filled) {
            /* Earlier copies out of the image end before it changes. */
            dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
            if (masked) {
                ok = copy_slices(q, &slice, &image, bytes, false);
                if (!ok) {
                    break;
                }
                dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
            }
            clear_view(q, &flat, &image.r, mask, rgba);
            /* The copy engine reads what was rendered. */
            dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
            filled = !masked; /* the next slice then needs its copy alone */
        }
        ok = copy_slices(q, &image, &slice, bytes, false);
    }
    if (!ok) {
        O2N_ERR("NVN: a ClearTexture of 3D slices is skipped for lack of staging memory");
        return;
    }
    if (filled) {
        r->clear_has = want;
    }
    /* Samplers must not see texture cache lines from before. */
    dkCmdBufBarrier(q->cb, DkBarrier_Full, DkInvalidateFlags_Image);
}

/* How many of the n places from `from` on lie below size. */
static uint32_t span_inside(uint32_t from, uint32_t n, uint32_t size)
{
    const uint32_t left = from < size ? size - from : 0;
    return n < left ? n : left;
}

/* The part of the clear's region that lies in the level the view names of 3D
   texture p->tex. False (logged): there is none, or the format is
   block-compressed. */
static bool clear_box(const RecClearTex *r, ClearPlan *p)
{
    const NvnTexHost *const x = p->tex;
    const NvnView *const v = &r->dst.view;
    const NvnCopyRegion *const at = &r->r;
    uint32_t bw = 1, bh = 1;
    o2n_dk_format_block(p->format, &bw, &bh);
    if (bw != 1 || bh != 1) {
        ONCE("NVN: a 3D texture of format 0x%x is block-compressed, and ClearTexture cannot do "
             "those; nothing is cleared",
             x->format);
        return false;
    }
    /* The game counts levels from its first; the image starts at level cut. */
    const uint32_t asked = (v->set & NVN_VIEW_LEVELS) ? v->base_level : 0;
    const uint32_t cut = asked > x->cut ? asked - x->cut : 0, level = cut < 31 ? cut : 31;
    const uint32_t w = level_side(x->width, level), h = level_side(x->height, level);
    const uint32_t slices = level_side(x->layers, level);
    const uint32_t base = (v->set & NVN_VIEW_LAYERS) ? v->min_layer : 0;
    /* Layers have 16 bits in a view, so slices do too. */
    const uint16_t first = (uint16_t)(base + (uint32_t)at->z);
    const uint16_t depth = at->depth > 0 ? (uint16_t)at->depth : 0;
    p->box = (DkImageRect){.x = (uint32_t)at->x,
                           .y = (uint32_t)at->y,
                           .z = first,
                           .width = span_inside((uint32_t)at->x, (uint32_t)at->width, w),
                           .height = span_inside((uint32_t)at->y, (uint32_t)at->height, h),
                           .depth = span_inside(first, depth ? depth : 1, slices)};
    if (!p->box.width || !p->box.height || !p->box.depth) {
        ONCE("NVN: ClearTexture names slice %u at %d,%d, which the 3D texture (%ux%ux%u at that "
             "level) does not have; nothing is cleared",
             first, at->x, at->y, w, h, slices);
        return false;
    }
    ONCE_INFO("NVN: slices of a 3D texture are cleared for the first time: texture %u (%ux%ux%u, "
              "format 0x%x), slices %u to %u; each gets a copy of a 2D image that was cleared",
              r->dst.tex, x->width, x->height, x->layers, x->format, first,
              first + p->box.depth - 1);
    return true;
}

/* A target of the game's that is bound again: false if its slot has another
   texture since it was bound. The game finalized the one it meant, and has to
   bind others before it can draw again. */
static bool target_still(const RecTarget *t, uint32_t gen, const char *kind)
{
    const NvnTexHost *h = nvn_tex_host(t->tex);
    if (h && h->gen == gen) {
        return true;
    }
    static bool told;
    if (!told) {
        told = true;
        O2N_INFO("NVN: after a texture clear the game's render targets are bound again, except the "
                 "%s target: slot %u went to a new texture since (the bound one was finalized)",
                 kind, t->tex);
    }
    return false;
}

/* The game's targets and scissor 0 again, after a clear of the runtime's. */
static void targets_restore(NvnQueueHost *q)
{
    if (q->rs.rt.set) {
        const uint32_t *const gen = q->rs.rt.last_gen; /* 0 the depth target's, then the colours' */
        RecRenderTargets r = q->rs.rt.last;
        if (r.depth.tex && !target_still(&r.depth, gen[0], "depth")) {
            r.depth.tex = 0;
        }
        for (uint32_t i = 0; i < 8 && i < r.ncolor; i++) {
            if (r.color[i].tex && !target_still(&r.color[i], gen[i + 1], "colour")) {
                r.color[i].tex = 0;
            }
        }
        TargetViews v;
        rt_views(&r, &v);
        rt_bind(q, &r, &v);
    }
    /* Before the game's first: deko3d's, 0 to 0xFFFF (its queue setup makes
       clears follow the scissor as well). */
    static const DkScissor whole = {0, 0, 0xFFFF, 0xFFFF};
    dkCmdBufSetScissors(q->cb, 0, q->rs.view.scissor0_set ? &q->rs.view.scissor0 : &whole, 1);
}

static void clear_texture_note(const NvnQueueHost *q, const RecClearTex *r, uint32_t number)
{
    const NvnTexHost *const x = nvn_tex_host(r->dst.tex);
    const NvnView *const v = &r->dst.view;
    const NvnCopyRegion *const at = &r->r;
    O2N_INFO("NVN: texture clear %u: queue %u, texture %u (target %u), mask 0x%x, region %d,%d,%d "
             "%dx%dx%d, view 0x%x layers %u+%u",
             number, queue_index(q) + 1, r->dst.tex, x ? x->target : 0, r->mask, at->x, at->y,
             at->z, at->width, at->height, at->depth, v->set, v->min_layer, v->nlayers);
}

/* Works out what clear r has to do, without a command; told goes into the
   plan. False (logged): it cannot be done, or there is nothing to clear. */
static bool clear_plan(const RecClearTex *r, uint32_t told, ClearPlan *p)
{
    const NvnCopyRegion *const at = &r->r;
    const NvnTexHost *const x = nvn_tex_host(r->dst.tex);
    if (!x || !x->ok || x->buffer) {
        ONCE("NVN: skipped: a ClearTexture on a texture without an image, or on a texture buffer");
        return false;
    }
    *p = (ClearPlan){.tex = x, .to = r->dst, .told = told};
    NvnView *const v = &p->to.view;
    const uint32_t nvn = copy_format(&r->dst);
    const O2nNvnFormat *const f = o2n_nvn_format(nvn);
    if (!f || depth_format(nvn)) {
        ONCE("NVN: skipped: a ClearTexture on the format 0x%x, which is not a colour format",
             x->format);
        return false;
    }
    p->format = f->image;
    if (at->x < 0 || at->y < 0 || at->z < 0 || at->width <= 0 || at->height <= 0) {
        if (told) {
            O2N_INFO("NVN:   texture clear %u is skipped: its region is empty or negative", told);
        }
        return false;
    }
    /* The region counts its layers from the view's first. */
    if (is_3d(x) || layered_target(x->target)) {
        const uint32_t base = (v->set & NVN_VIEW_LAYERS) ? v->min_layer : 0;
        v->min_layer = (uint16_t)(base + (uint32_t)at->z);
        v->nlayers = (uint16_t)(at->depth > 0 ? at->depth : 1);
        v->set |= NVN_VIEW_LAYERS;
    }
    if (!target_view(&p->to, &p->view)) {
        ONCE("NVN: skipped: a ClearTexture through a view the texture cannot have");
        return false;
    }
    if (is_3d(x)) {
        return clear_box(r, p);
    }
    p->box = (DkImageRect){(uint32_t)at->x, (uint32_t)at->y, 0, (uint32_t)at->width,
                           (uint32_t)at->height, 1};
    return true;
}

/* nvnCommandBufferClearTexture: the region's layers of the texture are bound
   as the only target and cleared inside a scissor; 3D textures by slice. */
static void clear_texture(NvnQueueHost *q, const RecClearTex *r)
{
    static uint32_t clears;
    uint32_t told = 0;
    if (clears < CLEARS_TOLD) {
        clear_texture_note(q, r, ++clears);
        told = clears < CLEARS_TOLD ? clears : 0; /* the last has just that line */
    }
    ClearPlan p;
    if (!clear_plan(r, told, &p)) {
        return;
    }
    wlog_tex(q, W_CLEAR, &p.to, &r->r);
    color_seen_note(q, &p.to);
    fp_clear(q);
    if (is_3d(p.tex)) {
        clear_slices(q, &p, r->mask, r->rgba);
    } else {
        clear_view(q, &p.view, &p.box, r->mask, r->rgba);
    }
    targets_restore(q);
}

/* nvnCommandBufferClearBuffer: size bytes at dst get the value, word by word.
   The first 4 KiB go inline into the list, more would eat its memory; the rest
   is copies of what is there already, twice as much each time, each after a
   barrier for the one before. */
static void buffer_fill(NvnQueueHost *q, uint64_t dst, uint64_t size, uint32_t value)
{
    static uint32_t words[1024]; /* kept, as a game clears with the same value again and again */
    if (!dst || !size || ((dst | size) & 3) || size > UINT32_MAX) {
        ONCE("NVN: ClearBuffer left out: 0x%lx bytes at 0x%lx, too many of them or not a multiple "
             "of 4",
             LU(size), LU(dst));
        return;
    }
    fp_copy(q);
    wlog_buf(q, W_BUF, dst, size);
    if (words[0] != value) {
        for (uint32_t *w = words; w < words + 1024; w++) {
            *w = value;
        }
    }
    uint32_t done = size < sizeof(words) ? (uint32_t)size : sizeof(words);
    dkCmdBufPushData(q->cb, dst, words, done);
    while (done < size) {
        const uint32_t left = (uint32_t)size - done, n = done < left ? done : left;
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
        dkCmdBufCopyBuffer(q->cb, dst, dst + done, n);
        done += n;
    }
}
