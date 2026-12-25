/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- texels read and written by the CPU ------------------------------------------------------- */

/* The format in which t's texels are counted: the view's, if it has one. */
static uint32_t texels_format(const NvnTex *t, const NvnView *v)
{
    return v && (v->set & NVN_VIEW_FORMAT) ? v->format : t ? t->format : 0;
}

/* A region's texels where the CPU finds them in a row; the texture's stride
   is from one row to the next. No larger than two registers: some games read
   and write texels on small stacks. */
typedef struct {
    uint8_t *first; /* NULL: the CPU does not */
    uint32_t rows;  /* of texel blocks */
    uint32_t bytes; /* of the region in each */
} TexelRows;

/* Region r of a linear texture, which has one level and one layer; of any
   other texture nothing. */
static TexelRows texel_rows(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r)
{
    const bool linear =
        t->stride > 0 && (t->flags & (NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET));
    if (!r || !t->pool || !linear) {
        return (TexelRows){0};
    }
    /* Not from the stride, which can have padding. */
    const O2nTexelRows l = o2n_nvn_texel_rows(texels_format(t, v), r->width, r->height);
    if (!l.row_bytes) {
        return (TexelRows){0};
    }
    uint8_t *const level = t->pool->mem + t->off;
    return (TexelRows){.first = level + (size_t)(r->y / l.block.h) * t->stride +
                                (size_t)(r->x / l.block.w) * l.block.bytes,
                       .rows = l.rows,
                       .bytes = (uint32_t)l.row_bytes};
}

/* Who reads and writes texels, how often and how long it takes, by the
   game's call site and texture: for the frame pacing summary. */
NvnTexelSite g_nvn_texel_sites[NVN_TEXEL_SITES];
uint64_t g_nvn_texel_sites_full;

enum {
    TEXELS_LINEAR = 0, /* copied by the CPU */
    TEXELS_GPU = 1,    /* a GPU copy, waited for */
    TEXELS_TILED = 2   /* a block-linear texture read by the CPU (bl_cpu_read) */
};

/* The entry for calls of this kind on t from lr, a new one if there is none;
   NULL if the table is full. Two threads here at once may both add the same
   site; the log then has it twice. */
static NvnTexelSite *texel_site(const NvnTex *t, uint64_t lr, uint32_t kind)
{
    enum { UNUSED, FILLING, READY }; /* NvnTexelSite.state */
    NvnTexelSite *const end = &g_nvn_texel_sites[NVN_TEXEL_SITES], *spare = NULL;
    const uint32_t slot = t && t->magic == NVN_TEX_MAGIC ? t->slot : 0;
    for (NvnTexelSite *e = g_nvn_texel_sites; e < end; e++) {
        const uint32_t state = __atomic_load_n(&e->state, __ATOMIC_ACQUIRE);
        if (state == READY && e->kind == kind && e->slot == slot && e->lr == lr) {
            return e;
        }
        if (state == UNUSED && !spare) {
            spare = e;
        }
    }

    for (; spare && spare < end; spare++) {
        uint32_t state = UNUSED;
        if (!__atomic_compare_exchange_n(&spare->state, &state, FILLING, false, __ATOMIC_ACQ_REL,
                                         __ATOMIC_RELAXED)) {
            continue; /* another thread was faster */
        }
        spare->kind = kind;
        spare->slot = slot;
        spare->lr = lr;
        spare->format = spare->width = spare->height = 0;
        if (t) {
            spare->format = t->format;
            spare->width = (uint32_t)t->width;
            spare->height = (uint32_t)t->height;
        }
        spare->ns = spare->texels = spare->calls = spare->calls_all = 0;
        __atomic_store_n(&spare->state, READY, __ATOMIC_RELEASE);
        return spare;
    }
    return NULL;
}

/* A texel call from lr that began at tick `start` is done; how: TEXELS_*. */
static void texel_count(const NvnTex *t, const NvnCopyRegion *r, uint64_t lr, bool read,
                        uint32_t how, uint64_t start)
{
    const uint64_t took = armTicksToNs(armGetSystemTick() - start);
    const NvnCopyRegion none = {0}, *const region = r ? r : &none;
    const int32_t w = region->width, h = region->height;
    NvnTexelSite *const site = texel_site(t, lr, how << 1 | (read ? 1u : 0u));
    if (site) {
        site->rw = (uint32_t)w;
        site->rh = (uint32_t)h;
        COUNT(site->calls, 1);
        COUNT(site->calls_all, 1);
        COUNT(site->ns, took);
        if (w > 0 && h > 0) {
            COUNT(site->texels, (uint64_t)w * (uint64_t)h);
        }
    } else {
        COUNT(g_nvn_texel_sites_full, 1);
    }
}

