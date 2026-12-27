/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- memory pools --------------------------------------------------------------------------- */

static void nvnMemoryPoolBuilderSetDefaults(NvnPoolBuilder *b)
{
    FIRST_CALL();
    BUILDER_RESET(b);
    b->flags = NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_CACHED;
}
SETTER(nvnMemoryPoolBuilderSetDevice, NvnPoolBuilder, void *, dev)
SETTER(nvnMemoryPoolBuilderSetFlags, NvnPoolBuilder, int, flags)

static void nvnMemoryPoolBuilderSetStorage(NvnPoolBuilder *b, void *m, size_t n)
{
    b->mem = m;
    b->size = n;
}

/* NC_POOL_BLOCK's second argument. */
enum { POOL_MAKE = 0, POOL_DESTROY = 1, POOL_GIVE_BACK = 2, POOL_PREMAP = 3 };

static void pool_block_call(uint32_t slot, uint64_t what)
{
    rpc(&(NvnCall){.op = NC_POOL_BLOCK, .a = {slot, what}});
}

/* The record of a new pool in slot. Field by field: some belong to the service
   thread, and its lists of blocks are empty already. `state` comes last. */
static void pool_host_start(NvnPoolHost *h, const NvnPoolBuilder *b, const void *maker)
{
    h->lr = (uint64_t)(uintptr_t)maker;
    h->flags = b->flags;
    h->size = b->size;
    h->cpu = b->mem;
    h->serial++;
    /* No memory block yet, no part of a virtual pool, */
    h->mb = NULL;
    h->virt.pool = NULL;
    h->gpu = h->virt.alias_off = 0;
    h->virt.alias = h->virt.pending = h->virt.told = 0;
    h->virt.largest = h->virt.asked[0] = h->virt.asked[1] = 0;
    /* no levels left out, no memory given back, nothing noted. */
    h->back.cut_lo = h->back.cut_hi = 0;
    h->back.at_start = 0;
    h->warned = h->cmdmem = false;
    __atomic_store_n(&h->state, 0, __ATOMIC_RELEASE);
}

/* Whether memory of a new pool that the game never wrote goes back to the
   system until the GPU needs it (o2n/giveback.h): large ones for render
   targets, or behind virtual pools, that the CPU may not touch. */
static bool pool_gives_back(const NvnPoolBuilder *b)
{
    const uint32_t use = b->flags & (NVN_POOL_COMPRESSIBLE | NVN_POOL_PHYSICAL);
    const uint32_t kind =
        b->flags & (NVN_POOL_CPU_NO_ACCESS | NVN_POOL_VIRTUAL | NVN_POOL_SHADER_CODE);
    return use && kind == NVN_POOL_CPU_NO_ACCESS && b->mem && b->size >= 4u << 20;
}

/* Whether the service thread maps it ahead (only with gpu_pool_premap). Not for the self-test's
   pools without image mappings: a block made ahead has them. */
static bool pool_premaps(const NvnPoolBuilder *b)
{
    const uintptr_t at = (uintptr_t)b->mem;
    return o2n_premap_fits(b->flags, at, b->size) && !o2n_nvn_may_drop(at) &&
           !__atomic_load_n(&g_nvn_tested.force_noimage, __ATOMIC_ACQUIRE) && o2n_nvn_premap_offer();
}

/* A pool gets its number here. Its deko3d memory block comes at the first use
   (pool_gpu) or, for some kinds, at the end of this. */
static bool nvnMemoryPoolInitialize(NvnPool *p, const NvnPoolBuilder *b)
{
    FIRST_CALL();
    const uint32_t slot = take_slot(&g_nvn.pools[0].used, sizeof(g_nvn.pools[0]), NVN_MAX_POOLS);
    if (!slot) {
        *p = (NvnPool){0};
        O2N_ERR("NVN: the game has made all %u memory pools there can be", NVN_MAX_POOLS);
        return false;
    }
    *p = (NvnPool){.magic = NVN_POOL_MAGIC, .slot = slot, .mem = b->mem, .size = b->size,
                   .flags = b->flags};
    raise_to(&g_nvn.pools_top, slot);
    pool_host_start(&g_nvn.pools[slot - 1], b, __builtin_return_address(0));

    const bool is_virtual = b->flags & NVN_POOL_VIRTUAL;
    cpu_span_note(slot, is_virtual ? NULL : b->mem, b->size);
    O2N_INFO("NVN: new memory pool %u of 0x%lx bytes, storage at 0x%lx, flags 0x%x%s", slot,
             (unsigned long)b->size, (unsigned long)(uintptr_t)b->mem, b->flags,
             is_virtual ? " (virtual, with no GPU range before something uses it)" : "");
    if (!is_virtual) {
        /* Did an earlier pool leave data there that a reclaim took? */
        o2n_nvn_drop_check(slot, b->flags, b->mem, b->size);
    }
    if (pool_gives_back(b)) {
        pool_block_call(slot, POOL_GIVE_BACK);
    } else if (pool_premaps(b)) {
        pool_block_call(slot, POOL_PREMAP);
    }
    return true;
}

