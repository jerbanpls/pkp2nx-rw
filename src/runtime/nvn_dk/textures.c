/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- textures and samplers, and what the diagnostics tell of them --------------- */

/* --- diagnostics: discarded textures ------------------------------------------
 *
 * nvn_discard_pool: the textures of one pool that are not render targets are
 * not drawn, and their texels need no memory. */
static uint32_t g_discard_pool;
static uint64_t g_discarded, g_discarded_bytes; /* textures left out, and their size */
static uint64_t g_discard_sweeps;

/* Whether a partial block lies under the pool's window at offset off. */
static bool window_used(const NvnPoolHost *h, uint64_t off)
{
    const uint64_t w = off >> NVN_RANGE_SHIFT;
    return h->part.win && w < h->part.nwin && h->part.win[w];
}

/* Gives the lazy memory of pool h outside GPU blocks back (its render targets
   and descriptors have blocks); how many bytes. Service thread: blocks are
   made there too, so none is being made over a chunk that goes. Nothing to
   look for without lazy memory: its chunk size reads as 1 byte then. */
static uint64_t pool_idle_drop(NvnPoolHost *h)
{
    if (!g_o2n_commit.limit) {
        return 0;
    }
    const uint64_t chunk = chunk_size(true), cpu = (uint64_t)(uintptr_t)h->cpu;
    uint64_t gone = 0;
    for (uint64_t c = (cpu + chunk - 1) & ~(chunk - 1); c + chunk <= cpu + h->size; c += chunk) {
        if (!window_used(h, c - cpu) && !window_used(h, c - cpu + chunk - 1)) {
            gone += chunks_drop(c, chunk, true);
        }
    }
    h->back.dropped += gone;
    return gone;
}

/* The pool of a texture that is not drawn gives memory back while the process
   has less than 512 MiB left: at each 16th, as that takes some ms for a large
   pool. */
static void discard_room(NvnPoolHost *h)
{
    if (g_discarded % 16 || !h->cpu) {
        return;
    }
    ProcMem mem;
    (void)process_memory(&mem);
    if (mem.used + MIB(512) <= mem.total) {
        return;
    }
    const uint64_t gone = pool_idle_drop(h);
    if (g_discard_sweeps < 8) {
        g_discard_sweeps++;
        O2N_INFO("NVN: discard pool: a sweep gave %lu MiB back, with %lu of %lu MiB used and %lu "
                 "textures discarded so far",
                 LU(gone >> 20), LU(mem.used >> 20), LU(mem.total >> 20), LU(g_discarded));
    }
}

/* --- diagnostics: what textures hold ------------------------------------------ */

/* Textures alike in all of these are one kind. The table has the kinds with
   the most storage; `from` is where the game made the first of a kind, the
   call first and its callers behind it. The service thread writes it. The
   supervisor reads it for the census too, where a torn read only spoils a
   line. */
#define TOP_SHOWN 24 /* in a report */
typedef struct {
    int32_t w, h, d; /* the size of level 0 */
    int32_t levels;
    uint32_t format, flags, target, pool;
} TexKind;
_Static_assert(sizeof(TexKind) == 32, "no gaps: compared as bytes");
typedef struct {
    TexKind is;
    uint32_t count;
    uint64_t bytes;
    uint64_t from[1 + NVN_TEX_CALLERS];
} KindRow;
static struct {
    uint32_t n;       /* rows in use */
    uint32_t changes; /* worth another report, */
    uint32_t told;    /* and how many the last one had */
    KindRow row[NVN_TOP_KINDS];
} g_kinds;

/* The row of a kind; NVN_TOP_KINDS if it has none. */
static uint32_t kind_find(const TexKind *k)
{
    for (uint32_t i = 0; i < g_kinds.n; i++) {
        if (!memcmp(&g_kinds.row[i].is, k, sizeof(*k))) {
            return i;
        }
    }
    return NVN_TOP_KINDS;
}

/* A row for a new kind: a free one, or that of the smallest if this one has
   more bytes; else NVN_TOP_KINDS. */
static uint32_t kind_place(uint64_t bytes)
{
    if (g_kinds.n < NVN_TOP_KINDS) {
        return g_kinds.n++;
    }
    const KindRow *least = g_kinds.row;
    for (const KindRow *r = least + 1; r < g_kinds.row + NVN_TOP_KINDS; r++) {
        least = r->bytes < least->bytes ? r : least;
    }
    return least->bytes < bytes ? (uint32_t)(least - g_kinds.row) : NVN_TOP_KINDS;
}

/* Row i starts over with a kind. Its textures that were freed are counted from
   here on, by those that have the new gen (nvn.c). */
static void kind_start(uint32_t i, const KindRow *first)
{
    g_kinds.row[i] = *first;
    __atomic_store_n(&g_nvn_top.freed_bytes[i], 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_nvn_top.freed[i], 0, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_nvn_top.gen[i], 1, __ATOMIC_RELAXED);
}

/* Counts the new texture h, t in the game, with its bytes of storage; h gets
   its row. from: where the game made it and, if known, the callers of that. */
