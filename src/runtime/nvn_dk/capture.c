/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- frame capture (diagnostic) ------------------------------------------------------
 *
 * Logs the records replayed between two game presents, a line or more each:
 * what the game draws in a frame. Service thread, as replay and present are.
 * The kinds of capture, and when they start: */
static const uint64_t k_cap_at[] = {60, 1800}; /* all records after these presents, */
#define CAP_MAX_LINES 600u                     /* up to this many lines */
/* The compute work (cap_compute_op) of CAP_IMAGE_FRAMES frames once the game
   has registered its first image. */
#define CAP_IMAGE_FRAMES 3u
#define CAP_IMAGE_LINES 1500u
/* The periodic diagnostic frames (diag_index), without the passes that have
   no colour target or 4 and more: shadow maps, depth prepass and G-buffer
   are thousands of draws, lighting and post-processing are the rest. */
#define CAP_3D_LINES 4000u /* the log ring has 8192 lines */
/* The destination-alpha capture. Menus are often drawn with masks in the
   target's alpha: first a quad sets it to zero, then a shape fills it in, and
   the colour that follows is blended by it. With the diagnostics setting on,
   the first blend state that uses such a factor is logged, once a run, along
   with the HL_BEFORE records that led to it (the flight recorder has them)
   and everything else the frame does to that target; draws that are small
   come with samplers and vertices. It has to be this frame, because a menu
   may only be redrawn when something in it changes. The snapshots that go
   with it make the game stand still for seconds. */
#define CAP_HL_LINES 900u
#define HL_BEFORE 96u

static bool g_cap_on;
/* What it logs: all records, compute work, the periodic frames' passes, or
   what is drawn into the destination-alpha capture's target. */
enum { CAP_ALL, CAP_COMPUTE, CAP_SCENE, CAP_ALPHA };
static uint32_t g_cap_kind;
static bool g_cap_skip; /* this pass is left out */
static uint32_t g_cap_lines, g_cap_records, g_cap_max = CAP_MAX_LINES;
static uint64_t g_cap_frame;
static bool g_cap_image_done;
static uint32_t g_cap_image_left;

/* The destination-alpha capture: 0 waits for its blend state, 2 runs until
   the next present, 3 done; its target. While it is not done, the target
   each queue has bound and the last vertex buffer 0. */
static uint32_t g_hl;
static RecTarget g_hl_cur_target[NVN_MAX_QUEUES];
static uint32_t g_hl_cur_rt[NVN_MAX_QUEUES], g_hl_rt; /* texture slots */
static uint64_t g_cap_vb, g_cap_vb_size;
static uint32_t g_cap_vb_stride;

/* From the flight recorder, further down. */
static void fr_dump_writes(uint32_t qi, uint64_t hi, const char *why);
static void fr_dump(uint32_t qi, uint64_t lo, uint64_t hi, const char *why);