/* Whether the service thread has anything to do for a pool that goes: GPU
   blocks, windows of virtual pools that may show its pages (any mapped run
   may), memory given back, data to be remembered or put back in the Switch
   2's order. */
static bool pool_needs_service(const NvnPoolHost *h, uint32_t slot)
{
    if (pool_whole(h) || __atomic_load_n(&h->premap, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&h->part.win, __ATOMIC_ACQUIRE)) {
        return true; /* the GPU has some of it */
    }
    if (h->virt.alias || __atomic_load_n(&g_nvn_vp_runs, __ATOMIC_RELAXED) ||
        __atomic_load_n(&h->back.at_start, __ATOMIC_ACQUIRE)) {
        return true;
    }
    return o2n_nvn_fin_drop_wanted(h) || nocpu_pool_has(slot, h->serial);
}

static void nvnMemoryPoolFinalize(NvnPool *p)
{
    FIRST_CALL();
    NvnPoolHost *host = pool_host(p);
    if (host) {
        if (pool_needs_service(host, p->slot)) {
            pool_block_call(p->slot, POOL_DESTROY);
        }
        nocpu_pend_pool_gone(p->slot); /* what is pending without a service call */
        __atomic_store_n(&host->used, 0, __ATOMIC_RELEASE);
        p->magic = 0;
    }
}

GETTER(nvnMemoryPoolMap, NvnPool, void *, o ? o->mem : NULL)
GETTER(nvnMemoryPoolGetFlags, NvnPool, int, o ? (int)o->flags : 0)
/* In this order: the conversion has to see what the game wrote, and the cache
   flush carries what the conversion wrote. */
static void nvnMemoryPoolFlushMappedRange(const NvnPool *p, int64_t off, size_t n)
{
    watch_flushed(p, off, n);
    tiled_flush(p, off, n);
    cache_flush(p, off, n);
}

/* The CPU has lines the GPU's writes made stale: written back and dropped, as
   a flush does. */
static void nvnMemoryPoolInvalidateMappedRange(const NvnPool *p, int64_t start, size_t bytes)
{
    cache_flush(p, start, bytes);
}

static void no_buffer_address_log(const NvnPool *p, const void *caller)
{
    if (p && p->magic != NVN_POOL_MAGIC) {
        /* Not wrong: engines ask this of a pool object to see whether it is
           initialized. */
        LOG_SOME(2, O2N_INFO,
                 "NVN: nvnMemoryPoolGetBufferAddress before the pool's init, from 0x%lx: it "
                 "gets 0",
                 (unsigned long)(uintptr_t)caller);
        return;
    }
    LOG_SOME(4, O2N_ERR,
             "NVN: nvnMemoryPoolGetBufferAddress: the GPU does not see pool %u (flags 0x%x), "
             "about which 0x%lx asks",
             p ? p->slot : 0, p ? p->flags : 0, (unsigned long)(uintptr_t)caller);
}

/* 0 for a pool the GPU cannot reach. */
static uint64_t nvnMemoryPoolGetBufferAddress(const NvnPool *p)
{
    const uint64_t gpu = pool_gpu(p);
    const NvnPoolHost *h = gpu ? pool_host(p) : NULL;
    if (h && (h->flags & NVN_POOL_VIRTUAL)) {
        /* The game can add any offset to it: have all runs mapped, those to
           come too. */
        slot_addr(p->slot, 0, h->size, 0);
    }
    if (!gpu) {
        no_buffer_address_log(p, __builtin_return_address(0));
    }
    return gpu;
}

/* --- buffers ----------------------------------------------------------------------------------
 *
 * Offset and size are always read from the game's object: engines move a
 * buffer by writing into it. */