static void kind_count(NvnTexHost *h, const NvnTex *t, uint64_t bytes, uint64_t from,
                       const uint64_t *callers)
{
    KindRow k = {.is = {t->width, t->height, t->depth, t->levels, t->format, t->flags, t->target,
                        h->pool},
                 .count = 1,
                 .bytes = bytes,
                 .from = {from}};
    uint32_t at = kind_find(&k.is);
    if (at < NVN_TOP_KINDS) {
        g_kinds.row[at].count++;
        g_kinds.row[at].bytes += bytes;
        g_kinds.changes += bytes >= MIB(1); /* smaller ones are no news */
    } else if ((at = kind_place(bytes)) < NVN_TOP_KINDS) {
        if (callers) {
            memcpy(&k.from[1], callers, sizeof(k.from) - sizeof(k.from[0]));
        }
        kind_start(at, &k);
        g_kinds.changes++;
    } else {
        return; /* all rows have larger ones */
    }
    h->top_kind = (uint16_t)(at + 1);
    h->top_gen = (uint16_t)RLX(g_nvn_top.gen[at]);
}

/* The game's callers of a kind's first texture: "a < b < c". */
static void top_from(const KindRow *k, char *s, size_t n)
{
    size_t at = 0;
    for (uint32_t i = 0; i <= NVN_TEX_CALLERS && at < n - 1; i++) {
        if (i) {
            if (!k->from[i]) {
                break;
            }
            at += (size_t)o2n_snprintf(s + at, n - at, " < ");
            at = at < n - 1 ? at : n - 1;
        }
        o2n_gate_describe(k->from[i], s + at, n - at);
        at += strlen(s + at);
    }
}

/* What the textures of a kind hold. */
typedef struct {
    uint32_t row, made_n, live_n;
    uint64_t made, live; /* bytes */
} KindHolds;

static KindHolds kind_holds(uint32_t i)
{
    const uint32_t gone_n = RLX(g_nvn_top.freed[i]);
    const uint64_t gone = RLX(g_nvn_top.freed_bytes[i]);
    KindHolds k = {.row = i, .made_n = g_kinds.row[i].count, .made = g_kinds.row[i].bytes};
    k.live_n = k.made_n > gone_n ? k.made_n - gone_n : 0;
    k.live = k.made > gone ? k.made - gone : 0;
    return k;
}

/* The TOP_SHOWN kinds that hold the most now, if any changed since. */
static void top_kinds_log(void)
{
    if (g_kinds.told == g_kinds.changes) {
        return;
    }
    g_kinds.told = g_kinds.changes;
    KindHolds top[TOP_SHOWN + 1]; /* in order; the last is only to push one out */
    uint32_t n = 0;
    for (uint32_t row = 0; row < g_kinds.n; row++) {
        const KindHolds k = kind_holds(row);
        uint32_t at = n;
        for (; at && (k.live > top[at - 1].live ||
                      (k.live == top[at - 1].live && k.made > top[at - 1].made));
             at--) {
            top[at] = top[at - 1];
        }
        top[at] = k;
        n += n < TOP_SHOWN;
    }
    for (const KindHolds *s = top; s < top + n; s++) {
        const TexKind *const k = &g_kinds.row[s->row].is;
        char from[48 * (NVN_TEX_CALLERS + 1)];
        top_from(&g_kinds.row[s->row], from, sizeof(from));
        O2N_INFO("memory: texture kind %u: %u live of %u made, %dx%dx%d with %d level(s), format "
                 "0x%x, flags 0x%x, target %u, pool %u; %lu MiB live, %lu MiB made; first from %s",
                 (uint32_t)(s - top) + 1, s->live_n, s->made_n, k->w, k->h, k->d, k->levels,
                 k->format, k->flags, k->target, k->pool, LU(s->live >> 20), LU(s->made >> 20),
                 from);
    }
}

/* The GPU driver's memory for this process (gfx_service.c), if it changed. */
static void nv_mem_log(void)
{
    static O2nNvText told;
    const O2nNvText now = o2n_nv_status_text();
    if (strcmp(now.s, told.s) == 0) {
        return;
    }
    told = now;
    if (!g_map_quick) {
        O2N_INFO("memory: the GPU driver has %s; %lu memory blocks were made for the GPU", now.s,
                 LU(g_nvn_blocks_made));
    } else {
        O2N_INFO("memory: the GPU driver has %s; %lu memory blocks were made for the GPU; "
                 "gpu_map_quick tried %u small maps without a wait, of which the kernel refused "
                 "%u, made after one",
                 now.s, LU(g_nvn_blocks_made), RLX(g_map_quick_n), RLX(g_map_quick_back));
    }
}

/* What the Texture size setting has done, if it did more since. */
static void cut_log(void)
{
    static uint64_t told;
    const uint64_t n = RLX(g_cut.textures);
    if (n == told) {
        return;
    }
    told = n;
    O2N_INFO("memory: texture_size: %lu textures are drawn at most %u pixels on a side; %lu MiB of "
             "larger levels are left out and %lu MiB of that given back; %u copies or targets of "
             "such levels were skipped, and %u textures lie over them",
             LU(n), o2n_nvn_texture_size(), LU(RLX(g_cut.bytes) >> 20),
             LU(RLX(g_cut.given) >> 20), RLX(g_cut.refused), RLX(g_cut.over));
}