/* nvnTextureReadTexels of block-linear textures by the CPU. A GPU copy
   (NC_TEXELS) holds the game's thread and the service thread for a round
   trip; without a queue of its own it even waits for all submits before it,
   tens of ms when the GPU is the slow part. NVN itself reads the storage with
   the CPU, and so can we: it is the game's pool memory, only seen by the GPU
   through deko3d's blocks. For level 0 of 2D textures in formats that are not
   compressed.
   What is not certain is the block height, so the first whole reads of a
   texture still go through the GPU, and their result is compared with CPU
   reads at every block height (bl_check). One match alone settles it;
   whatever this does not understand stays with the GPU.
   As on the console the game has to have waited for the GPU itself. That is
   not checked: the CPU sees memory as it is now, the GPU copy came after all
   work queued before it. */
#define BL_CHECK_MAX 0x10000u /* largest texture that is checked, in bytes */
#define BL_TRIES 8            /* checks without an answer until it is given up */
#define BL_GOB_WIDE 64u       /* bytes */

enum { BL_UNKNOWN = 0, BL_CPU = 1, BL_GPU = 2 }; /* NvnTexHost.read.state */

/* For one check at a time (g_bl_busy; another read meanwhile goes unchecked):
   the storage as the service thread copied it straight after the GPU copy,
   since a texture the game draws each frame has changed by the time the game's
   thread could look; and what the CPU reads from that. */
static uint8_t g_bl_raw[BL_CHECK_MAX], g_bl_try[BL_CHECK_MAX];
static uint32_t g_bl_busy;
static uint32_t g_bl_cpu, g_bl_gpu; /* textures settled either way, for the log */

/* Level 0 of a texture the CPU can read. */
typedef struct BlTex {
    NvnTexHost *h;       /* the runtime's record of it */
    const uint8_t *base; /* its storage */
    uint32_t texel, width, rows; /* bytes per texel; bytes per row of texels */
} BlTex;

/* Bytes per texel of an NVN format, 0 if it has none for the CPU to read:
   unknown, compressed blocks, or not 1, 2, 4, 8 or 16. */
static uint32_t bl_texel(uint32_t format)
{
    const O2nNvnFormat *const f = o2n_nvn_format(format);
    const O2nBlock b = o2n_dk_block(f ? f->image : 0);
    const bool single = b.w == 1 && b.h == 1 && b.bytes <= 16 && (b.bytes & (b.bytes - 1)) == 0;
    return single ? b.bytes : 0;
}

/* Whether [at, at + n) is a part of the first `size`. */
static bool bl_inside(int32_t at, int32_t n, uint32_t size)
{
    return at >= 0 && n > 0 && (uint32_t)at + (uint32_t)n <= size;
}

/* What of t itself keeps the CPU from reading it, NULL if nothing does. */
static const char *bl_tex_refused(const NvnTex *t)
{
    enum { FLAT = 1u << NVN_TARGET_2D | 1u << NVN_TARGET_RECTANGLE };
    if (t->pool->flags & NVN_POOL_CPU_NO_ACCESS) { /* maybe there is no memory at all */
        return "its pool has no CPU access";
    }
    if (t->cut) {
        return "its larger levels are left out (texture_size)";
    }
    const bool flat = t->target < 32 && (FLAT >> t->target & 1) && t->samples <= 1;
    const bool blocks = !(t->flags & (NVN_TEX_LINEAR_RENDER_TARGET | NVN_TEX_LINEAR));
    return flat && blocks ? NULL : "not a 2D texture of one sample";
}

/* Fills *b if region r of t can be read by the CPU: NULL, or the reason why
   not. */