static void nvnBufferBuilderSetDefaults(NvnBufBuilder *b)
{
    BUILDER_RESET(b);
}
SETTER(nvnBufferBuilderSetDevice, NvnBufBuilder, void *, dev)

static void nvnBufferBuilderSetStorage(NvnBufBuilder *b, const NvnPool *p, int64_t off, size_t n)
{
    b->pool = p;
    b->off = off;
    b->size = n;
}

/* Counts a buffer in its pool's census: a new one, or one that goes. */
static void buffer_census(const NvnBuf *buf, bool made)
{
    NvnCensus *const of_pool = nvn_census(buf->pool);
    if (!made) {
        COUNT(of_pool->buf_freed, 1);
        COUNT(of_pool->buf_freed_bytes, buf->size);
        return;
    }
    COUNT(of_pool->buf, 1);
    COUNT(of_pool->buf_bytes, buf->size);
    if (buf->off >= 0) {
        raise_figure(&of_pool->buf_high, (uint64_t)buf->off + buf->size);
    }
}

static bool nvnBufferInitialize(NvnBuf *buf, const NvnBufBuilder *b)
{
    FIRST_CALL();
    *buf = (NvnBuf){.magic = NVN_BUF_MAGIC, .pool = b->pool, .off = b->off, .size = b->size};
    buffer_census(buf, true);
    return true;
}

static void nvnBufferFinalize(NvnBuf *buf)
{
    const bool live = buf->magic == NVN_BUF_MAGIC;
    buf->magic = 0;
    if (live) {
        buffer_census(buf, false);
    }
}

static uint64_t nvnBufferGetAddress(const NvnBuf *buf)
{
    uint64_t gpu = pool_addr(buf->pool, buf->off, buf->size, NVN_RANGE_STANDIN);
    if (!gpu) {
        ONCE("NVN: nvnBufferGetAddress: the GPU does not see this buffer (in pool %u at 0x%lx, "
             "size 0x%lx)",
             buf->pool ? buf->pool->slot : 0, (unsigned long)buf->off, (unsigned long)buf->size);
    }
    return gpu;
}

GETTER(nvnBufferGetMemoryPool, NvnBuf, const NvnPool *, o->pool)
GETTER(nvnBufferGetSize, NvnBuf, size_t, (size_t)o->size)
GETTER(nvnBufferMap, NvnBuf, void *, o->pool ? o->pool->mem + o->off : NULL)

/* Ranges of a buffer are ranges of its pool. */
static void nvnBufferInvalidateMappedRange(const NvnBuf *b, int64_t start, size_t bytes)
{
    cache_flush(b->pool, b->off + start, bytes);
}

static void nvnBufferFlushMappedRange(const NvnBuf *b, int64_t start, size_t bytes)
{
    ft_count(FT_FLUSH); /* too many for events */
    cache_flush(b->pool, b->off + start, bytes);
}

/* --- textures ---------------------------------------------------------------------------------- */

static void nvnTextureBuilderSetDefaults(NvnTexBuilder *b)
{
    FIRST_CALL();
    BUILDER_RESET(b);
    b->target = NVN_TARGET_2D;
    b->width = b->height = b->depth = b->levels = 1;
}
SETTER(nvnTextureBuilderSetDevice, NvnTexBuilder, void *, dev)
SETTER(nvnTextureBuilderSetFlags, NvnTexBuilder, int, flags)
SETTER(nvnTextureBuilderSetTarget, NvnTexBuilder, int, target)
SETTER(nvnTextureBuilderSetFormat, NvnTexBuilder, int, format)
SETTER(nvnTextureBuilderSetWidth, NvnTexBuilder, int, width)
SETTER(nvnTextureBuilderSetHeight, NvnTexBuilder, int, height)
SETTER(nvnTextureBuilderSetDepth, NvnTexBuilder, int, depth)
SETTER(nvnTextureBuilderSetLevels, NvnTexBuilder, int, levels)
SETTER(nvnTextureBuilderSetSamples, NvnTexBuilder, int, samples)
SETTER(nvnTextureBuilderSetStride, NvnTexBuilder, int64_t, stride)
GETTER(nvnTextureBuilderGetWidth, NvnTexBuilder, int, o->width)
GETTER(nvnTextureBuilderGetHeight, NvnTexBuilder, int, o->height)

static void nvnTextureBuilderSetSize3D(NvnTexBuilder *b, int w, int h, int d)
{
    b->width = w;
    b->height = h;
    b->depth = d;
}