/* The status lines on the memory of pools and textures, each if it has news. */
static void pools_status_log(void)
{
    gb_status_log();
    cut_log();
    nv_mem_log();
    top_kinds_log();
}

/* --- diagnostics: sizes of render targets and viewports ------------------------- */

/* A size in texels. */
typedef struct {
    uint32_t w, h;
} Size2;

static inline bool size_same(Size2 a, Size2 b)
{
    return a.w == b.w && a.h == b.h;
}

static inline uint64_t size_area(Size2 s)
{
    return (uint64_t)s.w * s.h;
}

/* Pairs of sizes, each to be logged once. True: this one is new, and there
   was room for it (max). */
#define SIZE_PAIRS_MAX 24u
typedef struct {
    uint32_t n;
    Size2 pair[SIZE_PAIRS_MAX][2];
} SizePairs;
static bool size_pair_new(SizePairs *seen, uint32_t max, Size2 a, Size2 b)
{
    if (seen->n >= max) {
        return false;
    }
    for (uint32_t i = 0; i < seen->n; i++) {
        if (size_same(seen->pair[i][0], a) && size_same(seen->pair[i][1], b)) {
            return false;
        }
    }
    Size2 *const to = seen->pair[seen->n++];
    to[0] = a;
    to[1] = b;
    return true;
}

static inline uint32_t level_side(uint32_t side, uint32_t level)
{
    return side >> level ? side >> level : 1;
}

/* The size of the level a target is bound at; 0x0 for no texture. */
static Size2 target_size(const RecTarget *t)
{
    const NvnTexHost *const h = nvn_tex_host(t->tex);
    const uint32_t level = view_part(&t->view).level;
    if (!h || level >= 16) {
        return (Size2){0, 0};
    }
    return (Size2){level_side(h->width, level), level_side(h->height, level)};
}

/* Targets of different sizes were bound together: colour 0, of size `first`,
   and colour `which`, or the depth target (-1). The GPU draws only where all
   of them are, so this shows a pass where a profile option (o2n/config.h)
   changed the size of only some. */
static void rt_mismatch(Size2 first, Size2 other, int which)
{
    static SizePairs seen;
    if (!size_pair_new(&seen, 8, first, other)) {
        return;
    }
    char name[24] = "depth";
    if (which >= 0) {
        snprintf(name, sizeof(name), "colour %d", which);
    }
    O2N_INFO("NVN: the game bound render targets that differ in size: colour 0 is %ux%u, %s is "
             "%ux%u", first.w, first.h, name, other.w, other.h);
}

/* The bound targets' size, and whether they are colour with depth. */
static Size2 g_rt;
static bool g_rt_scene;

/* The size the scene is drawn at, for the frame pacing summary: a dynamic
   resolution goes on long after the pairs of viewport_note are full. In a frame it
   is the viewport most draws used, on targets with colour and depth 320 or
   wider: depth alone is a shadow map, which can be larger than the scene,
   and colour alone a post effect, the interface or a movie at the output
   size. The largest viewport would not do, as one pass over the whole target
   (occlusion blur, stencil fill) makes that the target's size in all frames;
   it only counts in a frame without draws. Service thread. */
#define SCENE_MIN_W 320
#define SCENE_SIZES 4 /* told apart in a frame; a scene has one or two */
typedef struct {
    uint32_t frames;
    Size2 min, max, last;
} SceneSummary;
static struct {
    struct {
        Size2 size;
        uint32_t draws; /* 0: free, and so are those after it */
    } drawn[SCENE_SIZES]; /* in this frame */
    Size2 largest;        /* of its viewports */
    SceneSummary sum;     /* of the frames since the last summary */
} g_scene_size;

/* The part of the bound targets that a viewport covers; 0x0 if they are none
   of the scene's. */
static inline Size2 scene_part(Size2 port)
{
    if (!g_rt_scene || g_rt.w < SCENE_MIN_W) {
        return (Size2){0, 0};
    }
    return (Size2){port.w < g_rt.w ? port.w : g_rt.w, port.h < g_rt.h ? port.h : g_rt.h};
}

/* For each draw. */
static inline void scene_draw_note(const DkViewport *port)
{
    if (!g_rt_scene || port->width < 1.0f || port->height < 1.0f) {
        return;
    }
    const Size2 part = scene_part((Size2){(uint32_t)port->width, (uint32_t)port->height});
    for (uint32_t i = 0; part.w && i < SCENE_SIZES; i++) {
        if (!g_scene_size.drawn[i].draws) {
            g_scene_size.drawn[i].size = part;
        } else if (!size_same(g_scene_size.drawn[i].size, part)) {
            continue;
        }
        g_scene_size.drawn[i].draws++;
        return;
    }
}