static const char *bl_tex(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, BlTex *b)
{
    const NvnPool *const pool = t && t->magic == NVN_TEX_MAGIC ? t->pool : NULL;
    if (!r || !pool || pool->magic != NVN_POOL_MAGIC || !pool->mem || t->off < 0) {
        return "no texture, pool or region";
    }
    const char *const refused = bl_tex_refused(t);
    if (refused) {
        return refused;
    }
    const uint32_t set = v ? v->set : 0;
    if ((set & NVN_VIEW_LEVELS) && v->base_level) {
        return "a level other than 0";
    }
    const uint32_t texel = bl_texel(t->format);
    if (!texel || ((set & NVN_VIEW_FORMAT) && bl_texel(v->format) != texel)) {
        return "its format has compressed blocks, or its view counts texels of another size";
    }
    const uint32_t width = at_least_one(t->width), rows = at_least_one(t->height);
    if (!bl_inside(r->x, r->width, width) || !bl_inside(r->y, r->height, rows) ||
        !bl_inside(r->z, r->depth, 1)) {
        return "part of the region is not in the texture, or not in layer 0";
    }
    NvnTexHost *const h = nvn_tex_host(t->slot);
    if (!h || !h->ok || h->buffer) {
        return "no deko3d image";
    }
    *b = (BlTex){
        .h = h, .base = pool->mem + t->off, .texel = texel, .width = width * texel, .rows = rows};
    return NULL;
}

/* A line for each of the first 8 textures that bl_tex refuses, which stay
   with the GPU. */
static void bl_refused_log(const NvnTex *t, const NvnCopyRegion *r, const char *why)
{
    static uint32_t lines;
    static const NvnCopyRegion none;
    NvnTexHost *const h = t && t->magic == NVN_TEX_MAGIC ? nvn_tex_host(t->slot) : NULL;
    if (!h || h->read.why || __atomic_fetch_add(&lines, 1, __ATOMIC_RELAXED) >= 8) {
        return;
    }
    h->read.why = 1;
    r = r ? r : &none;
    O2N_INFO("NVN: texture %u (%dx%d, format 0x%x, target %u, %d sample(s)): its texels are "
             "still read through the GPU: %s (region %d,%d,%d %dx%dx%d)",
             t->slot, t->width, t->height, t->format, t->target, t->samples, why, r->x, r->y, r->z,
             r->width, r->height, r->depth);
}

/* nvnTextureReadTexels by the CPU, if the texture is known to allow it. */
static bool bl_cpu_read(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, void *out)
{
    BlTex b;
    const char *const refused = bl_tex(t, v, r, &b);
    if (refused) {
        bl_refused_log(t, r, refused);
        return false;
    }
    const bool known = __atomic_load_n(&b.h->read.state, __ATOMIC_ACQUIRE) == BL_CPU;
    if (known) {
        const O2nBlLevel level = {b.base, b.width, b.rows, b.h->read.tile_h};
        if (t->pool->flags & NVN_POOL_CPU_CACHED) {
            /* The CPU may still hold lines from before the GPU wrote. */
            const uint64_t tiled = o2n_bl_size(&level), all = t->storage_size;
            dcache_flush((void *)b.base, all < tiled ? all : tiled);
        }
        o2n_bl_read(&level, (uint32_t)r->x * b.texel, (uint32_t)r->y,
                    (uint32_t)r->width * b.texel, (uint32_t)r->height, out);
    }
    return known;
}

/* Whether this read, by the GPU, can settle the texture (bl_check): it takes
   all of level 0. How many bytes of the storage that needs, else 0. */
static uint64_t bl_check_span(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, BlTex *b)
{
    if (bl_tex(t, v, r, b) || __atomic_load_n(&b->h->read.state, __ATOMIC_ACQUIRE) != BL_UNKNOWN) {
        return 0;
    }
    bool whole = !r->x && !r->y && (uint32_t)r->width * b->texel == b->width &&
                 (uint32_t)r->height == b->rows;
    if (!whole || (uint64_t)b->width * b->rows > BL_CHECK_MAX) {
        return 0;
    }
    return t->storage_size < BL_CHECK_MAX ? t->storage_size : BL_CHECK_MAX;
}

/* How the CPU's reads of one storage compare with the GPU's copy of it. */
typedef struct {
    uint32_t matches;      /* block heights that gave the very same bytes */
    uint32_t tile;         /* the height that gave the most, the lowest of those */
    uint64_t same, of;     /* how many bytes that were, of all */
    bool varied;           /* the copy has more than one byte value */
} BlFit;

/* Whether n bytes at p, at least one, are not all alike. */
static bool bl_varied(const uint8_t *p, uint64_t n)
{
    return o2n_memcmp(p, p + 1, n - 1) != 0;
}

/* Reads level 0 from g_bl_raw, of which the first span bytes are there, at
   every block height from 1 to 32 GOBs, and compares it with got. */
