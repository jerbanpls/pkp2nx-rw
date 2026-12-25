/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- textures: the rest ------------------------------------------------------------------------- */

static void texels_move(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, uint8_t *data,
                        bool read)
{
    if (read) {
        nvnTextureReadTexels(t, v, r, data);
    } else {
        nvnTextureWriteTexels(t, v, r, data);
    }
}

/* One layer of a region in the game's memory, packed: rows of texel blocks. */
typedef struct {
    uint64_t row_bytes;
    uint32_t rows, row_height; /* that in texels */
} LayerRows;

/* False: what is missing is not enough to tell. */
static bool layer_rows(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, LayerRows *l)
{
    const bool other = v && (v->set & NVN_VIEW_FORMAT);
    const O2nNvnFormat *const f = o2n_nvn_format(other ? v->format : t ? t->format : 0);
    uint32_t bw = 1, bh = 1;
    const uint32_t block = f && f->image ? o2n_dk_format_block(f->image, &bw, &bh) : 0;
    if (!block || !r || r->width <= 0 || r->height <= 0) {
        return false;
    }
    l->row_bytes = ((uint64_t)r->width + bw - 1) / bw * block;
    l->rows = (uint32_t)(((uint64_t)r->height + bh - 1) / bh);
    l->row_height = bh;
    return true;
}

/* Where rows and layers lie in the game's memory; not above 0: packed. */
typedef struct {
    int64_t row, image;
} Strides;

/* Read/WriteTexels with strides: in one go if they are what packed data has,
   else each row of blocks by itself. */
static void texels_strided(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                           uint8_t *data, Strides by, bool read)
{
    LayerRows l;
    if (!data || !layer_rows(t, v, r, &l)) {
        ONCE("NVN: strided texel %s left out: from the region or format its size cannot be told",
             read ? "read" : "write");
        return;
    }
    const uint64_t row = by.row > 0 ? (uint64_t)by.row : l.row_bytes;
    const uint64_t image = by.image > 0 ? (uint64_t)by.image : row * l.rows;
    const uint32_t depth = at_least_one(r->depth);
    if (row == l.row_bytes && (depth == 1 || image == row * l.rows)) {
        texels_move(t, v, r, data, read);
        return;
    }
    for (uint64_t i = 0, all = (uint64_t)depth * l.rows; i < all; i++) {
        const uint32_t layer = (uint32_t)(i / l.rows), y = (uint32_t)(i % l.rows) * l.row_height;
        const uint32_t left = (uint32_t)r->height - y; /* the last row may be a lower one */
        const NvnCopyRegion part = {
            .x = r->x,
            .y = r->y + (int32_t)y,
            .z = r->z + (int32_t)layer,
            .width = r->width,
            .height = (int32_t)(left < l.row_height ? left : l.row_height),
            .depth = 1,
        };
        texels_move(t, v, &part, data + layer * image + i % l.rows * row, read);
    }
}

static void nvnTextureReadTexelsStrided(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                        void *out, int64_t row, int64_t image)
{
    texels_strided(t, v, r, out, (Strides){row, image}, true);
}

static void nvnTextureWriteTexelsStrided(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                         const void *src, int64_t row, int64_t image)
{
    texels_strided(t, v, r, (uint8_t *)(uintptr_t)src, (Strides){row, image}, false);
}

/* Makes *t one layer of itself; returns how many it had. */
static uint32_t one_layer(NvnTex *t)
{
    uint32_t n;
    switch (t->target) {
    case NVN_TARGET_1D_ARRAY:
        n = (uint32_t)t->height;
        if (n > 1) {
            t->target = NVN_TARGET_1D;
            t->height = 1;
        }
        return n;
    case NVN_TARGET_CUBEMAP:
        n = 6;
        break;
    case NVN_TARGET_2D_ARRAY:
    case NVN_TARGET_CUBEMAP_ARRAY:
    case NVN_TARGET_2D_MULTISAMPLE_ARRAY:
        n = (uint32_t)t->depth;
        break;
    default:
        return 1;
    }
    if (n > 1) {
        t->target = t->samples > 1 ? NVN_TARGET_2D_MULTISAMPLE : NVN_TARGET_2D;
        t->depth = 1;
    }
    return n;
}