/* At the end of a frame: its scene size goes into the summary. */
static void scene_frame_end(void)
{
    Size2 scene = g_scene_size.largest;
    uint32_t most = 0; /* among equals the size that was drawn at first */
    for (uint32_t i = 0; i < SCENE_SIZES; i++) {
        if (g_scene_size.drawn[i].draws > most) {
            most = g_scene_size.drawn[i].draws;
            scene = g_scene_size.drawn[i].size;
        }
        g_scene_size.drawn[i].draws = 0;
    }
    g_scene_size.largest = (Size2){0, 0};
    if (!scene.w) {
        return; /* nothing of the scene in this frame */
    }
    SceneSummary *const sum = &g_scene_size.sum;
    if (!sum->frames++ || size_area(scene) < size_area(sum->min)) {
        sum->min = scene;
    }
    if (size_area(scene) > size_area(sum->max)) {
        sum->max = scene;
    }
    sum->last = scene;
}

/* The summary so far; the next one starts. */
static SceneSummary scene_summary_take(void)
{
    const SceneSummary sum = g_scene_size.sum;
    g_scene_size.sum = (SceneSummary){0};
    return sum;
}

/* A viewport was set. Each new pair of viewport and target size is logged:
   with render targets made smaller than the game asks, its viewports have to
   follow, or the picture is cut off. */
static void viewport_note(Size2 port)
{
    static SizePairs seen;
    const Size2 part = scene_part(port);
    if (size_area(part) > size_area(g_scene_size.largest)) {
        g_scene_size.largest = part;
    }
    if (g_rt.w && size_pair_new(&seen, SIZE_PAIRS_MAX, port, g_rt)) {
        O2N_INFO("NVN: a viewport of %ux%u, a render target of %ux%u%s", port.w, port.h, g_rt.w,
                 g_rt.h, size_same(port, g_rt) ? "" : " (not the same size)");
    }
}

/* --- textures: nvnTextureInitialize ----------------------------------------------- */

/* Puts the texture `is` into a free slot of block b of the table, which is
   there. The slot's index in the table, or that of the next block's first if
   all are taken. */
static uint32_t tex_slot_fill(uint32_t b, NvnTexHost *is)
{
    static uint32_t gen;
    const uint32_t end = (b + 1) * NVN_TEX_BLOCK;
    uint32_t at = b * NVN_TEX_BLOCK;
    at = g_tex_slots.low > at ? g_tex_slots.low : at;
    o2n_spin_lock(&g_nvn.lock);
    NvnTexHost *const block = g_nvn.tex[b];
    while (at < end && block[at % NVN_TEX_BLOCK].used) {
        at++;
    }
    if (at < end) {
        gen += gen == UINT32_MAX ? 2 : 1; /* never 0 */
        is->gen = gen;
        block[at % NVN_TEX_BLOCK] = *is;
        g_tex_slots.low = at + 1;
    }
    o2n_spin_unlock(&g_nvn.lock);
    return at;
}

/* A slot for the texture `is`; 0: none. Only this thread makes the table's
   blocks, before it takes the lock: that is never held over an allocation. */
static uint32_t tex_slot_take(NvnTexHost *is)
{
    for (uint32_t b = g_tex_slots.low / NVN_TEX_BLOCK; b < NVN_TEX_BLOCKS; b++) {
        if (!g_nvn.tex[b]) {
            NvnTexHost *const block = calloc(NVN_TEX_BLOCK, sizeof(*block));
            if (!block) {
                return 0;
            }
            __atomic_store_n(&g_nvn.tex[b], block, __ATOMIC_RELEASE);
        }
        const uint32_t at = tex_slot_fill(b, is);
        if (at / NVN_TEX_BLOCK == b) {
            return at + 1;
        }
    }
    return 0;
}

/* Bytes in a texel of a buffer texture; 0 for a format the replay cannot
   read from a buffer. */
static uint8_t texbuf_bpp(uint32_t format)
{
    const O2nNvnFormat *f = o2n_nvn_format(format);
    const O2nBlock b = o2n_dk_block(f ? f->image : 0);
    return b.bytes <= 16 && b.w == 1 && b.h == 1 ? b.bytes : 0;
}

/* Its array layers (faces of a cube, slices of a 3D texture). */
static uint32_t tex_layers(const NvnTex *t)
{
    bool partial = false;
    const uint32_t depth = o2n_nvn_dk_depth(t->target, t->depth, &partial);
    switch (t->target) {
    case NVN_TARGET_CUBEMAP:
        return 6;
    case NVN_TARGET_CUBEMAP_ARRAY:
        return depth * 6;
    case NVN_TARGET_1D_ARRAY:
    case NVN_TARGET_2D_ARRAY:
    case NVN_TARGET_2D_MULTISAMPLE_ARRAY:
    case NVN_TARGET_3D:
        return depth;
    default:
        return 1;
    }
}

/* What the replay has to know of the game's texture t, with or without an
   image. */