static BlFit bl_fit(const BlTex *b, const uint8_t *got, uint64_t span)
{
    BlFit fit = {.of = (uint64_t)b->width * b->rows};
    fit.varied = bl_varied(got, fit.of);
    if (!fit.varied) {
        return fit;
    }
    for (uint32_t tile = 0; tile <= DkTileSize_ThirtyTwoGobs; tile++) {
        const O2nBlLevel level = {g_bl_raw, b->width, b->rows, tile};
        if (o2n_bl_size(&level) > span) {
            continue;
        }
        o2n_bl_read(&level, 0, 0, b->width, b->rows, g_bl_try);
        uint64_t same = 0;
        for (uint64_t i = 0; i < fit.of; i++) {
            same += g_bl_try[i] == got[i];
        }
        fit.matches += same == fit.of;
        if (same > fit.same) {
            fit.same = same;
            fit.tile = tile;
        }
    }
    return fit;
}

/* The two lines a texture can get when it is settled, each for the first 8. */
static void bl_cpu_log(const NvnTex *t, const BlTex *b, const BlFit *fit)
{
    /* With the heights deko3d was asked for: which one the GPU uses for a level
       lower than a block is not known (blocklinear.h). */
    const uint32_t set = nvn_tile_h(t);
    O2N_INFO("NVN: texture %u (%dx%d, format 0x%x): the CPU reads its texels itself from "
             "now on; blocks of %u GOB(s) gave the bytes of a GPU copy%s (the image was "
             "made with %u, or 1 for a minimal layout; %u for its height)",
             t->slot, t->width, t->height, t->format, 1u << fit->tile,
             b->width <= BL_GOB_WIDE ? " (any would: it is one GOB wide)" : "", 1u << set,
             1u << o2n_bl_level_tile_h(set, b->rows));
}

static void bl_gpu_log(const NvnTex *t, const BlFit *fit)
{
    const char *const why = !fit->varied   ? "the last check saw one byte value only"
                            : fit->matches ? "the last check fitted more than one block height"
                                           : "the last check fitted no block height";
    O2N_ERR("NVN: texture %u (%dx%d, format 0x%x): the GPU goes on copying its texels for "
            "reads: %s (best: blocks of %u GOB(s), %lu bytes of %lu the same; storage of "
            "%lu bytes)",
            t->slot, t->width, t->height, t->format, why, 1u << fit->tile,
            (unsigned long)fit->same, (unsigned long)fit->of, (unsigned long)t->storage_size);
}

/* The GPU copied level 0 to got; g_bl_raw has the first span bytes of the
   storage it came from. One block height that reads the same: the CPU reads
   this texture from now on. Several are fine if the texture is a single GOB
   wide, as they are all the same then. Otherwise (several, none, or all bytes
   alike) this check said nothing. */
static void bl_check(const NvnTex *t, const BlTex *b, const uint8_t *got, uint64_t span)
{
    NvnTexHost *const h = b->h;
    const BlFit fit = bl_fit(b, got, span);
    if (fit.matches == 1 || (fit.matches && b->width <= BL_GOB_WIDE)) {
        h->read.tile_h = (uint8_t)fit.tile;
        __atomic_store_n(&h->read.state, BL_CPU, __ATOMIC_RELEASE);
        if (COUNT(g_bl_cpu, 1) <= 8) {
            bl_cpu_log(t, b, &fit);
        }
    } else if (++h->read.tries >= BL_TRIES) {
        __atomic_store_n(&h->read.state, BL_GPU, __ATOMIC_RELEASE);
        if (COUNT(g_bl_gpu, 1) <= 8) {
            bl_gpu_log(t, &fit);
        }
    }
}

static uint32_t tex_slot(const NvnTex *t)
{
    return t->magic == NVN_TEX_MAGIC ? t->slot : 0;
}

static void copy_rows(uint8_t *dst, size_t dst_row, const uint8_t *src, size_t src_row,
                      size_t bytes, uint32_t rows)
{
    for (; rows; rows--, dst += dst_row, src += src_row) {
        o2n_memcpy(dst, src, bytes);
    }
}