/* What a texture like t takes in memory; 0 if deko3d has no layout for it. */
static uint64_t layout_bytes(const NvnTex *t)
{
    DkImageLayout layout;
    return o2n_nvn_layout(t, &layout) ? dkImageLayoutGetSize(&layout) : 0;
}

/* Where in the storage of texture t the first layer and level of a view
   begin, by deko3d's layout. The level: after as many bytes as a texture of
   only the levels before it takes, which can be off when the block height
   gets smaller between levels. */
static int64_t view_offset(NvnTex t, const NvnView *v)
{
    if (!v || !(v->set & (NVN_VIEW_LAYERS | NVN_VIEW_LEVELS))) {
        return 0; /* the view begins where the texture does */
    }
    ensure_device(); /* deko3d's layouts ask it */
    const uint64_t whole = layout_bytes(&t);
    if (!whole) {
        return 0;
    }
    const uint32_t layer = v->set & NVN_VIEW_LAYERS ? v->min_layer : 0;
    const uint32_t target = t.target, layers = one_layer(&t);
    uint64_t begin = 0;
    if (layer && layers <= 1) {
        ONCE("NVN: the game wants layer %u of a texture that is without layers (target %u); it "
             "gets the texture",
             layer, target);
    } else if (layer) {
        begin = whole / layers * layer;
    }
    t.levels = v->set & NVN_VIEW_LEVELS ? v->base_level : 0;
    if (t.levels) {
        begin += layout_bytes(&t);
    }
    return (int64_t)begin;
}

/* Whether t can be used: a texture that is initialized and not finalized. */
static bool tex_made(const NvnTex *t)
{
    return t && t->magic == NVN_TEX_MAGIC;
}

static int64_t nvnTextureGetViewOffset(const NvnTex *t, const NvnView *view)
{
    return tex_made(t) ? view_offset(*t, view) : 0;
}

/* NVN2, taken to be the same for a builder. */
static int64_t nvnTextureBuilderGetViewOffset(const NvnTexBuilder *from, const NvnView *view)
{
    return view_offset(builder_tex(from), view);
}

/* --- programs and windows: the rest --------------------------------------------------------------- */

static bool nvnProgramSetSubroutineLinkage(NvnProg *p, int maps, const void *list)
{
    ONCE("NVN: linking shader subroutines (%d maps) fails: deko3d does not have them", maps);
    return false;
}

static void nvnProgramSetSampleShading(NvnProg *p, int s)
{
    if (s) {
        NOTE_ONCE("NVN: the game asked for sample shading %d in one program, which does not exist "
                  "here", s);
    }
}

/* NVN2: SetShaders with more data for each stage. What that is, is not known
   (one line in the log), so it has no effect. */
static bool nvnProgramSetShadersExt(NvnProg *p, int n, const NvnShaderDataExt *stages)
{
    FIRST_CALL();
    if ((uint32_t)n > NVN_STAGES || (n && !stages)) {
        O2N_ERR("NVN: nvnProgramSetShadersExt needs 0 to %u stages, not %d", NVN_STAGES, n);
        return false;
    }
    NvnShaderData plain[NVN_STAGES];
    for (int i = 0; i < n; i++) {
        const NvnShaderDataExt *const s = &stages[i];
        if (s->ext) {
            const uint64_t *more = s->ext;
            NOTE_ONCE("NVN: the game gives stage %d of a program NVN2's extra data (0x%016lx "
                      "0x%016lx 0x%016lx), which nobody has explained yet; left unused",
                      i, (unsigned long)more[0], (unsigned long)more[1], (unsigned long)more[2]);
        }
        plain[i] = s->sd;
    }
    return nvnProgramSetShaders(p, n, plain);
}

/* NVN2, taken to be what the hungriest stage needs, once it is loaded. */
static size_t nvnProgramGetScratchBytesPerWarp(const NvnProg *p)
{
    const NvnProgHost *h = p && p->magic == NVN_PROG_MAGIC ? nvn_prog_host(p->slot) : NULL;
    uint32_t most = 0;
    if (h && __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 1) {
        for (uint32_t i = 0; i < h->n && i < NVN_STAGES; i++) {
            const uint32_t need = h->sh[i] ? h->sh[i]->scratch : 0;
            most = need > most ? need : most;
        }
    }
    return most;
}

