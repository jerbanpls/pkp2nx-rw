/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* The frame capture: a diagnostic that writes what the game records in one
   frame to the log, with the start of what the records point to. One runs at
   a time, on the service thread. */
enum {
    CAP_NONE,
    CAP_FRAME,   /* all records of the frame after present 60, and after 1800 */
    CAP_LATER,   /* the same, 300 presents after the game's first image */
    CAP_COMPUTE, /* compute work, for CAP_COMPUTE_FRAMES from the first image on */
    /* The periodic diagnostic frames, without the passes that have no colour
       target or 4 and more: shadow maps, depth prepass and G-buffer are
       thousands of draws, lighting and post-processing are the rest. */
    CAP_SCENE,
    /* The destination-alpha capture. Menus are often drawn with masks in the
       target's alpha: first a quad sets it to zero, then a shape fills it in,
       and the colour that follows is blended by it. With the diagnostics
       setting on, the first blend state that uses such a factor is logged,
       once a run, along with the HL_BEFORE records that led to it (the flight
       recorder has them) and everything else the frame does to that target;
       draws that are small come with samplers and vertices. It has to be this
       frame, because a menu may only be redrawn when something in it changes.
       The snapshots that go with it make the game stand still for seconds. */
    CAP_ALPHA,
};
#define CAP_COMPUTE_FRAMES 3u
#define HL_BEFORE 96u

/* The lines each may have, over all its frames. The log ring holds 8192, and
   half of that is left to others. */
static const uint16_t k_cap_lines[] = {
    [CAP_FRAME] = 600, [CAP_LATER] = 1500, [CAP_COMPUTE] = 1500,
    [CAP_SCENE] = 4000, [CAP_ALPHA] = 900,
};

static struct {
    uint32_t kind;
    uint32_t frames; /* still to log, with the one that is replayed */
    uint64_t frame;  /* the present that ends this one; 0 for the first image's */
    uint32_t records, lines;
    bool skip; /* this pass is left out */
} g_cap;

/* The game's queues that recorder, pass summary and readback follow: its first
   ones. */
#define DIAG_QUEUES 4u

/* What the destination-alpha capture goes by, until it is over. */
enum { HL_WAITS, HL_RUNS, HL_OVER };
static struct {
    uint32_t state;
    uint32_t tex;                      /* the texture it is about */
    RecTarget bound[NVN_MAX_QUEUES];   /* colour target 0 of each queue */
    struct {
        uint64_t addr, size;
        uint32_t stride;
    } vb; /* vertex buffer 0, of the queue that bound one last */
} g_hl;

/* The size bytes at a GPU address as the CPU sees them. NULL for none, and if
   they are not all in one block of a pool that the CPU has. Service thread
   (gpu_cpu_span). */
static const void *cpu_view(uint64_t gpu, uint64_t size)
{
    GpuCpuSpan in;
    const bool seen = gpu && size && gpu_cpu_span(gpu, size, &in);
    return seen ? in.cpu + (gpu - in.lo) : NULL;
}

static bool is_3d(const NvnTexHost *h)
{
    return h && h->target == NVN_TARGET_3D;
}