static NvnTexHost tex_describe(const NvnTex *t)
{
    const uint32_t made = t->levels > 0 ? (uint32_t)t->levels : 1;
    const uint32_t levels = made > t->cut ? made - t->cut : 1;
    const int samples = t->samples > 16 ? 16 : t->samples;
    const bool buffer = t->target == NVN_TARGET_BUFFER;
    const NvnPool *const pool = t->pool;
    NvnTexHost h = {
        .used = 1,
        .format = t->format,
        .target = (uint8_t)t->target,
        .buffer = buffer,
        .tbuf_bpp = buffer ? texbuf_bpp(t->format) : 0,
        .width = t->width > 0 ? (uint32_t)t->width : 1,
        .height = t->height > 0 ? (uint32_t)t->height : 1,
        .full_w = t->full_w,
        .full_h = t->full_h,
        .levels = (uint8_t)(levels > 255 ? 255 : levels),
        .layers = tex_layers(t),
        .samples = (uint8_t)(samples > 1 ? samples : 1),
        .dsmode = t->dsmode,
        .has_swizzle = t->has_swizzle,
        .pool = pool && pool->magic == NVN_POOL_MAGIC ? pool->slot : 0,
        .poff = t->off,
    };
    memcpy(h.swizzle, t->swizzle, sizeof(h.swizzle));
    return h;
}

/* A texture in the making. */
typedef struct {
    const NvnTex *t;
    NvnTexHost *h;
    NvnPoolHost *ph;
    const DkImageLayout *layout; /* of its image, without the levels left out */
    uint64_t size;               /* of the storage the game knows */
    uint64_t lead, isize;        /* the levels left out, and the image behind them */
    uint32_t slot;
    bool off_page;               /* a depth texture not on a 64 KiB page of its pool */
} TexNew;

/* Counts it in its pool's census. */
static void tex_census(const TexNew *n)
{
    NvnCensus *k = nvn_census(n->t->pool);
    const uint32_t side = n->h->width > n->h->height ? n->h->width : n->h->height;
    uint32_t cls = 0;
    while (cls + 1 < NVN_CENSUS_SIDES && (256u << cls) < side) {
        cls++;
    }
    k->tex++;
    k->tex_bytes += n->size;
    k->side_bytes[cls] += n->size;
    if (n->t->levels > 1) {
        k->tex_mipped_bytes += n->size;
    }
    if (n->t->flags & NVN_TEX_COMPRESSIBLE) {
        k->tex_compressible_bytes += n->size;
    }
    const uint64_t end = (uint64_t)n->t->off + n->size;
    if (n->t->off >= 0 && end > k->tex_high) {
        k->tex_high = end;
    }
}

/* nvn_discard_pool: whether it is one that is not drawn. */
static bool tex_discard(const TexNew *n)
{
    const NvnTex *t = n->t;
    if (n->h->pool != g_discard_pool ||
        (t->flags & (NVN_TEX_COMPRESSIBLE | NVN_TEX_DISPLAY | NVN_TEX_LINEAR_RENDER_TARGET))) {
        return false;
    }
    g_discarded_bytes += n->size;
    if (++g_discarded == 1) {
        O2N_INFO("NVN: nvn_discard_pool: pool %u's textures are not drawn unless they are render "
                 "targets; here is the first, %dx%d in format 0x%x",
                 n->h->pool, t->width, t->height, t->format);
    }
    discard_room(n->ph);
    return true;
}

/* Whether an image can start at its offset.
   deko3d gives a block's whole 64 KiB pages the kind a depth texture needs,
   so such a texture has to start on one, and the alignment nvn.c tells the
   game says so. But the game may align the texture's CPU address, which on
   a Switch 2 is the pool's GPU address too: in a pool that starts inside a
   64 KiB page the texture then starts inside a page of the block. The
   runtime's own image mappings take that, if the self-test at boot found it
   to work (g_nvn_tested.ximg_offpage): only in the depth mapping do the pages it
   lies in get its kind (nvn_vpool.c). Each kind of depth has a mapping of
   its own, so two kinds can share a page. */
static bool tex_offset_ok(TexNew *n, uint32_t align)
{
    const int64_t off = n->t->off;
    n->off_page = (off & (align - 1)) != 0;
    if (!n->off_page) {
        return true;
    }
    const uint8_t tested = __atomic_load_n(&g_nvn_tested.ximg_offpage, __ATOMIC_ACQUIRE);
    const char *why;
    if (align != O2N_VMAP_PAGE || (off & 0x1FF)) {
        why = "no image can start there";
    } else if (tested == 2) {
        why = "depth textures like this failed in the self-test at boot";
    } else if (!own_images()) {
        why = "this kind needs image mappings made by the runtime, which are turned off";
    } else if (tested != 1 && tested != 3) {
        why = "the self-test at boot had no depth texture like this";
    } else {
        return true;
    }
    ONCE("NVN: a texture not drawn: its place 0x%lx in the pool, for format 0x%x, should be a "
         "multiple of 0x%x (%s)",
         LU(off), n->t->format, align, why);
    return false;
}

/* The block a texture's image lies in. */
typedef struct {
    DkMemBlock mb;
    uint64_t lo, size, gpu; /* the pool offsets it is over, from its GPU address */
    struct NvnXImg **ximg;  /* the runtime's image mappings of it, NULL: it has deko3d's */
} TexHome;

/* The block over the whole pool if there is one, else a partial one over the
   image (made if needed; a shader code pool only has such). mb NULL: not
   possible. */