static void nvnTextureWriteTexels(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                  const void *src)
{
    const uint64_t start = armGetSystemTick();
    tex_gpu_written(t, "nvnTextureWriteTexels");
    uint32_t how = TEXELS_LINEAR;
    const TexelRows to = texel_rows(t, v, r);
    if (!to.first) {
        FIRST("nvnTextureWriteTexels, by the GPU as the texture is block-linear");
        NvnCall copy = {.op = NC_TEXELS, .a = {[1] = tex_slot(t)}, .p = {v, r, src}};
        rpc(&copy);
        how = TEXELS_GPU;
    } else {
        copy_rows(to.first, t->stride, src, to.bytes, to.bytes, to.rows);
    }
    texel_count(t, r, (uint64_t)(uintptr_t)__builtin_return_address(0), false, how, start);
}

/* ReadTexels by a GPU copy on the service thread, which may settle how the
   CPU can do it the next time. */
static void read_texels_gpu(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r, void *out)
{
    NvnCall copy = {.op = NC_TEXELS, .a = {[1] = tex_slot(t), [2] = 1}, .p = {v, r}, .out = {out}};
    BlTex b;
    const uint64_t span = bl_check_span(t, v, r, &b);
    const bool check = span && !__atomic_exchange_n(&g_bl_busy, 1, __ATOMIC_ACQUIRE);
    if (check) { /* also copy the storage's first bytes */
        copy.out[1] = g_bl_raw;
        copy.a[3] = (uint64_t)(uintptr_t)b.base;
        copy.a[4] = span;
    }
    const bool done = rpc(&copy) == 0;
    if (!check) {
        return;
    }
    if (done) {
        bl_check(t, &b, out, span);
    }
    __atomic_store_n(&g_bl_busy, 0, __ATOMIC_RELEASE);
}

static void nvnTextureReadTexels(const NvnTex *t, const NvnView *v, const NvnCopyRegion *r,
                                 void *out)
{
    const uint64_t start = armGetSystemTick();
    const uint64_t lr = (uint64_t)(uintptr_t)__builtin_return_address(0);
    uint32_t how = TEXELS_LINEAR;
    const TexelRows from = texel_rows(t, v, r);
    if (from.first) {
        copy_rows(out, from.bytes, from.first, t->stride, from.bytes, from.rows);
    } else if (bl_cpu_read(t, v, r, out)) {
        how = TEXELS_TILED;
    } else {
        FIRST("nvnTextureReadTexels on a tiled texture (the GPU copies it)");
        read_texels_gpu(t, v, r, out);
        how = TEXELS_GPU;
    }
    texel_count(t, r, lr, true, how, start);
}

/* Both do the whole storage, whatever the view and region. */
static void nvnTextureInvalidateTexels(const NvnTex *t, const NvnView *view,
                                       const NvnCopyRegion *part)
{
    (void)part;
    (void)view;
    cache_flush(t->pool, t->off, t->storage_size);
}

static void nvnTextureFlushTexels(const NvnTex *t, const NvnView *view, const NvnCopyRegion *part)
{
    nvnTextureInvalidateTexels(t, view, part);
}

/* --- texture views -------------------------------------------------------------------------------- */

static void nvnTextureViewSetDefaults(NvnView *v)
{
    *v = (NvnView){0};
}

/* Each part of a view counts once its bit is in `set`. */
static void nvnTextureViewSetTarget(NvnView *v, int target)
{
    v->target = (uint8_t)target;
    v->set |= NVN_VIEW_TARGET;
}

static void nvnTextureViewSetFormat(NvnView *v, int format)
{
    v->format = (uint16_t)format;
    v->set |= NVN_VIEW_FORMAT;
}

static void nvnTextureViewSetLayers(NvnView *v, int first, int count)
{
    v->nlayers = (uint16_t)count;
    v->min_layer = (uint16_t)first;
    v->set |= NVN_VIEW_LAYERS;
}

static void nvnTextureViewSetLevels(NvnView *v, int first, int count)
{
    v->nlevels = (uint8_t)count;
    v->base_level = (uint8_t)first;
    v->set |= NVN_VIEW_LEVELS;
}

static void nvnTextureViewSetSwizzle(NvnView *v, int r, int g, int b, int a)
{
    const int channel[4] = {r, g, b, a};
    v->set |= NVN_VIEW_SWIZZLE;
    for (int i = 0; i < 4; i++) {
        v->swizzle[i] = (uint8_t)channel[i];
    }
}

static void nvnTextureViewSetDepthStencilMode(NvnView *v, int mode)
{
    v->dsmode = (uint8_t)mode;
    v->set |= NVN_VIEW_DSMODE;
}