/* Has this NVN format a depth or a stencil part? */
static bool depth_format(uint32_t nvn)
{
    const O2nNvnFormat *const f = o2n_nvn_format(nvn);
    return f && (f->flags & O2N_FMT_DEPTH);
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
    const NvnProgHost *const p = nvn_prog_host(r->prog);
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
    const uint32_t *w = cpu_view(r->addr, 32);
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
                 " -> tex %u (%ux%u fmt 0x%x at 0x%lx; view has 0x%x: fmt 0x%x, level %u, "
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

/* What a record is to the diagnostics. */
enum {
    REC_WRITES = 1, /* it writes memory, or chooses what writes it */
    REC_DRAWS = 2,
    REC_READS = 4,  /* a draw whose arguments the CPU can follow to what it reads */
    REC_LOOKS = 8,  /* it only changes how later draws look or where in their targets they
                       reach: no matter for what memory they write */
    REC_COMPUTE = 16, /* compute work, or what that needs: CAP_COMPUTE logs it */
    REC_CLEARS = 32,  /* targets and textures; the pass summary counts these, */
    REC_COPIES = 64,  /* and copies, among them buffer clears and resolves */
};

/* All the diagnostics know of an op: its name in the log, what it is, and who
   tells its values. Records without a teller, and those the flight recorder
   has less of than `whole` bytes, are told as words. */
static const struct {
    const char *name;
    uint8_t is; /* REC_* */
    uint16_t whole;
    void (*say)(CapText *t, const CapRec *rec);
} k_op[OP_COUNT] = {
    /* targets and clears */
    [OP_RENDER_TARGETS] = {"render targets", REC_WRITES, .say = text_targets},
    [OP_CLEAR_COLOR] = {"clear colour", REC_WRITES | REC_CLEARS, .say = text_clear},
    [OP_CLEAR_DS] = {"clear depth/stencil", REC_WRITES | REC_CLEARS, .say = text_clear},
    [OP_CLEAR_TEX] = {"clear texture", REC_WRITES | REC_CLEARS,
                      .say = text_clear, .whole = sizeof(RecClearTex)},
    [OP_CLEAR_BUF] = {"clear buffer", REC_WRITES | REC_COPIES},
    [OP_RESOLVE] = {"multisample resolve", REC_WRITES | REC_COPIES,
                    .say = text_copy, .whole = sizeof(RecResolve)},
    /* bindings */
    [OP_PROGRAM] = {"program", REC_WRITES | REC_COMPUTE, .say = text_program},
    [OP_UBO] = {"uniform buffer", .say = text_buffer},
    [OP_UPDATE_UBO] = {"uniform buffer update"},
    [OP_PUSH_CONST] = {"push constants"},
    [OP_SSBO] = {"storage buffer", REC_COMPUTE, .say = text_buffer},
    [OP_TEXTURE] = {"texture", .say = text_handle},
    [OP_IMAGE] = {"image", REC_WRITES | REC_COMPUTE, .say = text_handle},
    [OP_SEP_TEXTURE] = {"separate texture", .say = text_handle},
    [OP_SEP_SAMPLER] = {"separate sampler", REC_LOOKS, .say = text_handle},
    [OP_TEX_POOL] = {"texture pool", REC_COMPUTE, .say = text_pool},
    [OP_SAMP_POOL] = {"sampler pool", REC_LOOKS, .say = text_pool},
    [OP_VBUF] = {"vertex buffer", .say = text_buffer},
    [OP_DEFER] = {"deferred bind"},
    /* state */
    [OP_VATTRIB] = {"vertex attributes"},
    [OP_VSTREAM] = {"vertex streams"},
    [OP_VIEWPORTS] = {"viewports", .say = text_rects},
    [OP_DEPTH_RANGES] = {"depth ranges", REC_LOOKS, .say = text_rects},
    [OP_SCISSORS] = {"scissors", REC_LOOKS, .say = text_rects},
    [OP_BLEND] = {"blend", REC_LOOKS},
    [OP_COLOR] = {"colour state", REC_LOOKS},
    [OP_CHMASK] = {"channel mask", REC_LOOKS},
    [OP_DEPTH_STENCIL] = {"depth/stencil state", REC_LOOKS},
    [OP_DEPTH_BOUNDS] = {"depth bounds", REC_LOOKS},
    [OP_STENCIL] = {"stencil", REC_LOOKS},
    [OP_POLYGON] = {"polygon state", REC_LOOKS},
    [OP_POLY_OFFSET] = {"polygon offset", REC_LOOKS},
    [OP_RAST_DISCARD] = {"rasterizer discard"},
    [OP_MULTISAMPLE] = {"multisample", REC_LOOKS},
    [OP_PRIM_RESTART] = {"primitive restart", REC_LOOKS},
    [OP_PATCH_SIZE] = {"patch size", REC_LOOKS},
    [OP_STATE] = {"state", REC_LOOKS},
    /* work */
    [OP_DRAW] = {"DRAW", REC_DRAWS | REC_READS, .say = text_draw},
    [OP_DRAW_IDX] = {"DRAW indexed", REC_DRAWS | REC_READS, .say = text_draw},
    [OP_DRAW_INDIRECT] = {"DRAW indirect", REC_DRAWS | REC_READS},
    [OP_DRAW_IDX_INDIRECT] = {"DRAW indexed indirect", REC_DRAWS | REC_READS},
    [OP_MULTI_DRAW_COUNT] = {"DRAW indirect count", REC_DRAWS},
    [OP_DISPATCH] = {"DISPATCH", REC_WRITES | REC_COMPUTE},
    [OP_DISPATCH_INDIRECT] = {"DISPATCH indirect", REC_WRITES | REC_COMPUTE},
    [OP_COPY_BUF] = {"copy buffer", REC_WRITES | REC_COMPUTE | REC_COPIES},
    [OP_COPY_B2T] = {"copy buffer to texture", REC_WRITES | REC_COMPUTE | REC_COPIES,
                     .say = text_copy, .whole = sizeof(RecCopyB2T)},
    [OP_COPY_T2T] = {"copy texture", REC_WRITES | REC_COMPUTE | REC_COPIES,
                     .say = text_copy, .whole = sizeof(RecCopyT2T)},
    [OP_COPY_T2B] = {"copy texture to buffer", REC_WRITES | REC_COMPUTE | REC_COPIES,
                     .say = text_copy, .whole = sizeof(RecCopyT2B)},
    /* order and reports */
    [OP_BARRIER] = {"barrier", REC_COMPUTE},
    [OP_FENCE] = {"fence"},
    [OP_WAIT] = {"wait"},
    [OP_EVENT] = {"event"},
    [OP_COUNTER] = {"counter"},
    [OP_REPORT_VALUE] = {"report value"},
    [OP_UNSUPPORTED] = {"unsupported"},
};

static const char *op_name(uint32_t op)
{
    const char *const name = op < OP_COUNT ? k_op[op].name : NULL;
    return name ? name : "?";
}

static bool rec_is(uint32_t op, uint32_t what)
{
    return op < OP_COUNT && (k_op[op].is & what);
}

/* The main values of a record, as text in the size bytes at to. */
static void rec_text(char *to, size_t size, const CapRec *rec)
{
    CapText t = {to, size, 0};
    const uint32_t words = rec->size / 4;
    to[0] = 0;
    if (rec->op < OP_COUNT && k_op[rec->op].say && rec->size >= k_op[rec->op].whole) {
        k_op[rec->op].say(&t, rec);
    } else {
        cap_text_words(&t, rec->pl, words < 8 ? words : 8);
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

/* The first `most` different vertices among a draw's first `look` indices, by
   number in v. Returns how many; 0 if the CPU cannot see the indices. */
static uint32_t draw_vertices(const RecDrawIdx *r, uint32_t look, int64_t *v, uint32_t most)
{
    const uint32_t size = index_size(r->type), count = r->count < look ? r->count : look;
    const uint8_t *const ib = cpu_view(r->ib, (uint64_t)count * size);
    uint32_t n = 0;
    for (uint32_t i = 0; ib && i < count && n < most; i++) {
        const int64_t vertex = (int64_t)index_at(ib, size, i) + r->base_vertex;
        uint32_t known = 0;
        while (known < n && v[known] != vertex) {
            known++;
        }
        if (known == n) {
            v[n++] = vertex;
        }
    }
    return n;
}

/* The first n bytes of vertex v in g_hl.vb; NULL if they are not all in it. */
static const void *vertex_bytes(int64_t v, uint32_t n)
{
    const uint64_t at = (uint64_t)v * g_hl.vb.stride;
    return v >= 0 && at + n <= g_hl.vb.size ? cpu_view(g_hl.vb.addr + at, n) : NULL;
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
    g_cap.lines++;
    O2N_INFO("NVN cap q%u #%lu %s", at->queue, LU(at->idx), s);
}

static bool cap_room(void)
{
    return g_cap.lines < k_cap_lines[g_cap.kind];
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
    if (t->bytes && t->bytes <= 256 && (w = cpu_view(t->gpu, t->bytes))) {
        cap_rows(at, reg->slot, "words", 4, w, (uint32_t)t->bytes & ~3u);
        return;
    }
    const bool alpha = g_cap.kind == CAP_ALPHA, small = t->width * t->height <= 64 * 64;
    w = small ? cpu_view(t->gpu, alpha ? 128 : 80) : NULL;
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
    const uint32_t *w = cpu_view(rs->bound.samp_pool[0] + id * 32u, 32);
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
    const uint32_t stride = g_hl.vb.stride, bytes = stride < 64 ? stride : 64;
    int64_t v[4];
    const uint32_t n = stride && r->count <= 12 ? draw_vertices(r, 12, v, 4) : 0;
    for (uint32_t i = 0; i < n && cap_room(); i++) {
        const uint32_t *const w = vertex_bytes(v[i], bytes);
        if (w) {
            char what[64];
            o2n_snprintf(what, sizeof(what), "vertex %ld (stride %u)", (long)v[i], stride);
            cap_words(at, what, w, bytes / 4);
        }
    }
}

/* Words 8 to 31 of a uniform buffer: compute passes have bounds and scales
   in the first 8, which are on the record's own line, materials an alpha
   test's threshold and the like behind those, fullscreen passes their depth
   in word 30. On two lines, as a line has O2N_LOG_LINE_MAX characters. */
static void cap_uniforms(const CapAt *at, const RecBuffer *r)
{
    const bool wanted = r->size >= 128 && cap_room();
    const uint32_t *const w = wanted ? cpu_view(r->addr + 32, 96) : NULL;
    if (w) {
        cap_words(at, "uniform buffer words 8..15", w, 8);
        cap_words(at, "uniform buffer words 16..31", w + 8, 16);
    }
}

/* Logs record idx of queue q, and what it points to. */
static void cap_log(const NvnQueueHost *q, uint64_t idx, const CapRec *rec)
{
    const CapAt at = {queue_index(q) + 1, idx};
    const bool alpha = g_cap.kind == CAP_ALPHA;
    char text[200];
    rec_text(text, sizeof(text), rec);
    cap_line(&at, "%s: %s", op_name(rec->op), text);
    switch (rec->op) {
    case OP_TEXTURE:
        cap_texture(&at, rec->op, rec->pl);
        if (alpha) {
            cap_sampler(&at, &q->rs, rec->pl);
        }
        break;
    case OP_IMAGE:
        cap_texture(&at, rec->op, rec->pl);
        break;
    case OP_DRAW_IDX:
        if (alpha) {
            cap_vertices(&at, rec->pl);
        }
        break;
    case OP_UBO:
        cap_uniforms(&at, rec->pl);
        break;
    default:
        break;
    }
}

/* Whether the running capture is about this record. For two kinds that is up
   to the targets bound last. */
static bool cap_wants(const CapRec *rec)
{
    const RecRenderTargets *const bind = rec->op == OP_RENDER_TARGETS ? rec->pl : NULL;
    switch (g_cap.kind) {
    case CAP_COMPUTE:
        return rec_is(rec->op, REC_COMPUTE);
    case CAP_SCENE:
        if (bind) {
            g_cap.skip = bind->ncolor - 1u >= 3u;
        }
        return bind || !g_cap.skip; /* a pass left out still shows its targets */
    case CAP_ALPHA:
        if (bind) {
            g_cap.skip = !bind->ncolor || bind->color[0].tex != g_hl.tex;
        }
        return !g_cap.skip;
    default:
        return true;
    }
}

/* A record of q while a capture runs. */
static void cap_record(const NvnQueueHost *q, const CapRec *rec)
{
    g_cap.records++;
    const bool logged = cap_wants(rec) && cap_room();
    if (logged) {
        cap_log(q, q->records, rec);
    }
}

/* The word that says which diagnostics want to see the records (RX_* in
   nvn_priv.h). The replay reads it for each one. Where those flags come from
   other threads write all the time (the shader cache's lock, the image
   registrations), and to read that and the draw dump's state for each record
   took a large part of the graphics service thread's time; so the word has a
   cache line to itself, which is written only when a flag changes. */
#define RX_SLOW (RX_DIAG | RX_FIRST | RX_DD) /* those done in rec_extras */
static _Alignas(64) struct {
    uint32_t bits;
    uint8_t rest_of_line[60];
} g_rx;

/* Of the flags in mask, sets those in bits and clears the others. */
void o2n_nvn_rx_put(uint32_t mask, uint32_t bits)
{
    const uint32_t now = RLX(g_rx.bits);
    const uint32_t set = mask & bits & ~now, clear = mask & ~bits & now;
    if (set) {
        __atomic_fetch_or(&g_rx.bits, set, __ATOMIC_RELAXED);
    }
    if (clear) {
        __atomic_fetch_and(&g_rx.bits, ~clear, __ATOMIC_RELAXED);
    }
}