static TexHome tex_home(const TexNew *n)
{
    NvnPoolHost *ph = n->ph;
    early_settle(n->h->pool, !n->t->cut);
    if (ph->state == 1 && ph->mb) {
        return (TexHome){ph->mb, 0, ph->size, ph->gpu, ph->noimage ? &ph->ximg : NULL};
    }
    NvnRange *r = range_get(n->h->pool, (uint64_t)n->t->off + n->lead, n->isize);
    if (!r) {
        return (TexHome){0};
    }
    return (TexHome){r->mb, r->lo, r->hi - r->lo, r->gpu, r->image ? NULL : &r->ximg};
}

/* The image is made, at pitch address gpu. */
static void tex_made(const TexNew *n, NvnCall *c, uint64_t gpu)
{
    n->h->gpu = gpu;
    n->h->bytes = n->size;
    n->h->ibytes = n->isize;
    c->a[2] = gpu;
}

/* Nobody reads the levels it left out any more: their memory goes. */
static void tex_cut_done(const TexNew *n)
{
    if (!n->h->cut || !n->lead || __atomic_load_n(&g_nvn_tested.cut, __ATOMIC_ACQUIRE) == 3) {
        return;
    }
    __atomic_add_fetch(&g_cut.textures, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_cut.bytes, n->lead, __ATOMIC_RELAXED);
    cut_drop(n->ph, (PoolPart){n->h->pool, (uint64_t)n->t->off, n->lead});
}

/* Logs where the image of a depth texture is, for a GPU fault on a write in a
   depth mapping. */
static void tex_depth_note(const TexNew *n, const TexHome *in)
{
    static uint32_t told;
    const NvnTexHost *h = n->h;
    const O2nNvnFormat *f = o2n_nvn_format(n->t->format);
    if (!f || !(f->flags & O2N_FMT_DEPTH) || told >= 1024) {
        return;
    }
    told++;
    O2N_INFO("NVN: depth texture %u: %ux%u, format 0x%x, pool %u at offset 0x%lx, 0x%lx bytes; its "
             "image is at GPU 0x%lx, in the mapping 0x%lx to 0x%lx%s; submits before it: "
             "%lu",
             n->slot, h->width, h->height, h->format, h->pool, LU(n->t->off), LU(n->isize),
             LU(tex_img_gpu(h)), LU(in->lo), LU(in->lo + in->size),
             n->off_page ? " (which is not the start of a 64 KiB page there)" : "",
             LU(o2n_nvn_submits_all()));
}

/* The image of a texture in a virtual pool. */
static void tex_image_virtual(const TexNew *n, NvnCall *c)
{
    NvnTexHost *h = n->h;
    if (n->off_page) {
        ONCE("NVN: a depth texture not drawn: depth needs whole 64 KiB pages, and it lies at 0x%lx "
             "in virtual memory pool %u",
             LU(n->t->off), h->pool);
        return;
    }
    const uint64_t at = (uint64_t)n->t->off + n->lead;
    const uint32_t errors = g_dk_errors;
    h->ok = o2n_nvn_vtex(&h->img, n->layout, h->pool, at) && g_dk_errors == errors;
    if (!h->ok) {
        ONCE("NVN: a texture not drawn: there is no image for it in virtual memory pool %u, offset "
             "0x%lx",
             h->pool, LU(n->t->off));
        return;
    }
    tex_made(n, c, n->ph->gpu + at);
}

/* A texture got no image, mostly for want of memory at this moment. The game is
   told that all is well and nobody tries again: it stays undrawn until the
   game makes it anew. How many there are tells whether that is what a player
   sees. The first ones are told, then at each power of two. */
static void tex_lost(const TexNew *n, const char *why)
{
    static uint32_t lost;
    static uint64_t bytes;
    bytes += n->size;
    if (++lost > 4 && (lost & (lost - 1))) {
        return;
    }
    const NvnTexHost *const h = n->h;
    O2N_ERR("NVN: texture %u (%ux%u, format 0x%x) is not drawn as long as it lives: %s (pool %u, "
            "flags 0x%x, offset 0x%lx, 0x%lx bytes); %u such textures so far, %lu KiB",
            n->slot, h->width, h->height, h->format, why, h->pool, n->ph->flags, LU(n->t->off),
            LU(n->size), lost, LU(bytes >> 10));
}

/* The image of any other. */
static void tex_image(const TexNew *n, NvnCall *c)
{
    NvnTexHost *h = n->h;
    const uint64_t off = (uint64_t)n->t->off;
    const TexHome in = tex_home(n);
    if (!in.mb) {
        tex_lost(n, "no GPU block lies under its storage");
        return;
    }
    const uint64_t at = off + n->lead - in.lo;
    if (!in.ximg) {
        if (n->off_page) {
            ONCE("NVN: a depth texture not drawn: it lies at 0x%lx in its pool, within a 64 KiB "
                 "page, and in the mappings deko3d made for images there depth needs a whole one",
                 LU(off));
            return;
        }
        const uint32_t errors = g_dk_errors;
        dkImageInitialize(&h->img, n->layout, in.mb, (uint32_t)at);
        h->ok = g_dk_errors == errors;
        tex_made(n, c, in.gpu + at);
        if (h->ok) {
            tex_cut_done(n);
        }
        return;
    }
    if (!*in.ximg) {
        *in.ximg = o2n_nvn_ximg_create(h->pool, in.mb, n->ph->cpu + in.lo, in.size, n->ph->flags);
    }
    const uint32_t errors = g_dk_errors;
    h->ok = *in.ximg && o2n_nvn_ximg_tex(&h->img, n->layout, h->pool, *in.ximg, in.gpu, at) &&
            g_dk_errors == errors;
    if (!h->ok) {
        tex_lost(n, "no image could be made in its block");
        return;
    }
    tex_made(n, c, in.gpu + at);
    tex_cut_done(n);
    tex_depth_note(n, &in);
}