/* NVN2's program builder, in the game's memory. Ours is smaller than the
   Switch 2 driver's, which has the device at +8, sample shading at +24, the
   number of shaders at +40 and the pointer to them (NvnShaderData) at +48,
   and then the hashes of debug data (24 bytes a stage, SetShadersExt's data
   to it), ray tracing modules and subroutines, none of which do anything
   here. A game only uses the calls. The shaders are not copied before the
   program is made. */
typedef struct {
    void *dev;
    const NvnShaderData *shaders; /* the game's own array */
    int32_t n;                    /* how many it has */
    int32_t sample_shading;       /* kept for the getter only */
} NvnProgBuilder;
_Static_assert(sizeof(NvnProgBuilder) <= 24, "NVNprogramBuilder");

static void nvnProgramBuilderSetDefaults(NvnProgBuilder *b)
{
    *b = (NvnProgBuilder){0};
    FIRST("nvnProgramBuilderSetDefaults (NVN2)");
}

static void nvnProgramBuilderSetShaders(NvnProgBuilder *b, int n, const NvnShaderData *sd)
{
    b->shaders = sd;
    b->n = n;
}

SETTER(nvnProgramBuilderSetDevice, NvnProgBuilder, void *, dev)
SETTER(nvnProgramBuilderSetSampleShading, NvnProgBuilder, int, sample_shading)
GETTER(nvnProgramBuilderGetDevice, NvnProgBuilder, void *, o->dev)
GETTER(nvnProgramBuilderGetSampleShading, NvnProgBuilder, int, o->sample_shading)
GETTER(nvnProgramBuilderGetShaderCount, NvnProgBuilder, int, o->n)
GETTER(nvnProgramBuilderGetShaders, NvnProgBuilder, const NvnShaderData *, o->shaders)

/* True also for a builder with no shaders: the game sets them later. */
static bool nvnProgramInitializeFromBuilder(NvnProg *p, const NvnProgBuilder *b)
{
    FIRST("nvnProgramInitializeFromBuilder (NVN2)");
    bool made = b && nvnProgramInitialize(p, b->dev);
    if (made && b->n > 0 && b->shaders && !nvnProgramSetShaders(p, b->n, b->shaders)) {
        nvnProgramFinalize(p);
        made = false;
    }
    return made;
}

/* NVN2, taken to be: only the first n textures take turns
   (nvnWindowAcquireTexture). */
static void nvnWindowSetNumActiveTextures(NvnWin *w, int most)
{
    const bool some = most > 0 && most <= w->ntex;
    if (some && win_host(w)) {
        w->nactive = most;
    }
}

/* --- NVN2's DLSS -------------------------------------------------------------------------------
 *
 * There is no DLSS on the Switch 1 GPU, and nvnDeviceGetInteger tells a game
 * so: one that asks uses its own upscaler. But a Switch 2 game may evaluate a
 * network without asking, even in its menus. For it, an evaluation is a copy
 * of the input colour's rectangle onto the output's, scaled and filtered by
 * the 2D engine (as CopyTextureToTexture with NVN_COPY_LINEAR_FILTER), with
 * barriers before and after, as the console's driver orders its network. It
 * uses no depth, motion vectors, jitter, bias mask or history, and is softer
 * than DLSS. The runtime's own upscaler can take its place (scene_upscale).
 *
 * The layouts and the order of arguments are nxnative's (dm/gfx/nvn/hle_nvn.c).
 * All of the objects are in the game's memory: a builder of 0x108 bytes, a
 * network of 0x800 and the parameters. What the network would need of
 * textures and storage is not kept. */
typedef struct {
    int32_t w, h;           /* the output */
    int32_t method, preset; /* how much smaller the input is; which network */
    uint32_t flags;         /* for the log, like the preset */
} NvnDlssBuilder;
_Static_assert(sizeof(NvnDlssBuilder) <= 0x108, "NVNdlssNetworkBuilder");

/* A network: how it was made, and what the log says about it. */
#define NVN_DLSS_MAGIC NVN_MAGIC('O', 'D', 'L', 'S') /* "ODLS" */
typedef struct {
    uint32_t magic;
    uint32_t serial, evals; /* which one it is; recorded so far */
    NvnDlssBuilder made_by;
} NvnDlssNet;
_Static_assert(sizeof(NvnDlssNet) <= 0x800, "NVNdlssNetwork");