/* What the captures and reports call an op. */
static const char *const k_op_name[OP_COUNT] = {
    /* targets and clears */
    [OP_RENDER_TARGETS] = "render targets",
    [OP_CLEAR_COLOR] = "clear colour",
    [OP_CLEAR_DS] = "clear depth/stencil",
    [OP_CLEAR_TEX] = "clear texture",
    [OP_CLEAR_BUF] = "clear buffer",
    [OP_RESOLVE] = "multisample resolve",
    /* bindings */
    [OP_PROGRAM] = "program",
    [OP_UBO] = "uniform buffer",
    [OP_UPDATE_UBO] = "uniform buffer update",
    [OP_PUSH_CONST] = "push constants",
    [OP_SSBO] = "storage buffer",
    [OP_TEXTURE] = "texture",
    [OP_IMAGE] = "image",
    [OP_SEP_TEXTURE] = "separate texture",
    [OP_SEP_SAMPLER] = "separate sampler",
    [OP_TEX_POOL] = "texture pool",
    [OP_SAMP_POOL] = "sampler pool",
    [OP_VBUF] = "vertex buffer",
    [OP_DEFER] = "deferred bind",
    /* state */
    [OP_VATTRIB] = "vertex attributes",
    [OP_VSTREAM] = "vertex streams",
    [OP_VIEWPORTS] = "viewports",
    [OP_DEPTH_RANGES] = "depth ranges",
    [OP_SCISSORS] = "scissors",
    [OP_BLEND] = "blend",
    [OP_COLOR] = "colour state",
    [OP_CHMASK] = "channel mask",
    [OP_DEPTH_STENCIL] = "depth/stencil state",
    [OP_DEPTH_BOUNDS] = "depth bounds",
    [OP_STENCIL] = "stencil",
    [OP_POLYGON] = "polygon state",
    [OP_POLY_OFFSET] = "polygon offset",
    [OP_RAST_DISCARD] = "rasterizer discard",
    [OP_MULTISAMPLE] = "multisample",
    [OP_PRIM_RESTART] = "primitive restart",
    [OP_PATCH_SIZE] = "patch size",
    [OP_STATE] = "state",
    /* work */
    [OP_DRAW] = "DRAW",
    [OP_DRAW_IDX] = "DRAW indexed",
    [OP_DRAW_INDIRECT] = "DRAW indirect",
    [OP_DRAW_IDX_INDIRECT] = "DRAW indexed indirect",
    [OP_MULTI_DRAW_COUNT] = "DRAW indirect count",
    [OP_DISPATCH] = "DISPATCH",
    [OP_DISPATCH_INDIRECT] = "DISPATCH indirect",
    [OP_COPY_BUF] = "copy buffer",
    [OP_COPY_B2T] = "copy buffer to texture",
    [OP_COPY_T2T] = "copy texture",
    [OP_COPY_T2B] = "copy texture to buffer",
    /* order and reports */
    [OP_BARRIER] = "barrier",
    [OP_FENCE] = "fence",
    [OP_WAIT] = "wait",
    [OP_EVENT] = "event",
    [OP_COUNTER] = "counter",
    [OP_REPORT_VALUE] = "report value",
    [OP_UNSUPPORTED] = "unsupported",
};

static const char *op_name(uint32_t op)
{
    return op < OP_COUNT && k_op_name[op] ? k_op_name[op] : "?";
}

/* Where the CPU reads the size bytes at a GPU address; NULL if they are in no
   pool's block. Service thread (gpu_cpu_span). */
static const uint8_t *cap_cpu(uint64_t gpu, uint64_t size)
{
    GpuCpuSpan s;
    if (!gpu_cpu_span(gpu, size, &s)) {
        return NULL;
    }
    return s.cpu + (gpu - s.lo);
}

/* The GPU address of a texture's image, 0 if it has none. Not t->gpu, the
   address of its storage: most block-linear textures are in image mappings
   of the runtime's own. */
static uint64_t tex_img_gpu(const NvnTexHost *t)
{
    if (!t || t->buffer || !t->bytes || (t->used && !t->ok)) {
        return 0; /* neither used nor ok: finalized, and the image is still there */
    }
    const DkGpuAddr gpu = dkImageGetGpuAddr(&t->img);
    return gpu != DK_GPU_ADDR_INVALID ? gpu : 0;
}

/* The texture a handle's id was last registered with, NULL if none. */
static const NvnRegEntry *handle_reg(uint32_t op, uint64_t handle)
{
    const uint32_t id = (uint32_t)handle & 0xFFFFFu;
    return op == OP_IMAGE ? nvn_reg_find_image(id) : nvn_reg_find(false, id);
}

/* Text put together from pieces; what does not fit is cut off. */
typedef struct {
    char *s;
    size_t size, len;
} CapText;