static void nvnTextureBuilderSetSize2D(NvnTexBuilder *b, int w, int h)
{
    nvnTextureBuilderSetSize3D(b, w, h, 1);
}

static void nvnTextureBuilderSetSize1D(NvnTexBuilder *b, int w)
{
    nvnTextureBuilderSetSize3D(b, w, 1, 1);
}

/* The two layout bytes a packaged texture has in its file; NULL: none. */
static void nvnTextureBuilderSetPackagedTextureLayout(NvnTexBuilder *b, const uint8_t *bytes)
{
    FIRST_CALL();
    b->has_layout = bytes != NULL;
    if (b->has_layout) {
        o2n_memcpy(b->layout, bytes, sizeof(b->layout));
    }
}

static void nvnTextureBuilderSetStorage(NvnTexBuilder *b, const NvnPool *pool, int64_t start)
{
    b->off = start;
    b->pool = pool;
}

/* The texture a builder describes, not initialized. */
static NvnTex builder_tex(const NvnTexBuilder *b)
{
    NvnTex t = {.flags = b->flags,
                .target = b->target,
                .format = b->format,
                .width = b->width,
                .height = b->height,
                .depth = b->depth,
                .levels = b->levels,
                .samples = b->samples,
                .pool = b->pool,
                .off = b->off,
                .stride = b->stride,
                .layout = {b->layout[0], b->layout[1]},
                .has_layout = b->has_layout,
                .has_swizzle = b->has_swizzle,
                .dsmode = b->dsmode};
    o2n_memcpy(t.swizzle, b->swizzle, sizeof(t.swizzle));
    return t;
}

static bool builder_layout(const NvnTexBuilder *b, DkImageLayout *l)
{
    ensure_device();
    NvnTex t = builder_tex(b);
    return o2n_nvn_layout(&t, l);
}

/* A game allocates what this says, so it is never 0. */
static size_t nvnTextureBuilderGetStorageSize(const NvnTexBuilder *b)
{
    DkImageLayout l;
    return builder_layout(b, &l) ? (size_t)dkImageLayoutGetSize(&l) : 4096;
}

/* At least one GOB's bytes, a page for what has no layout. */
static size_t nvnTextureBuilderGetStorageAlignment(const NvnTexBuilder *b)
{
    DkImageLayout lay;
    const uint32_t align = builder_layout(b, &lay) ? dkImageLayoutGetAlignment(&lay) : 4096;
    return align > 512 ? align : 512;
}

/* --- the player's Texture size (texture_size) -----------------------------------------------------
 *
 * A texture with a side longer than the setting is drawn from its first
 * level that fits (or its last), and the memory of the levels before that is
 * given back. The deko3d image is the chain from that level, the cut, on
 * (o2n_nvn_layout_cut), where the full chain has it. Views and copies count
 * their levels from the cut (o2n_nvn_view); a copy to or from a level left
 * out, or a target there, is skipped (nvn_dk.c target_view). Nothing may
 * touch those bytes again, not even the conversion from Switch 2 order, or
 * the memory would be mapped again. The game is told nothing: storage size,
 * address and level count stay those of the full chain.
 *
 * tex_cut picks the textures: asset data only the game's loader writes, in
 * memory that can be given back with its data in it (o2n_nvn_may_drop; there
 * is nothing to gain elsewhere), and only after the self-test at boot has
 * tried a cut (nvn_selftest.c cut_test: g_nvn_tested.cut, and g_nvn_tested.cut_cpu
 * for pools the CPU may touch). In a pool the CPU may touch the data must be
 * there at nvnTextureInitialize; what is loaded later would be written over
 * the memory given back. The sampler's level of detail clamps count from the
 * cut as well. Runs on game threads. */
static uint32_t g_tex_size; /* as set; the memory budget may ask for less (tex_before_block) */

uint32_t o2n_nvn_texture_size(void)
{
    return g_tex_size;
}

void o2n_nvn_set_texture_size(uint32_t longest)
{
    g_tex_size = longest;
}

/* The longest side a w x h texture may keep, 0: any; limit is that of a square
   one. Textures of 4:1 and longer (sky strips, gradients) would get too low:
   1024x128 clouds at 128 are 128x16, blocky over all the sky. For them the
   setting limits the short side, but the long one stays within 512. From 512
   on that is no difference. */