enum { DLSS_COLOR, DLSS_DEPTH, DLSS_MOTION, DLSS_OUTPUT, DLSS_BIAS, DLSS_EXPOSURE, DLSS_TEX };
/* One of them, and where in it the rectangle for the network starts. */
typedef struct {
    const NvnTex *tex;
    int32_t x, y;
} DlssPart;
typedef struct {
    DlssPart part[DLSS_TEX];
    int32_t iw, ih;      /* the input rectangle's size, 0: up to the edge */
    float mv[2];         /* what turns a motion vector into pixels */
    float jitter[2];     /* of the camera, in pixels */
    float pre_exposure;
    uint32_t reset;      /* a cut: forget the frames before */
} NvnDlssParams;
/* The game's memory for it has NVN2's size. */
_Static_assert(sizeof(NvnDlssParams) == 0x80, "NVNdlssParameters");

/* How many times smaller than the output's sides the input's are. */
static int32_t dlss_divisor(int32_t method)
{
    static const uint8_t k_by[] = {2, 3, 1}; /* any other method: as 0 */
    return method >= 0 && method < (int32_t)sizeof(k_by) ? k_by[method] : k_by[0];
}

static int32_t dlss_input(int32_t side, int32_t divisor)
{
    return side > 0 ? (side + divisor - 1) / divisor : 0;
}

static void nvnDlssNetworkBuilderSetDefaults(NvnDlssBuilder *b)
{
    o2n_memset(b, 0, sizeof(*b));
}

static void nvnDlssNetworkBuilderSetOutputResolution(NvnDlssBuilder *b, int across, int down)
{
    b->h = down;
    b->w = across;
}

SETTER(nvnDlssNetworkBuilderSetMethod, NvnDlssBuilder, int, method)
SETTER(nvnDlssNetworkBuilderSetPreset, NvnDlssBuilder, int, preset)
SETTER(nvnDlssNetworkBuilderSetFlags, NvnDlssBuilder, uint32_t, flags)
/* A page, as a game may allocate what this says. */
GETTER(nvnDlssNetworkBuilderGetStorageSize, NvnDlssBuilder, size_t, 0x1000)

static void put_int(int *out, int v)
{
    if (out) {
        *out = v;
    }
}

static void put_size(int *w, int *h, int32_t width, int32_t height)
{
    put_int(w, width);
    put_int(h, height);
}

/* The best size of the input and the smallest and largest that work: a third
   of the output and all of it. A game may only evaluate in between. */
static bool nvnDlssNetworkBuilderGetOptimalSettings(const NvnDlssBuilder *b, int *best_w,
                                                    int *best_h, int *min_w, int *min_h,
                                                    int *max_w, int *max_h, float *sharpness)
{
    const int32_t by = dlss_divisor(b->method), out_w = b->w, out_h = b->h;
    const int32_t w = dlss_input(out_w, by), h = dlss_input(out_h, by);
    const int32_t least_w = dlss_input(out_w, 3), least_h = dlss_input(out_h, 3);
    put_size(best_w, best_h, w, h);
    put_size(min_w, min_h, least_w, least_h);
    put_size(max_w, max_h, out_w, out_h);
    if (sharpness) {
        *sharpness = 0.0f;
    }
    /* The first is the self-test's at the boot. */
    LOG_SOME(4, O2N_INFO,
             "NVN: DLSS: for %dx%d and method %d the game is told to use %dx%d, or from %dx%d to "
             "%dx%d",
             out_w, out_h, b->method, w, h, least_w, least_h, out_w, out_h);
    return true;
}

static bool dlss_net_made(const NvnDlssNet *net)
{
    return net && net->magic == NVN_DLSS_MAGIC;
}

static bool nvnDlssNetworkInitialize(NvnDlssNet *net, const NvnDlssBuilder *b)
{
    static uint32_t networks;
    const uint32_t number = COUNT(networks, 1);
    *net = (NvnDlssNet){.magic = NVN_DLSS_MAGIC, .serial = number, .made_by = *b};
    if (number <= 8) {
        O2N_INFO("NVN: DLSS network %u: output %dx%d, method %d (input 1/%d of it), preset %d, "
                 "flags 0x%x; without DLSS on this GPU it becomes a filtered copy in the new size",
                 number, b->w, b->h, b->method, dlss_divisor(b->method), b->preset, b->flags);
    }
    return true;
}