/* p[0] the game's texture, p[1] and a[3] its callers; out: a[0] the slot,
   a[1] the size of the storage, a[2] its GPU address. One without an image
   is no error: the game goes on, and what uses it is not drawn. */
static uint32_t tex_init(NvnCall *c)
{
    const NvnTex *t = c->p[0];
    if (!device_ready()) {
        return k_fail;
    }
    NvnTexHost is = tex_describe(t);
    const uint32_t slot = tex_slot_take(&is);
    if (!slot) {
        ONCE("NVN: a texture gets no slot: all %u are in use, or there is no memory for more of "
             "them",
             NVN_TEX_BLOCK * NVN_TEX_BLOCKS);
        return k_fail;
    }
    NvnTexHost *const h = nvn_tex_host(slot);
    c->a[0] = slot;
    c->a[1] = 0;
    DkImageLayout whole, rest;
    if (!o2n_nvn_layout(t, &whole)) {
        ONCE("NVN: deko3d has no image for texture format 0x%x (target %u); draws go without "
             "textures of that kind",
             t->format, t->target);
        return 0;
    }
    const uint64_t size = dkImageLayoutGetSize(&whole);
    c->a[1] = size;
    c->a[2] = 0;
    TexNew n = {.t = t, .h = h, .layout = &whole, .size = size, .isize = size, .slot = slot};
    if (t->cut) {
        /* Without its first levels (texture_size). The game still has the
           whole size, and the image is the end of that. */
        if (!o2n_nvn_layout_cut(t, &rest) || dkImageLayoutGetSize(&rest) >= size) {
            ONCE("NVN: no image could be made for a texture that texture_size cut down; draws go "
                 "without it");
            return 0;
        }
        n.layout = &rest;
        n.isize = dkImageLayoutGetSize(&rest);
        n.lead = size - n.isize;
        h->cut = t->cut;
        h->width = level_side(h->width, t->cut);
        h->height = level_side(h->height, t->cut);
    }
    if (!h->pool) {
        ONCE("NVN: a texture came without a memory pool; draws go without it");
        return 0;
    }
    n.ph = &g_nvn.pools[h->pool - 1];
    kind_count(h, t, size, c->a[3], c->p[1]);
    tex_census(&n);
    if (tex_discard(&n)) {
        return 0;
    }
    if (t->off < 0 || (uint64_t)t->off + size > n.ph->size) {
        ONCE("NVN: a texture reaches past its pool's end: offset 0x%lx, size 0x%lx, pool of 0x%lx "
             "bytes",
             LU(t->off), LU(size), LU(n.ph->size));
        return 0;
    }
    if (!tex_offset_ok(&n, dkImageLayoutGetAlignment(&whole))) {
        return 0;
    }
    if (!t->cut && n.ph->back.cut_hi && (uint64_t)t->off < n.ph->back.cut_hi &&
        (uint64_t)t->off + size > n.ph->back.cut_lo &&
        __atomic_fetch_add(&g_cut.over, 1, __ATOMIC_RELAXED) < 4) {
        O2N_INFO("NVN: in memory pool %u (+ 0x%lx) a texture of %ux%u, format 0x%x, was put where "
                 "texture_size had cut levels off another one: that part of it is all zero",
                 h->pool, LU(t->off), h->width, h->height, h->format);
    }
    if (!n.ph->state && (n.ph->flags & NVN_POOL_VIRTUAL)) {
        pool_ready(h->pool); /* for its address range */
    }
    if (n.ph->virt.pool) {
        tex_image_virtual(&n, c);
    } else {
        tex_image(&n, c);
    }
    return 0;
}

/* --- samplers ---------------------------------------------------------------------- */

static float g_max_aniso;
static float g_surface_bias;

/* Counts what the game asked for: 1, 2, 4, 8, and 16 or more. */
static void aniso_count(float asked)
{
    static uint32_t by[5], all;
    uint32_t k = 0;
    for (float step = 2.0f; k < 4 && asked >= step; step *= 2.0f) {
        k++;
    }
    all++;
    if (++by[k] == 1 || !(all & (all - 1))) {
        O2N_INFO("NVN: after %u samplers, how many the game wanted with which anisotropic filter: "
                 "1x %u, 2x %u, 4x %u, 8x %u, 16x %u%s",
                 all, by[0], by[1], by[2], by[3], by[4],
                 g_max_aniso > 0.0f ? " (capped by gpu_max_anisotropy)" : "");
    }
}