static uint32_t tex_limit(uint32_t limit, uint32_t w, uint32_t h)
{
    const uint32_t ratio = w > h ? w / h : h / w;
    if (limit && limit < 512 && ratio >= 4) {
        uint64_t longer = (uint64_t)limit * ratio;
        limit = longer < 512 ? (uint32_t)longer : 512;
    }
    return limit;
}

static bool depth_image(uint32_t image)
{
    return image >= DkImageFormat_S8 && image <= DkImageFormat_ZF32_X24S8;
}

/* Whether t is data from a file that nothing writes while it is in use. */
static bool cut_asset(const NvnTex *t, const NvnPool *p)
{
    enum {
        /* its texels lie in rows, or the GPU or the video decoder makes them */
        TEX_NOT = NVN_TEX_LINEAR | NVN_TEX_LINEAR_RENDER_TARGET | NVN_TEX_COMPRESSIBLE |
                  NVN_TEX_DISPLAY | NVN_TEX_VIDEO_DECODE,
        POOL_NOT = NVN_POOL_VIRTUAL | NVN_POOL_PHYSICAL | NVN_POOL_COMPRESSIBLE
    };
    const O2nNvnFormat *const f = o2n_nvn_format(t->format);
    if (!f || !f->image || depth_image(f->image) || (t->flags & TEX_NOT) ||
        (p->flags & POOL_NOT)) {
        return false;
    }
    if (compressed_image(f->image)) {
        return t->has_layout || !(t->flags & NVN_TEX_MINIMAL_LAYOUT);
    }
    return t->has_layout && !(t->flags & NVN_TEX_IMAGE); /* no shader stores to it */
}

/* Whether the self-test allows a cut for storage at mem (3: it is running,
   and cuts anything). cpu: the CPU may touch the pool. */
static bool cut_allowed(const uint8_t *mem, bool cpu)
{
    uint8_t test = __atomic_load_n(&g_nvn_tested.cut, __ATOMIC_ACQUIRE);
    if (test == 3) {
        return true;
    }
    return test == 1 && (!cpu || __atomic_load_n(&g_nvn_tested.cut_cpu, __ATOMIC_ACQUIRE) == 1) &&
           o2n_nvn_may_drop((uint64_t)(uintptr_t)mem);
}

/* The first level whose longer side fits the limit, for a chain whose level 0
   does not fit; the last level if none does. */
static uint32_t first_level_within(uint32_t side, uint32_t limit, uint32_t levels)
{
    uint32_t level = 1;
    while (level + 1 < levels && side >> level > limit) {
        level++;
    }
    return level;
}

/* The bytes in front of level `cut` in the layout full of t's whole chain; 0
   if t cannot be cut there. The levels left out, as a chain of their own, and
   the rest have to make up the whole, both in whole GOBs. */
static uint64_t cut_offset(const NvnTex *t, const DkImageLayout *full, uint32_t cut)
{
    NvnTex part = *t;
    DkImageLayout l; /* of the front, then of the rest: the stack may be small */
    part.levels = (int32_t)cut;
    if (!o2n_nvn_layout(&part, &l)) {
        return 0;
    }
    const uint64_t front = dkImageLayoutGetSize(&l);
    part.levels = t->levels;
    part.cut = (uint8_t)cut;
    if (!o2n_nvn_layout_cut(&part, &l)) {
        return 0;
    }
    const uint64_t rest = dkImageLayoutGetSize(&l), all = dkImageLayoutGetSize(full);
    const bool gobs = front % 512 == 0 && dkImageLayoutGetAlignment(full) == 512 &&
                      dkImageLayoutGetAlignment(&l) == 512;
    if (gobs && front + rest == all) {
        return front;
    }
    ONCE("NVN: a %ux%u texture (format 0x%x, %d levels) is not made smaller: beginning with "
         "level %u the layout differs from that of a texture of that size (0x%lx + 0x%lx of "
         "0x%lx bytes)",
         at_least_one(t->width), at_least_one(t->height), t->format, t->levels, cut,
         (unsigned long)front, (unsigned long)rest, (unsigned long)all);
    return 0;
}

/* Whether the n bytes at p begin with data. Memory never mapped has none, and
   is not touched. */
static bool data_there(const uint8_t *p, uint64_t n)
{
    n = n < SIG_BYTES ? n : SIG_BYTES;
    return page_mapped(p) && page_mapped(p + n - 1) && head_sig(p, n) != 0;
}

/* The level a new texture starts at, 0: it keeps all of its chain, whose
   layout is full. most: the longest side to keep. *skip: the bytes of the levels
   before. */