static void nvnDlssNetworkFinalize(NvnDlssNet *net)
{
    if (dlss_net_made(net)) {
        unmark(&net->magic);
        if (net->serial <= 16) {
            O2N_INFO("NVN: DLSS network %u is gone; %u runs of it had been recorded", net->serial,
                     COUNTED(net->evals));
        }
    }
}

/* The size changes nothing: an evaluation goes by the network's own. */
static bool nvnDlssNetworkResize(NvnDlssNet *net, int w, int h)
{
    (void)net;
    NOTE_ONCE("NVN: a DLSS network is set to %dx%d; evaluations still fill the output size it was "
              "made with",
              w, h);
    return true;
}

/* All zero, and factors that change nothing. */
static void nvnDlssParametersSetDefaults(NvnDlssParams *p)
{
    const float one = 1.0f;
    *p = (NvnDlssParams){.mv = {one, one}, .pre_exposure = one};
}

static void dlss_tex(NvnDlssParams *p, int which, const NvnTex *t, const NvnView *v)
{
    p->part[which].tex = t;
    if (v) {
        NOTE_ONCE("NVN: DLSS: the view given with a texture is not looked at, only the texture");
    }
}
#define DLSS_SET_TEX(name, which)                                                                  \
    static void nvnDlssParametersSet##name(NvnDlssParams *p, const NvnTex *t, const NvnView *v)    \
    {                                                                                              \
        dlss_tex(p, which, t, v);                                                                  \
    }
#define DLSS_SET_BASE(name, which)                                                                 \
    static void nvnDlssParametersSet##name##SubrectangleBase(NvnDlssParams *p, int x, int y)       \
    {                                                                                              \
        DlssPart *const part = &p->part[which];                                                    \
        part->x = x;                                                                               \
        part->y = y;                                                                               \
    }
DLSS_SET_TEX(InputColor, DLSS_COLOR)
DLSS_SET_TEX(Depth, DLSS_DEPTH)
DLSS_SET_TEX(MotionVectors, DLSS_MOTION)
DLSS_SET_TEX(OutputColor, DLSS_OUTPUT)
DLSS_SET_TEX(BiasCurrentColorMask, DLSS_BIAS)
DLSS_SET_TEX(ExposureTexture, DLSS_EXPOSURE)
DLSS_SET_BASE(InputColor, DLSS_COLOR)
DLSS_SET_BASE(Depth, DLSS_DEPTH)
DLSS_SET_BASE(MotionVector, DLSS_MOTION)
DLSS_SET_BASE(Output, DLSS_OUTPUT)
DLSS_SET_BASE(BiasCurrentColor, DLSS_BIAS)

static void nvnDlssParametersSetJitterOffset(NvnDlssParams *p, float right, float down)
{
    p->jitter[1] = down;
    p->jitter[0] = right;
}

static void nvnDlssParametersSetMotionVectorScale(NvnDlssParams *p, float across, float down)
{
    p->mv[1] = down;
    p->mv[0] = across;
}

static void nvnDlssParametersSetInputSubrectangleSize(NvnDlssParams *p, int width, int height)
{
    p->ih = height;
    p->iw = width;
}

static void nvnDlssParametersSetHistoryReset(NvnDlssParams *p, uint32_t on)
{
    p->reset = nvn_bool(on);
}

SETTER(nvnDlssParametersSetPreExposure, NvnDlssParams, float, pre_exposure)

/* The part of [at, at + n) in a texture's side, n <= 0: up to its end. False
   if that is nothing. */
static bool dlss_side(int32_t side, int32_t at, int32_t n, int32_t *from, int32_t *size)
{
    *from = at < 0 ? 0 : at;
    const int32_t room = side - *from;
    *size = n > 0 && n < room ? n : room;
    return room > 0;
}

static bool dlss_rect(const DlssPart *p, int32_t w, int32_t h, NvnCopyRegion *r)
{
    *r = (NvnCopyRegion){.depth = 1};
    const bool x = dlss_side(p->tex->width, p->x, w, &r->x, &r->width);
    const bool y = dlss_side(p->tex->height, p->y, h, &r->y, &r->height);
    return x && y;
}