/* The sampler states the game used, byte by byte, up to SAMPLER_LOG. */
enum { SAMPLER_LOG = 48 };
static struct {
    uint32_t n;
    NvnSamplerParams state[SAMPLER_LOG];
} g_samplers;

/* Its number, from 1, if it is a new one; else 0. */
static uint32_t sampler_new(const NvnSamplerParams *p)
{
    for (uint32_t i = 0; i < g_samplers.n; i++) {
        if (!memcmp(&g_samplers.state[i], p, sizeof(*p))) {
            return 0;
        }
    }
    if (g_samplers.n == SAMPLER_LOG) {
        return 0;
    }
    g_samplers.state[g_samplers.n] = *p;
    return ++g_samplers.n;
}

/* Logs each of those once: wrong filtering or wrapping on the screen starts
   here. */
static void sampler_log(const NvnSamplerParams *p)
{
    const uint32_t number = sampler_new(p);
    if (!number) {
        return;
    }
    uint32_t border[4];
    _Static_assert(sizeof(border) == sizeof(p->border), "words of a border colour");
    memcpy(border, p->border, sizeof(border));
    O2N_INFO("NVN: sampler state %u: filter min %u mag %u, wrap %u %u %u, compare mode %u func %u, "
             "reduction %u; times 100: lod %d..%d, bias %d; anisotropy %d; border %08x %08x %08x "
             "%08x",
             number, p->min_filter, p->mag_filter, p->wrap_s, p->wrap_t, p->wrap_r,
             p->compare_mode, p->compare_func, p->reduction, (int)(p->lod_min * 100.0f),
             (int)(p->lod_max * 100.0f), (int)(p->lod_bias * 100.0f), (int)p->aniso, border[0],
             border[1], border[2], border[3]);
}

/* deko3d's wrap modes and filters by NVN's numbers. */
static DkWrapMode sampler_wrap(uint32_t nvn)
{
    switch (nvn % 8) {
    case 1:
        return DkWrapMode_Repeat;
    case 2:
        return DkWrapMode_MirrorClamp;
    case 3:
        return DkWrapMode_MirrorClampToEdge;
    case 4:
        return DkWrapMode_MirrorClampToBorder;
    case 5:
        return DkWrapMode_ClampToBorder;
    case 6:
        return DkWrapMode_MirroredRepeat;
    case 7:
        return DkWrapMode_ClampToEdge;
    default:
        return DkWrapMode_Clamp;
    }
}

/* The filters go nearest, linear for each of: no levels, the nearest level,
   between two. Past the last is as the last. */
static void sampler_min_filter(DkSampler *s, uint32_t nvn)
{
    static const uint8_t k_mip[3] = {DkMipFilter_None, DkMipFilter_Nearest, DkMipFilter_Linear};
    nvn = nvn < 5 ? nvn : 5;
    s->minFilter = nvn % 2 ? DkFilter_Linear : DkFilter_Nearest;
    s->mipFilter = (DkMipFilter)k_mip[nvn / 2];
}

/* The anisotropy the game asked for, under gpu_max_anisotropy. */
static float sampler_aniso(float asked)
{
    const float a = asked < 1.0f ? 1.0f : asked;
    aniso_count(a);
    return g_max_aniso > 0.0f && a > g_max_aniso ? g_max_aniso : a;
}

/* The game asks for anisotropy on the surfaces of its world only, not on menus,
   shadows or the picture's own steps. */
static float sampler_bias(const NvnSamplerParams *p)
{
    const bool surface = p->aniso > 1.0f && p->min_filter >= 4 && !p->compare_mode;
    return surface ? p->lod_bias + g_surface_bias : p->lod_bias;
}

/* p[0] the game's sampler, out[0] its descriptor. */
static uint32_t sampler_desc(NvnCall *c)
{
    const NvnSamplerParams *const p = c->p[0];
    sampler_log(p);
    DkSampler s = {
        .magFilter = p->mag_filter ? DkFilter_Linear : DkFilter_Nearest,
        .wrapMode = {sampler_wrap(p->wrap_s), sampler_wrap(p->wrap_t), sampler_wrap(p->wrap_r)},
        .lodClampMin = p->lod_min,
        .lodClampMax = p->lod_max,
        .lodBias = sampler_bias(p),
        .lodSnap = 0.0f, /* deko3d's default; NVN has no such thing */
        .compareEnable = p->compare_mode != 0,
        /* The same numbers, 1 to 8. */
        .compareOp = p->compare_func - 1u < 8u ? (DkCompareOp)p->compare_func : DkCompareOp_Less,
        .maxAnisotropy = sampler_aniso(p->aniso),
        .reductionMode = (DkSamplerReduction)(p->reduction > 2 ? 0 : p->reduction),
    };
    sampler_min_filter(&s, p->min_filter);
    /* The words as they are: floats, or integers from the i and ui setters. */
    _Static_assert(sizeof(s.borderColor) == sizeof(p->border), "words of a border colour");
    memcpy(s.borderColor, p->border, sizeof(s.borderColor));
    dkSamplerDescriptorInitialize(c->out[0], &s);
    return 0;
}
