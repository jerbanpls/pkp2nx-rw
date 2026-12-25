/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* The destination-alpha capture starts with the record in replay, a blend
   state. */
static void hl_start(const NvnQueueHost *q, uint32_t qi)
{
    g_hl = 2;
    g_hl_rt = g_hl_cur_rt[qi];
    O2N_INFO("NVN cap: here is the first blend that reads destination alpha (record %lu, queue %u, "
             "into colour texture %u): next come the %u records that led to it and what else this "
             "frame records for that target",
             LU(q->records), qi + 1, g_hl_rt, HL_BEFORE);
    if (g_cap_on) {
        return; /* the capture that runs logs them */
    }
    cap_start(g_pres.seen + 1, CAP_ALPHA, CAP_HL_LINES);
    hl_dump(q, q->records > HL_BEFORE ? q->records - HL_BEFORE : 1, q->records - 1);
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
static void hl_follow(uint32_t qi, uint32_t op, const void *pl)
{
    const RecRenderTargets *const targets = pl;
    const RecBuffer *const buffer = pl;
    const RecWords *const strides = pl;
    switch (op) {
    case OP_RENDER_TARGETS:
        g_hl_cur_target[qi] = targets->ncolor ? targets->color[0] : (RecTarget){0};
        g_hl_cur_rt[qi] = g_hl_cur_target[qi].tex;
        break;
    case OP_VBUF:
        if (buffer->slot == 0) {
            g_cap_vb_size = buffer->size;
            g_cap_vb = buffer->addr;
        }
        break;
    case OP_VSTREAM:
        g_cap_vb_stride = strides->n ? strides->words[0] : 0;
        break;
    default:
        break;
    }
}

/* For each record until that capture is over: looks for the blend state. */
static void hl_watch(const NvnQueueHost *q, uint32_t op, const void *pl)
{
    const uint32_t qi = queue_index(q);
    hl_follow(qi, op, pl);
    if (op != OP_BLEND || g_hl || !g_hl_cur_rt[qi]) {
        return;
    }
    const uint32_t use = hl_blend_use(pl);
    /* The pictures only in a window's texture, where the interface is drawn
       last: the targets of 3D passes get alpha alone too, and are not
       meant. */
    if (use && g_o2n_gfx.diagnostics && g_hls.state == HLS_WATCHING &&
        window_tex(g_hl_cur_rt[qi])) {
        hls_arm((NvnQueueHost *)q, qi);
    }
    if (use & HL_READS) {
        hl_start(q, qi);
    }
}

/* Does t name a depth or stencil texture? The view's format counts, where it
   has one. */
static bool target_is_depth(const RecTarget *t)
{
    const NvnTexHost *h = t->tex ? nvn_tex_host(t->tex) : NULL;
    if (!h) {
        return false;
    }
    const uint32_t format = (t->view.set & NVN_VIEW_FORMAT) ? t->view.format : h->format;
    const O2nNvnFormat *f = o2n_nvn_format(format);
    return f && (f->flags & O2N_FMT_DEPTH) != 0;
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
    static uint32_t told;
    static const NvnTexHost k_none;
    const NvnTexHost *const h = nvn_tex_host(t->tex), *const x = h ? h : &k_none;
    if (told++ >= 4) {
        return;
    }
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
    if (v->has_depth && !target_is_depth(&r->depth)) {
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

static bool is_3d(const NvnTexHost *h)
{
    return h && h->target == NVN_TARGET_3D;
}

/* target_view gives a 3D texture's whole volume; this is the first slice the
   game's view asked for, which copies add to z and rt_bind binds. */
static uint32_t view_slice(const RecTarget *t)
{
    if (!(t->view.set & NVN_VIEW_LAYERS) || !t->tex || !is_3d(nvn_tex_host(t->tex))) {
        return 0;
    }
    return t->view.min_layer;
}

void o2nCmdBufSetColorTargetLayer(DkCmdBuf obj, uint32_t id, uint32_t first, uint32_t count);

/* Binds targets; r is their record, NULL for the runtime's own. deko3d binds
   a 3D colour target at slice 0 and leaves the hardware's base layer register
   alone, so the slices of r's 3D targets are written behind it
   (o2n_dk_extra.cpp). The register keeps its value over a bind: targets
   that had a slice before and have none now get 0. */
static void rt_bind(DkCmdBuf cb, NvnReplayState *rs, const RecRenderTargets *r,
                    const DkImageView *const *color, uint32_t n, const DkImageView *depth)
{
    dkCmdBufBindRenderTargets(cb, color, n, depth);
    uint32_t sliced = 0;
    if (r) {
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t first = view_slice(&r->color[i]);
            if (first) {
                const uint32_t count = r->color[i].view.nlayers;
                o2nCmdBufSetColorTargetLayer(cb, i, first, count ? count : 1);
                sliced |= 1u << i;
            }
        }
    }
    for (uint32_t left = rs->rt.layered & ~sliced; left; left &= left - 1) {
        o2nCmdBufSetColorTargetLayer(cb, (uint32_t)__builtin_ctz(left), 0, 0);
    }
    rs->rt.layered = (uint8_t)sliced;
}
void o2nCmdBufSetRenderCondition(DkCmdBuf obj, DkGpuAddr addr, uint32_t mode);

/* gpu_render_condition (o2n/config.h). Off: the game's render conditions do
   not reach the GPU and everything is drawn. */
static uint32_t g_render_cond_mode;
static bool g_render_cond = true;
static uint64_t g_rc_sets; /* conditions set since the last frame pacing summary */

void o2n_nvn_set_render_cond(uint32_t mode)
{
    g_render_cond = mode != O2N_RENDER_COND_OFF;
    g_render_cond_mode = mode;
}

/* One slice of a rectangle in blocks of bw x bh texels, in texels. */
static DkImageRect slice_texels(const DkImageRect *r, uint32_t bw, uint32_t bh, uint32_t z)
{
    return (DkImageRect){r->x * bw, r->y * bh, z, r->width * bw, r->height * bh, 1};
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
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t z = src->r.z + (flip_z ? n - 1 - i : i);
        const DkImageRect from = slice_texels(&src->r, src->bw, src->bh, z);
        const DkImageRect to = slice_texels(&dst->r, dst->bw, dst->bh, dst->r.z + i);
        /* First nobody may still read the block, then the slice is in it. */
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
        dkCmdBufCopyImageToBuffer(q->cb, src->v, &from, &buf, 0);
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
        dkCmdBufCopyBufferToImage(q->cb, &buf, dst->v, &to, 0);
    }
    return true;
}

/* The DkImageFormat t's copy view v works with, 0 if unknown. */
static uint32_t view_dk_format(const RecTarget *t, const DkImageView *v)
{
    if (v->format) {
        return (uint32_t)v->format;
    }
    const O2nNvnFormat *f = o2n_nvn_format(copy_format(t));
    return f ? f->image : 0;
}

/* Bytes of one of its blocks. */
static uint32_t view_block_bytes(const RecTarget *t, const DkImageView *v)
{
    uint32_t bw, bh;
    return o2n_dk_format_block(view_dk_format(t, v), &bw, &bh);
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
        if (!copy_slices(q, src, dst, view_block_bytes(src->t, src->v), flip_z != 0)) {
            ONCE("NVN: skipped for lack of staging memory: a copy with slices of a 3D texture "
                 "(format 0x%x, from slice %u)",
                 h->format, sr.z);
        }
        return;
    }
    DkImageView sv = *src->v;
    if (h && layered_target(h->target)) {
        const uint32_t count = sr.depth ? sr.depth : 1;
        const uint32_t first = (uint32_t)sv.layerOffset + sr.z;
        if (h->layers && first + count > h->layers) {
            ONCE("NVN: a copy names layers %u to %u, but the texture has only %u; it is not made",
                 first,
                 first + count - 1, h->layers);
            return;
        }
        sv.layerOffset = (uint16_t)first;
        sv.layerCount = (uint16_t)count;
        sr.z = 0;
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

/* slice_image for blits, of the format t's view has. */
static bool blit_slice_image(QueueBlock *b, const RecTarget *t, const DkImageView *v,
                             const DkImageRect *r, DkImage *img, DkImageView *view)
{
    const uint32_t format = view_dk_format(t, v);
    uint32_t align;
    return format && slice_image(b, format, DkImageFlags_Usage2DEngine, r->width, r->height,
                                 "a blit with slices of a 3D texture", img, view, &align);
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
    const DkCmdBuf cb = q->cb;
    const DkImageRect *const sr = &src->r, *const dr = &dst->r;
    const bool from_3d = is_3d(nvn_tex_host(src->t->tex));
    const bool into_3d = is_3d(nvn_tex_host(dst->t->tex));
    if (!from_3d && !into_3d) {
        dkCmdBufBlitImage(cb, src->v, sr, dst->v, dr, flags, 0);
        return;
    }
    ONCE_INFO("NVN: slices of 3D textures are blitted one by one through 2D images (first blit: "
              "%ux%ux%u at slice %u to %ux%ux%u at slice %u)",
              sr->width, sr->height, sr->depth, sr->z, dr->width, dr->height, dr->depth, dr->z);
    QueueBlock *const side = g_rings[queue_index(q)].side;
    DkImage simg, dimg;
    DkImageView sflat, dflat;
    if ((from_3d && !blit_slice_image(&side[SIDE_BLIT_FROM], src->t, src->v, sr, &simg, &sflat)) ||
        (into_3d && !blit_slice_image(&side[SIDE_BLIT_INTO], dst->t, dst->v, dr, &dimg, &dflat))) {
        ONCE("NVN: slices of a 3D texture are not blitted: the 2D images to do it with got no "
             "memory");
        return;
    }
    const uint32_t sbytes = view_block_bytes(src->t, src->v);
    const uint32_t dbytes = view_block_bytes(dst->t, dst->v);
    const CopySide s2d = {.v = &sflat, .r = {0, 0, 0, sr->width, sr->height, 1}, .bw = 1, .bh = 1};
    const CopySide d2d = {.v = &dflat, .r = {0, 0, 0, dr->width, dr->height, 1}, .bw = 1, .bh = 1};
    const uint32_t n = dr->depth ? dr->depth : 1;
    for (uint32_t i = 0; i < n; i++) {
        /* This slice of each side, in the texture itself. */
        const uint32_t z = sr->z + ((flags & DkBlitFlag_FlipZ) ? n - 1 - i : i);
        const CopySide s1 = {.v = src->v, .r = slice_texels(sr, 1, 1, z), .bw = 1, .bh = 1};
        const CopySide d1 = {
            .v = dst->v, .r = slice_texels(dr, 1, 1, dr->z + i), .bw = 1, .bh = 1};
        dkCmdBufBarrier(cb, DkBarrier_Full, 0);
        if (from_3d) {
            if (!copy_slices(q, &s1, &s2d, sbytes, false)) {
                return;
            }
            dkCmdBufBarrier(cb, DkBarrier_Full, 0);
        }
        const CopySide *const from = from_3d ? &s2d : &s1, *const to = into_3d ? &d2d : &d1;
        dkCmdBufBlitImage(cb, from->v, &from->r, to->v, &to->r,
                          flags & ~(uint32_t)DkBlitFlag_FlipZ, 0);
        if (into_3d) {
            dkCmdBufBarrier(cb, DkBarrier_Full, 0);
            if (!copy_slices(q, &d2d, &d1, dbytes, false)) {
                return;
            }
        }
    }
    dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Image);
}

/* The first few texture clears are logged as the replay gets to them. */
static uint32_t g_ct_told;
#define CT_TOLD 8

/* A texture clear once it is known to be possible. */
typedef struct {
    const NvnTexHost *tex;
    uint32_t format; /* deko3d's, of the view's format */
    RecTarget to;    /* the record's texture, with the layers the region names */
    DkImageView view;
    DkImageRect box; /* z and depth, the slices: only for a 3D texture */
} ClearPlan;

/* Clears box of the image behind v, which becomes the only target. The game's
   targets and scissor 0 are the caller's to put back. */
static void clear_view(NvnQueueHost *q, const DkImageView *v, const DkImageRect *box,
                       uint32_t mask, const uint32_t rgba[4])
{
    const DkScissor inside = {box->x, box->y, box->width, box->height};
    rt_bind(q->cb, &q->rs, NULL, &v, 1, NULL);
    dkCmdBufSetScissors(q->cb, 0, &inside, 1);
    dkCmdBufClearColor(q->cb, 0, mask & DkColorMask_RGBA, rgba);
}

/* The queue's 2D image for slice clears, as large as want says. If that is
   what clear_has says, the block is large enough and stays. False (logged):
   there is none. */
static bool clear_image(QueueRing *r, const ClearFill *want, DkImage *img, DkImageView *flat)
{
    uint32_t align = 0;
    const bool made =
        slice_image(&r->side[SIDE_CLEAR], want->format, DkImageFlags_UsageRender, want->width,
                    want->height, "ClearTexture of 3D slices", img, flat, &align);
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
    static uint32_t cleared;
    const uint32_t before = cleared;
    cleared += n;
    if (cleared >= 64 && (cleared ^ before) > (cleared & before)) {
        O2N_INFO("NVN: 3D textures: %u slices were cleared in %lu presents", cleared,
                 LU(g_pres.seen));
    }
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
    bool filled = !masked && want.format &&
                  !memcmp(&r->clear_has, &want, sizeof(want));
    if (g_ct_told < CT_TOLD) {
        O2N_INFO("NVN:   texture clear %u: slices %u+%u, %ux%u at %u,%u, by a 2D image at gpu "
                 "0x%lx%s%s",
                 g_ct_told, box->z, box->depth, box->width, box->height, box->x, box->y,
                 LU(dkMemBlockGetGpuAddr(r->side[SIDE_CLEAR].blocks[0])),
                 masked ? ", with each slice read first (channels masked)" : "",
                 filled ? ", which still has this colour" : "");
    }
    uint32_t bw, bh;
    const uint32_t bytes = o2n_dk_format_block(p->format, &bw, &bh);
    const CopySide image = {
        .v = &flat, .r = {0, 0, 0, want.width, want.height, 1}, .bw = 1, .bh = 1};
    CopySide slice = {.v = &p->view, .r = slice_texels(box, 1, 1, box->z), .bw = 1, .bh = 1};
    r->clear_has.format = 0; /* until it is known */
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
    NvnReplayState *rs = &q->rs;
    if (rs->rt.set) {
        RecRenderTargets r = rs->rt.last;
        if (r.depth.tex && !target_still(&r.depth, rs->rt.last_gen[0], "depth")) {
            r.depth.tex = 0;
        }
        for (uint32_t i = 0; i < 8 && i < r.ncolor; i++) {
            if (r.color[i].tex && !target_still(&r.color[i], rs->rt.last_gen[i + 1], "colour")) {
                r.color[i].tex = 0;
            }
        }
        TargetViews v;
        rt_views(&r, &v);
        rt_bind(q->cb, rs, &r, v.list, v.n, v.has_depth ? &v.depth : NULL);
    }
    /* Before the game's first: deko3d's, 0 to 0xFFFF (its queue setup makes
       clears follow the scissor as well). */
    static const DkScissor whole = {0, 0, 0xFFFF, 0xFFFF};
    dkCmdBufSetScissors(q->cb, 0, rs->view.scissor0_set ? &rs->view.scissor0 : &whole, 1);
}

static void clear_texture_note(const NvnQueueHost *q, const RecClearTex *r)
{
    if (g_ct_told >= CT_TOLD) {
        return;
    }
    const NvnTexHost *const x = nvn_tex_host(r->dst.tex);
    const NvnView *const v = &r->dst.view;
    const NvnCopyRegion *const at = &r->r;
    g_ct_told++;
    O2N_INFO("NVN: texture clear %u: queue %u, texture %u (target %u), mask 0x%x, region %d,%d,%d "
             "%dx%dx%d, view 0x%x layers %u+%u",
             g_ct_told, queue_index(q) + 1, r->dst.tex, x ? x->target : 0, r->mask, at->x, at->y,
             at->z, at->width, at->height, at->depth, v->set, v->min_layer, v->nlayers);
}

/* Works out what clear r has to do, without a command. False (logged): it
   cannot be done, or there is nothing to clear. */
static bool clear_plan(const RecClearTex *r, ClearPlan *p)
{
    const NvnCopyRegion *const at = &r->r;
    const NvnTexHost *const x = nvn_tex_host(r->dst.tex);
    if (!x || !x->ok || x->buffer) {
        ONCE("NVN: skipped: a ClearTexture on a texture without an image, or on a texture buffer");
        return false;
    }
    *p = (ClearPlan){.tex = x, .to = r->dst};
    NvnView *const v = &p->to.view;
    const O2nNvnFormat *const f =
        o2n_nvn_format((v->set & NVN_VIEW_FORMAT) ? v->format : x->format);
    if (!f || (f->flags & O2N_FMT_DEPTH)) {
        ONCE("NVN: skipped: a ClearTexture on the format 0x%x, which is not a colour format",
             x->format);
        return false;
    }
    p->format = f->image;
    if (at->x < 0 || at->y < 0 || at->z < 0 || at->width <= 0 || at->height <= 0) {
        if (g_ct_told < CT_TOLD) {
            O2N_INFO("NVN:   texture clear %u is skipped: its region is empty or negative",
                     g_ct_told);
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
    clear_texture_note(q, r);
    ClearPlan p;
    if (!clear_plan(r, &p)) {
        return;
    }
    wlog_tex(q, W_CLEAR, p.to.tex, &p.to.view, &r->r);
    color_seen_note(q, p.to.tex, &p.to.view);
    fp_note(q, false);
    if (is_3d(p.tex)) {
        clear_slices(q, &p, r->mask, r->rgba);
    } else {
        clear_view(q, &p.view, &p.box, r->mask, r->rgba);
    }
    targets_restore(q);
}

/* nvnCommandBufferClearBuffer. The value goes inline into the list for the
   first 4 KiB; the rest is copies of what is there already, twice as much
   each time, each after a barrier for the one before. */
static void clear_buffer(NvnQueueHost *q, const RecClearBuf *r)
{
    const uint64_t dst = r->dst, size = r->size;
    if (!dst || !size || ((dst | size) & 3) || size > UINT32_MAX) {
        ONCE("NVN: ClearBuffer left out: 0x%lx bytes at 0x%lx, too many of them or not a multiple "
             "of 4",
             (unsigned long)size, (unsigned long)dst);
        return;
    }
    fp_note(q, true);
    wlog_buf(q, W_BUF, dst, size);
    static uint32_t fill[1024];
    uint64_t done = size < sizeof(fill) ? size : sizeof(fill);
    for (uint32_t i = 0; i < done / 4; i++) {
        fill[i] = r->value;
    }
    dkCmdBufPushData(q->cb, dst, fill, (uint32_t)done);
    for (uint64_t n; done < size; done += n) {
        n = done < size - done ? done : size - done;
        dkCmdBufBarrier(q->cb, DkBarrier_Full, 0);
        dkCmdBufCopyBuffer(q->cb, dst, dst + done, (uint32_t)n);
    }
}