/* The network's output side n, or up to the edge of the texture if only a
   texel or two are missing: a game that works it out as the input's size
   times a scale may round down (928 * (1280 / 928) can be 1279). */
static int32_t dlss_output(int32_t side, int32_t at, int32_t n)
{
    const int32_t room = side - (at > 0 ? at : 0);
    return n > 0 && room - n > 0 && room - n <= 2 ? room : n;
}

/* What stands in for an evaluation: where in the input it reads, and where in
   the output it draws. False, with a line, if there is nothing to draw. */
static bool dlss_regions(const NvnDlssNet *n, const NvnDlssParams *p, NvnCopyRegion *from,
                         NvnCopyRegion *to)
{
    const DlssPart *const in = &p->part[DLSS_COLOR], *const out = &p->part[DLSS_OUTPUT];
    if (!dlss_net_made(n) || !p || !tex_made(in->tex) || !tex_made(out->tex)) {
        ONCE("NVN: nvnCommandBufferEvaluateDlss needs a network of this runtime, an input colour "
             "and an output texture; one is missing and nothing is drawn");
        return false;
    }
    const NvnDlssBuilder *const size = &n->made_by;
    const int32_t w = dlss_output(out->tex->width, out->x, size->w);
    const int32_t h = dlss_output(out->tex->height, out->y, size->h);
    if (dlss_rect(in, p->iw, p->ih, from) && dlss_rect(out, w, h, to)) {
        return true;
    }
    ONCE("NVN: DLSS left out: of the input %dx%d at %d,%d in %dx%d and the output %dx%d at "
         "%d,%d in %dx%d, one goes over its texture's edge",
         p->iw, p->ih, in->x, in->y, in->tex->width, in->tex->height, size->w, size->h, out->x,
         out->y, out->tex->width, out->tex->height);
    return false;
}

/* A line for the first evaluation of each network, and when a size changes,
   which with a dynamic resolution it does within the same textures. */
static void dlss_log(NvnDlssNet *n, const NvnDlssParams *p, const NvnCopyRegion *s,
                     const NvnCopyRegion *d)
{
    static uint32_t last;
    const NvnTex *const in = p->part[DLSS_COLOR].tex, *const out = p->part[DLSS_OUTPUT].tex;
    const uint32_t sizes = (uint32_t)s->width * 2654435761u ^ (uint32_t)s->height * 40503u ^
                           (uint32_t)d->width * 97u ^ (uint32_t)d->height ^
                           (uint32_t)in->format << 24;
    const bool same = __atomic_exchange_n(&last, sizes, __ATOMIC_RELAXED) == sizes;
    const uint64_t evals = COUNT(n->evals, 1);
    if (!same || evals == 1) {
        LOG_SOME(32, O2N_INFO,
                 "NVN: DLSS network %u: in its place a filtered copy of %dx%d at %d,%d of texture "
                 "%u (%dx%d, format 0x%x) to %dx%d at %d,%d of texture %u (%dx%d, format 0x%x)%s",
                 n->serial, s->width, s->height, s->x, s->y, in->slot, in->width, in->height,
                 in->format, d->width, d->height, d->x, d->y, out->slot, out->width, out->height,
                 out->format, p->reset ? "; the game starts its history anew" : "");
    }
}

/* The stand-in for a network's evaluation. */
static void nvnCommandBufferEvaluateDlss(O2nNvnCmd *c, NvnDlssNet *n, const NvnDlssParams *p)
{
    /* The mark is for nvn_dk.c dlss_upscale. */
    RecCopyT2T copy = {.flags = NVN_COPY_LINEAR_FILTER, .mark = REC_T2T_DLSS};
    if (!dlss_regions(n, p, &copy.sr, &copy.dr)) {
        return;
    }
    dlss_log(n, p, &copy.sr, &copy.dr);
    const NvnTex *const out = p->part[DLSS_OUTPUT].tex;
    copy.src = target(p->part[DLSS_COLOR].tex, NULL);
    copy.dst = target(out, NULL);
    /* The input was just drawn, and the output is read next. */
    enum { ORDER = NVN_BARRIER_ORDER_FRAGMENTS | NVN_BARRIER_INVALIDATE_TEXTURE };
    nvnCommandBufferBarrier(c, ORDER);
    put_t2t(c, out, &copy);
    nvnCommandBufferBarrier(c, ORDER);
}