static uint32_t tex_cut(const NvnTex *t, uint32_t most, const DkImageLayout *full, uint64_t *skip)
{
    *skip = 0;
    const uint32_t w = at_least_one(t->width), h = at_least_one(t->height);
    const uint32_t longer = w > h ? w : h, limit = tex_limit(most, w, h);
    const bool too_long = limit && longer > limit;
    if (!too_long || t->target != NVN_TARGET_2D || t->levels < 2 || t->samples > 1) {
        return 0;
    }
    const NvnPool *const p = t->pool;
    if (!p || !p->mem || t->off < 0 || !cut_asset(t, p)) {
        return 0;
    }
    const uint8_t *const storage = p->mem + t->off;
    const bool cpu = !(p->flags & NVN_POOL_CPU_NO_ACCESS);
    if (!cut_allowed(storage, cpu)) {
        return 0;
    }
    const uint32_t cut = first_level_within(longer, limit, (uint32_t)t->levels);
    const uint64_t front = cut_offset(t, full, cut);
    /* In a pool the CPU sees, data that is not there yet would be written over
       the memory given back. */
    if (!front || (cpu && !data_there(storage + front, dkImageLayoutGetSize(full) - front))) {
        return 0;
    }
    *skip = front;
    return cut;
}

/* What a function of the game leaves on the stack: x29 points to it. */
typedef struct FrameRecord {
    const struct FrameRecord *caller;
    uint64_t back; /* where this function returns to */
} FrameRecord;

/* The return addresses of the n game functions above an entry point, whose own
   record is fp. Stops where the chain does not go up the stack. The census
   tells a texture's maker by them, as the nearest are often wrappers that all
   calls share. */
static void game_callers(const FrameRecord *fp, uint64_t *out, uint32_t n)
{
    enum { FRAME_MOST = 0x40000 };
    MemoryInfo stack;
    u32 page;
    if (!fp || R_FAILED(svcQueryMemory(&stack, &page, (u64)(uintptr_t)fp))) {
        return;
    }
    const uint64_t end = stack.addr + stack.size;
    for (const uint64_t *const stop = out + n; out < stop; fp = fp->caller) {
        const uint64_t here = (uint64_t)(uintptr_t)fp, up = (uint64_t)(uintptr_t)fp->caller;
        if (up <= here || up - here > FRAME_MOST || up % 16 || up + sizeof(*fp) > end) {
            return;
        }
        *out++ = fp->caller->back;
    }
}

/* The game made a smaller texture of the same format in an object it used
   before (old), over the same memory: a scene target it lowers in place. The
   first size goes along in rec, for the scene upscaler (nvn_dk.c
   scene_stretch_begin). old may be finalized: only its magic is cleared then. */
static void tex_keep_full_size(NvnTex *rec, const NvnTex *old)
{
    if ((old->magic != NVN_TEX_MAGIC && old->magic != 0) || !old->slot || !rec->pool ||
        old->pool != rec->pool || old->off != rec->off || old->format != rec->format ||
        old->target != rec->target || rec->width <= 0 || rec->height <= 0) {
        return;
    }
    uint32_t full_w = old->full_w ? old->full_w : (uint32_t)old->width;
    uint32_t full_h = old->full_h ? old->full_h : (uint32_t)old->height;
    uint32_t w = (uint32_t)rec->width, h = (uint32_t)rec->height;
    const bool smaller = w <= full_w && h <= full_h && (w != full_w || h != full_h);
    if (smaller && full_w <= UINT16_MAX && full_h <= UINT16_MAX) {
        rec->full_h = (uint16_t)full_h;
        rec->full_w = (uint16_t)full_w;
    }
}

/* What has to happen before a new texture's memory block is made: the levels
   to leave out (rec->cut, and their bytes in *skip), and the conversion where
   the CPU cannot get at the storage later. Returns that conversion's id for
   nocpu_pend_bind, 0 if there is none. */