static void cap_text_add(CapText *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void cap_text_add(CapText *t, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    const int n = o2n_vsnprintf(t->s + t->len, t->size - t->len, fmt, ap);
    va_end(ap);
    t->len += n > 0 ? (size_t)n : 0;
    t->len = t->len < t->size ? t->len : t->size - 1;
}

/* n words in hex, as many as fit whole. */
static void cap_text_words(CapText *t, const uint32_t *w, uint32_t n)
{
    for (uint32_t i = 0; i < n && t->len + 10 < t->size; i++) {
        cap_text_add(t, "%s%x", i ? " " : "", w[i]);
    }
}

/* The level and the layer of its image that a view begins at. */
static uint32_t view_level(const NvnView *v)
{
    return (v->set & NVN_VIEW_LEVELS) ? v->base_level : 0;
}

static uint32_t view_layer(const NvnView *v)
{
    return (v->set & NVN_VIEW_LAYERS) ? v->min_layer : 0;
}

/* One end of a copy, or a clear: slot, size, format (and the view's), image
   address and size, level and layer, region. */
static void text_side(CapText *t, const RecTarget *side, const NvnCopyRegion *r)
{
    static const NvnTexHost none;
    const NvnTexHost *h = nvn_tex_host(side->tex);
    h = h ? h : &none;
    cap_text_add(t, "%u %ux%u f%x", side->tex, h->width, h->height, h->format);
    if (side->view.set & NVN_VIEW_FORMAT) {
        cap_text_add(t, " as %x", side->view.format);
    }
    cap_text_add(t, " @0x%lx+%lx L%u/%u [%d,%d,%d %dx%dx%d]", LU(tex_img_gpu(h)), LU(h->ibytes),
             view_level(&side->view), view_layer(&side->view), r->x, r->y, r->z, r->width,
             r->height, r->depth);
}

/* A record to tell about: its op, and the size bytes at pl that there are of
   its payload. */
typedef struct {
    const void *pl;
    uint32_t op, size;
} CapRec;

/* The bound targets, with where their images are: a GPU fault names an
   address. */
static void text_targets(CapText *t, const CapRec *rec)
{
    static const NvnTexHost none;
    const RecRenderTargets *r = rec->pl;
    cap_text_add(t, "%u colour:", r->ncolor);
    for (uint32_t i = 0; i < r->ncolor && i < 8 && t->len + 72 < t->size; i++) {
        const RecTarget *c = &r->color[i];
        if (!c->tex) {
            cap_text_add(t, " -");
            continue;
        }
        const NvnTexHost *h = nvn_tex_host(c->tex);
        h = h ? h : &none;
        cap_text_add(t, " tex %u (%ux%u fmt 0x%x", c->tex, h->width, h->height, h->format);
        if (c->view.set & NVN_VIEW_FORMAT) {
            cap_text_add(t, " as 0x%x", c->view.format);
        }
        cap_text_add(t, " at 0x%lx+0x%lx L%u/%u)", LU(tex_img_gpu(h)), LU(h->ibytes),
                 view_level(&c->view), view_layer(&c->view));
    }
    const NvnTexHost *d = nvn_tex_host(r->depth.tex);
    d = d ? d : &none;
    cap_text_add(t, "; depth tex %u (fmt 0x%x at 0x%lx+0x%lx L%u/%u)", r->depth.tex, d->format,
             LU(tex_img_gpu(d)), LU(d->ibytes), view_level(&r->depth.view),
             view_layer(&r->depth.view));
}

static void text_program(CapText *t, const CapRec *rec)
{
    const RecProgram *r = rec->pl;
    const NvnProgHost *p = nvn_prog_host(r->prog);
    cap_text_add(t, "slot %u stages 0x%x state %u:", r->prog, r->stages, p ? p->state : 0);
    for (uint32_t s = 0; p && s < NVN_STAGES && t->len + 24 < t->size; s++) {
        if (p->keyed[s]) {
            cap_text_add(t, " s%u %016lx%s", s, LU(p->key[s]), p->sh[s] ? "" : " (none)");
        }
    }
}

static void text_buffer(CapText *t, const CapRec *rec)
{
    const RecBuffer *r = rec->pl;
    cap_text_add(t, "stage %u slot %u addr 0x%lx size 0x%lx", r->stage, r->slot, LU(r->addr),
             LU(r->size));
    if (rec->op != OP_UBO || r->size < 32) {
        return;
    }
    const uint32_t *w = (const uint32_t *)cap_cpu(r->addr, 32);
    if (w) {
        cap_text_add(t, "; words ");
        cap_text_words(t, w, 8);
    } else {
        cap_text_add(t, "; not in any pool block");
    }
}

static void text_handle(CapText *t, const CapRec *rec)
{
    const RecHandle *r = rec->pl;
    cap_text_add(t, "stage %u slot %u handle 0x%lx", r->stage, r->slot, LU(r->handle));
    if (rec->op == OP_SEP_SAMPLER) {
        cap_text_add(t, " (sampler %u)", (uint32_t)(r->handle >> 20) & 0xFFFu);
        return;
    }
    const NvnRegEntry *e = handle_reg(rec->op, r->handle);
    const NvnTexHost *h = e ? nvn_tex_host(e->slot) : NULL;
    if (h && t->len + 90 < t->size) {
        cap_text_add(t,
                 " -> tex %u (%ux%u fmt 0x%x at 0x%lx, view set 0x%x fmt 0x%x level %u "
                 "layer %u)",
                 e->slot, h->width, h->height, h->format, LU(h->gpu), e->view.set, e->view.format,
                 e->view.base_level, e->view.min_layer);
    }
}

static void text_clear(CapText *t, const CapRec *rec)
{
    if (rec->op == OP_CLEAR_TEX) {
        const RecClearTex *c = rec->pl;
        text_side(t, &c->dst, &c->r);
        cap_text_add(t, " mask 0x%x", c->mask);
    } else if (rec->op == OP_CLEAR_DS) {
        const RecClearDs *c = rec->pl;
        cap_text_add(t, "depth %d/1000 mask %u, stencil %u mask 0x%x", (int)(c->depth * 1000.0f),
                     c->depth_mask, c->stencil, c->stencil_mask);
    } else {
        const RecClearColor *c = rec->pl;
        cap_text_add(t, "target %u mask 0x%x rgba bits ", c->index, c->mask);
        cap_text_add(t, "%08x %08x %08x %08x", c->rgba[0], c->rgba[1], c->rgba[2], c->rgba[3]);
    }
}

/* A copy or a resolve, "from -> to". A buffer has only its address. */
static void text_copy(CapText *t, const CapRec *rec)
{
    static const NvnCopyRegion whole;
    static const char to[] = " -> ";
    if (rec->op == OP_COPY_B2T) {
        const RecCopyB2T *c = rec->pl;
        cap_text_add(t, "0x%lx%s", LU(c->src), to);
        text_side(t, &c->dst, &c->r);
    } else if (rec->op == OP_COPY_T2B) {
        const RecCopyT2B *c = rec->pl;
        text_side(t, &c->src, &c->r);
        cap_text_add(t, "%s0x%lx", to, LU(c->dst));
    } else if (rec->op == OP_RESOLVE) {
        const RecResolve *c = rec->pl;
        text_side(t, &c->src, &whole);
        cap_text_add(t, "%s", to);
        text_side(t, &c->dst, &whole);
    } else {
        const RecCopyT2T *c = rec->pl;
        text_side(t, &c->src, &c->sr);
        cap_text_add(t, "%s", to);
        text_side(t, &c->dst, &c->dr);
        cap_text_add(t, " fl %x m%u", c->flags, c->mark);
    }
}

/* Viewports (4 floats each), depth ranges (2) and scissors (4 integers): the
   first of them, in whole numbers. */
static void text_rects(CapText *t, const CapRec *rec)
{
    int v[4] = {0};
    const RecFloats *f = rec->pl;
    const RecInts *n = rec->pl;
    _Static_assert(offsetof(RecFloats, v) == offsetof(RecInts, v) &&
                       offsetof(RecFloats, n) == offsetof(RecInts, n) &&
                       offsetof(RecFloats, first) == offsetof(RecInts, first),
                   "the same head");
    if (!f->n) {
        return;
    }
    for (uint32_t i = 0; i < (rec->op == OP_DEPTH_RANGES ? 2u : 4u); i++) {
        v[i] = rec->op == OP_SCISSORS ? (int)n->v[i] : (int)f->v[i];
    }
    cap_text_add(t, "first %u, %u; [0] %d %d %d %d", f->first, f->n, v[0], v[1], v[2], v[3]);
}

static void text_pool(CapText *t, const CapRec *rec)
{
    const RecPool *pool = rec->pl;
    cap_text_add(t, "addr 0x%lx, %u entries", LU(pool->addr), pool->n);
}

static void text_draw(CapText *t, const CapRec *rec)
{
    if (rec->op == OP_DRAW) {
        const RecDraw *d = rec->pl;
        cap_text_add(t, "prim %u first %u count %u", d->prim, d->first, d->count);
        cap_text_add(t, " instances %u", d->instances);
    } else {
        const RecDrawIdx *d = rec->pl;
        cap_text_add(t, "prim %u type %u count %u", d->prim, d->type, d->count);
        cap_text_add(t, " instances %u base vertex %d ib 0x%lx", d->instances, d->base_vertex,
                     LU(d->ib));
    }
}

/* Who tells about which record, and for those with much payload how much of
   it that takes: the flight recorder may have less. All others, and those cut
   short, are told as words. */
static const struct {
    void (*say)(CapText *t, const CapRec *rec);
    uint32_t whole;
} k_record_text[OP_COUNT] = {
    [OP_RENDER_TARGETS] = {text_targets, 0},
    [OP_CLEAR_COLOR] = {text_clear, 0},
    [OP_CLEAR_DS] = {text_clear, 0},
    [OP_CLEAR_TEX] = {text_clear, sizeof(RecClearTex)},
    [OP_COPY_T2T] = {text_copy, sizeof(RecCopyT2T)},
    [OP_COPY_B2T] = {text_copy, sizeof(RecCopyB2T)},
    [OP_COPY_T2B] = {text_copy, sizeof(RecCopyT2B)},
    [OP_RESOLVE] = {text_copy, sizeof(RecResolve)},
    [OP_VIEWPORTS] = {text_rects, 0},
    [OP_DEPTH_RANGES] = {text_rects, 0},
    [OP_SCISSORS] = {text_rects, 0},
    [OP_PROGRAM] = {text_program, 0},
    [OP_UBO] = {text_buffer, 0},
    [OP_SSBO] = {text_buffer, 0},
    [OP_VBUF] = {text_buffer, 0},
    [OP_TEXTURE] = {text_handle, 0},
    [OP_IMAGE] = {text_handle, 0},
    [OP_SEP_TEXTURE] = {text_handle, 0},
    [OP_SEP_SAMPLER] = {text_handle, 0},
    [OP_TEX_POOL] = {text_pool, 0},
    [OP_SAMP_POOL] = {text_pool, 0},
    [OP_DRAW] = {text_draw, 0},
    [OP_DRAW_IDX] = {text_draw, 0},
};

/* The main values of a record, as text in the dsz bytes at d. */
static void cap_format(char *d, size_t dsz, uint32_t op, const void *pl, uint32_t size)
{
    CapText t = {d, dsz, 0};
    const CapRec rec = {pl, op, size};
    d[0] = 0;
    if (op < OP_COUNT && k_record_text[op].say && size >= k_record_text[op].whole) {
        k_record_text[op].say(&t, &rec);
    } else {
        cap_text_words(&t, pl, size / 4 < 8 ? size / 4 : 8);
    }
}

/* A record's bytes per index. */
static uint32_t index_size(uint32_t type)
{
    return type == 0 ? 1 : type == 1 ? 2 : 4;
}

static uint32_t index_at(const uint8_t *ib, uint32_t size, uint32_t i)
{
    switch (size) {
    case 1:
        return ib[i];
    case 2:
        return ((const uint16_t *)ib)[i];
    default:
        return ((const uint32_t *)ib)[i];
    }
}

/* Lines about record idx of q, all counted. */
typedef struct {
    uint32_t queue;
    uint64_t idx;
} CapAt;

static void cap_line(const CapAt *at, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void cap_line(const CapAt *at, const char *fmt, ...)
{
    char s[O2N_LOG_LINE_MAX];
    va_list ap;
    va_start(ap, fmt);
    o2n_vsnprintf(s, sizeof(s), fmt, ap);
    va_end(ap);
    g_cap_lines++;
    O2N_INFO("NVN cap q%u #%lu %s", at->queue, LU(at->idx), s);
}

static bool cap_room(void)
{
    return g_cap_lines < g_cap_max;
}

/* A line with n words from w. */
static void cap_words(const CapAt *at, const char *what, const uint32_t *w, uint32_t n)
{
    char s[200];
    CapText t = {s, sizeof(s), 0};
    s[0] = 0;
    cap_text_words(&t, w, n);
    cap_line(at, "%s: %s", what, s);
}

/* The bytes at w of a texture, a line for each 64 of them, counted in units
   of `unit` bytes. */
static void cap_rows(const CapAt *at, uint32_t slot, const char *name, uint32_t unit,
                     const uint32_t *w, uint32_t bytes)
{
    for (uint32_t off = 0, n; off < bytes && cap_room(); off += n) {
        n = bytes - off < 64 ? bytes - off : 64;
        char what[64];
        o2n_snprintf(what, sizeof(what), "texture %u %s %u..%u", slot, name, off / unit,
                     (off + n) / unit - 1);
        cap_words(at, what, w + off / 4, n / 4);
    }
}

/* The bytes of a small texture, often a fill or a mask, which decide what a
   draw with it does. Up to 256 bytes (a histogram, the exposure) all of it;
   up to 64x64 texels a few: +0, +16 and +64 are rows of a row-major layout
   and of a GOB. The destination-alpha capture gets 128 bytes: the first two
   rows of sectors of a GOB, which are all blocks of a small mask. */
static void cap_texture(const CapAt *at, uint32_t op, const RecHandle *r)
{
    const NvnRegEntry *reg = handle_reg(op, r->handle);
    const NvnTexHost *t = reg ? nvn_tex_host(reg->slot) : NULL;
    if (!t || !cap_room()) {
        return;
    }
    const uint32_t *w;
    if (t->bytes && t->bytes <= 256 && (w = (const uint32_t *)cap_cpu(t->gpu, t->bytes))) {
        cap_rows(at, reg->slot, "words", 4, w, (uint32_t)t->bytes & ~3u);
        return;
    }
    const bool alpha = g_cap_kind == CAP_ALPHA, small = t->width * t->height <= 64 * 64;
    w = small ? (const uint32_t *)cap_cpu(t->gpu, alpha ? 128 : 80) : NULL;
    if (w && alpha) {
        cap_rows(at, reg->slot, "bytes", 1, w, 128);
    } else if (w) {
        char row[3][40];
        static const uint8_t k_first[3] = {0, 4, 16}; /* their words */
        for (uint32_t i = 0; i < 3; i++) {
            const uint32_t *v = w + k_first[i];
            o2n_snprintf(row[i], sizeof(row[i]), "%08x %08x %08x %08x", v[0], v[1], v[2], v[3]);
        }
        cap_line(at, "texture %u: %s at +0, %s at +16, %s at +64", reg->slot, row[0], row[1],
                 row[2]);
    }
}

/* The descriptor of a texture handle's sampler. */
static void cap_sampler(const CapAt *at, const NvnReplayState *rs, const RecHandle *r)
{
    const uint32_t id = (uint32_t)(r->handle >> 20) & 0xFFFu;
    if (!rs->bound.samp_pool[0] || id >= rs->bound.samp_pool[1] || !cap_room()) {
        return;
    }
    const uint32_t *w = (const uint32_t *)cap_cpu(rs->bound.samp_pool[0] + id * 32u, 32);
    if (w) {
        char what[40];
        o2n_snprintf(what, sizeof(what), "sampler %u descriptor", id);
        cap_words(at, what, w, 8);
    }
}

/* The vertices of a small draw: the first 4 different ones, 16 words each at
   most, from vertex buffer 0. */
static void cap_vertices(const CapAt *at, const RecDrawIdx *r)
{
    const uint32_t size = index_size(r->type);
    const uint8_t *ib = r->count && r->count <= 12 ? cap_cpu(r->ib, r->count * size) : NULL;
    if (!ib || !g_cap_vb || !g_cap_vb_stride) {
        return;
    }
    const uint32_t bytes = g_cap_vb_stride < 64 ? g_cap_vb_stride : 64;
    uint32_t seen[4], nseen = 0;
    for (uint32_t i = 0; i < r->count && nseen < 4; i++) {
        const uint32_t ix = index_at(ib, size, i);
        uint32_t k = 0;
        while (k < nseen && seen[k] != ix) {
            k++;
        }
        if (k < nseen) {
            continue;
        }
        seen[nseen++] = ix;
        const int64_t v = (int64_t)ix + r->base_vertex;
        const uint64_t off = (uint64_t)v * g_cap_vb_stride;
        if (v < 0 || off + bytes > g_cap_vb_size || !cap_room()) {
            continue;
        }
        const uint32_t *w = (const uint32_t *)cap_cpu(g_cap_vb + off, bytes);
        if (w) {
            char what[64];
            o2n_snprintf(what, sizeof(what), "vertex %ld (stride %u)", (long)v, g_cap_vb_stride);
            cap_words(at, what, w, bytes / 4);
        }
    }
}

/* Words 8 to 31 of a uniform buffer: compute passes have bounds and scales
   in the first 8, materials an alpha test's threshold and the like behind
   those, fullscreen passes their depth in word 30. */
static void cap_uniforms(const CapAt *at, const RecBuffer *r)
{
    const uint32_t *w = r->size >= 128 && cap_room()
                            ? (const uint32_t *)cap_cpu(r->addr + 32, 96)
                            : NULL;
    if (w) { /* a line has O2N_LOG_LINE_MAX characters at most */
        cap_words(at, "uniform buffer words 8..15", w, 8);
        cap_words(at, "uniform buffer words 16..31", w + 8, 16);
    }
}

/* Logs record idx of queue q, and what it points to. */
static void cap_log(const NvnQueueHost *q, uint64_t idx, uint32_t op, const void *pl,
                    uint32_t size)
{
    const CapAt at = {queue_index(q) + 1, idx};
    const bool alpha = g_cap_kind == CAP_ALPHA;
    char d[200];
    cap_format(d, sizeof(d), op, pl, size);
    cap_line(&at, "%s: %s", op_name(op), d);
    if (op == OP_TEXTURE || op == OP_IMAGE) {
        cap_texture(&at, op, pl);
    }
    if (alpha && op == OP_TEXTURE) {
        cap_sampler(&at, &q->rs, pl);
    } else if (alpha && op == OP_DRAW_IDX) {
        cap_vertices(&at, pl);
    } else if (op == OP_UBO) {
        cap_uniforms(&at, pl);
    }
}

/* The records a capture of compute work logs. */
static bool cap_compute_op(uint32_t op)
{
    switch (op) {
    case OP_PROGRAM:
    case OP_TEX_POOL:
    case OP_IMAGE:
    case OP_SSBO:
    case OP_DISPATCH:
    case OP_DISPATCH_INDIRECT:
    case OP_BARRIER:
    case OP_COPY_BUF:
    case OP_COPY_B2T:
    case OP_COPY_T2T:
    case OP_COPY_T2B:
        return true;
    default:
        return false;
    }
}

/* Whether the capture's kind logs this record. For two kinds that is up to
   the targets bound last. */
static bool cap_wants(uint32_t op, const void *pl)
{
    const RecRenderTargets *const bind = op == OP_RENDER_TARGETS ? pl : NULL;
    switch (g_cap_kind) {
    case CAP_COMPUTE:
        return cap_compute_op(op);
    case CAP_SCENE:
        if (bind) {
            g_cap_skip = bind->ncolor - 1u >= 3u;
        }
        return bind || !g_cap_skip; /* a pass left out still shows its targets */
    case CAP_ALPHA:
        if (bind) {
            g_cap_skip = !bind->ncolor || bind->color[0].tex != g_hl_rt;
        }
        return !g_cap_skip;
    default:
        return true;
    }
}

/* For each record replayed during a capture. */
static void cap_record(const NvnQueueHost *q, uint32_t op, const void *pl, uint32_t size)
{
    g_cap_records++;
    if (cap_wants(op, pl) && cap_room()) {
        cap_log(q, q->records, op, pl, size);
    }
}

/* --- record extras -------------------------------------------------------------------
 *
 * What the replay of a record does besides its commands. The replay reads
 * one word for that, on a cache line that is written only when one of the
 * bits changes: the flags themselves are on lines that other threads write
 * all the time (the shader cache's lock, the image registrations), and to
 * read those and the draw dump's state for each record took a large part of
 * the graphics service thread's time. */
#define RX_DIAG 1u  /* diagnostics: the destination-alpha watch, captures, the pass summary */
#define RX_FIRST 2u /* the first image is registered, its capture is to start */
#define RX_DD 4u    /* the draw dump wants all records (dd_record, dd_gate), */
#define RX_DD_VB 8u /* or, armed, only the vertex buffer bindings */
#define RX_FR 16u   /* the flight recorder keeps records: the log takes info lines */
#define RX_SLOW (RX_DIAG | RX_FIRST | RX_DD) /* those done in rec_extras */
/* In a cache line of its own: the replay reads it for each record. */
static struct {
    _Alignas(64) uint32_t bits;
} g_rx;

/* From any thread. */
static void rx_set(uint32_t bit, bool on)
{
    const bool is = __atomic_load_n(&g_rx.bits, __ATOMIC_RELAXED) & bit;
    if (is == on) {
        return;
    }
    if (on) {
        __atomic_or_fetch(&g_rx.bits, bit, __ATOMIC_RELAXED);
    } else {
        __atomic_and_fetch(&g_rx.bits, ~bit, __ATOMIC_RELAXED);
    }
}

/* nvn.c: the game has just registered its first image. */
void o2n_nvn_rx_first_image(void)
{
    rx_set(RX_FIRST, true); /* rec_extras starts the capture */
}