static uint32_t tex_before_block(NvnTex *rec, uint64_t *skip)
{
    const NvnPool *p = rec->pool;
    if (!p || p->magic != NVN_POOL_MAGIC) {
        return 0;
    }
    /* The layout is only worked out for textures that may need either. */
    const bool hidden = p->flags & NVN_POOL_CPU_NO_ACCESS;
    const uint32_t most = rec->levels > 1 ? o2n_budget_texture_side(g_tex_size) : 0;
    if (!hidden && (!most || ((uint32_t)rec->width <= most && (uint32_t)rec->height <= most))) {
        return 0;
    }
    DkImageLayout full;
    if (!o2n_nvn_layout(rec, &full)) {
        return 0;
    }
    rec->cut = (uint8_t)tex_cut(rec, most, &full, skip);
    return hidden ? nocpu_convert(rec, *skip, dkImageLayoutGetSize(&full)) : 0;
}

/* Makes the texture b describes. The image and its number are the service
   thread's; what the CPU has to convert is done here, before and after. */
static bool nvnTextureInitialize(NvnTex *t, const NvnTexBuilder *b)
{
    FIRST_CALL();
    ensure_device(); /* the layouts need it */
    NvnTex rec = builder_tex(b);
    tex_keep_full_size(&rec, t);
    uint64_t skip = 0;
    const uint32_t pending = tex_before_block(&rec, &skip);

    uint64_t callers[NVN_TEX_CALLERS] = {0};
    game_callers(__builtin_frame_address(0), callers, NVN_TEX_CALLERS);
    enum { SLOT, BYTES, GPU, CALLER }; /* the first three are the answer */
    NvnCall c = {.op = NC_TEX_INIT, .p = {&rec, callers}};
    c.a[CALLER] = (uint64_t)(uintptr_t)__builtin_return_address(0);
    const bool made = rpc(&c) == 0;
    nocpu_pend_bind(pending, made ? (uint32_t)c.a[SLOT] : 0);
    if (!made) {
        *t = (NvnTex){0};
        return false;
    }
    rec.slot = (uint32_t)c.a[SLOT];
    rec.storage_size = c.a[BYTES];
    rec.gpu = c.a[GPU];
    rec.magic = NVN_TEX_MAGIC;
    *t = rec; /* the game may move it from here on: below only rec counts */

    const bool asset = asset_tex(&rec), candidate = tiled_add(&rec, asset, skip);
    if (asset) {
        if (candidate) {
            tiled_init(&rec, skip);
        }
        watch_add(&rec, skip); /* it compares later with the converted storage */
    }
    return true;
}

NvnTopGone g_nvn_top;

/* A texture goes that the census may have in its list of largest kinds. */
static void top_kind_gone(const NvnTexHost *h)
{
    const uint32_t row = h->top_kind - 1u; /* 0 stands for none */
    if (row < NVN_TOP_KINDS && COUNTED(g_nvn_top.gen[row]) == h->top_gen) {
        COUNT(g_nvn_top.freed[row], 1);
        COUNT(g_nvn_top.freed_bytes[row], h->bytes);
    }
}

/* Slot `slot`, of host h, is free again once nothing draws with it. Queued
   submits may still, and so may commands the game recorded and has yet to
   submit (on the console they hold its address): the service thread keeps the
   image for those (nvn_dk.c tex_fini). Only if that thread is stuck is the slot
   freed here. */
static void tex_slot_leave(uint32_t slot, NvnTexHost *h)
{
    NvnCall c = {.op = NC_TEX_FINI, .a = {slot}};
    if (!post(&c, NULL, 0, 4) && rpc(&c)) {
        h->ok = 0;
        __atomic_store_n(&h->used, 0, __ATOMIC_RELEASE); /* last: another thread may take it now */
    }
}

static void nvnTextureFinalize(NvnTex *t)
{
    if (t->magic == NVN_TEX_MAGIC) {
        tiled_drop(t, false);
        nocpu_pend_tex_gone(t);
        NvnCensus *const of_pool = nvn_census(t->pool);
        COUNT(of_pool->tex_freed, 1);
        COUNT(of_pool->tex_freed_bytes, t->storage_size);
        NvnTexHost *const h = nvn_tex_host(t->slot);
        if (h) {
            top_kind_gone(h);
            tex_slot_leave(t->slot, h);
        }
    }
    t->magic = 0;
}

GETTER(nvnTextureGetWidth, NvnTex, int, o->width)
GETTER(nvnTextureGetHeight, NvnTex, int, o->height)
GETTER(nvnTextureGetFormat, NvnTex, int, (int)o->format)
GETTER(nvnTextureGetFlags, NvnTex, int, (int)o->flags)
GETTER(nvnTextureGetTarget, NvnTex, int, (int)o->target)
GETTER(nvnTextureGetStorageSize, NvnTex, int, (int)o->storage_size)
