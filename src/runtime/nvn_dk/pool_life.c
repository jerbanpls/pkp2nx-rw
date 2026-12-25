/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- the life of a pool's blocks and textures ----------------------------------- */

static uint32_t pool_block(uint32_t slot, bool destroy);

/* Frees all partial blocks of a pool. */
static void ranges_destroy(NvnPoolHost *h)
{
    const uint32_t slot = (uint32_t)(h - g_nvn.pools) + 1;
    for (NvnRange *r = h->part.list, *next; r; r = next) {
        next = r->next;
        o2n_nvn_ximg_destroy(r->ximg);
        /* Right before the destroy, whose wrap then leaves it out. */
        o2n_nvn_gone_note(slot, r->gpu, r->hi - r->lo);
        dkMemBlockDestroy(r->mb);
        g_nvn.pool_bytes -= r->hi - r->lo;
        free(r);
    }
    h->part.list = NULL;
    free(__atomic_exchange_n(&h->part.win, NULL, __ATOMIC_RELEASE));
    h->part.nwin = h->part.n = 0;
    h->part.bytes = h->part.win_bytes = 0;
}

/* Counts the changes to the GPU blocks: raw global memory's tables follow
   them (raw_refresh). */
static uint32_t g_raw_gen = 1;

/* The mark of a block in that index that does not start on a page of its pool. */
#define SPAN_OFF_NONE UINT32_MAX

/* A GPU block of pool slot, size bytes from pool offset off, goes into the
   index of GPU blocks. If the index does not take it (it is full; blocks
   never overlap) every lookup it cannot answer walks the pools. Service
   thread. */
void o2n_nvn_gpu_span_add(uint32_t slot, uint64_t gpu, uint64_t size, uint64_t off)
{
    __atomic_add_fetch(&g_raw_gen, 1, __ATOMIC_RELEASE);
    const uint64_t page = off >> 12;
    const bool fits = !(off & 0xFFF) && page < SPAN_OFF_NONE;
    if (!gpu || !size ||
        o2n_spanset_add(&g_nvn_gpu_spans,
                        (O2nSpan){.lo = gpu, .hi = gpu + size, .tag = slot,
                                  .aux = fits ? (uint32_t)page : SPAN_OFF_NONE})) {
        return;
    }
    static bool full;
    if (full) {
        return;
    }
    full = true;
    O2N_INFO("NVN: the index of GPU memory blocks is full (%u; first left out: pool %u's at GPU "
             "0x%lx, 0x%lx bytes): buffer addresses in 2 MiB pieces that pools share are looked up "
             "by a walk over all pools",
             g_nvn_gpu_spans.n, slot, LU(gpu), LU(size));
}

/* All blocks of pool slot leave the index. */
void o2n_nvn_gpu_span_drop(uint32_t slot)
{
    __atomic_add_fetch(&g_raw_gen, 1, __ATOMIC_RELEASE);
    (void)o2n_spanset_drop(&g_nvn_gpu_spans, slot);
}

/* Finalized textures whose images are kept, for commands the game recorded
   before (o2n/texkeep.h). Service thread. */
static O2nTexKeep g_tex_keep;

/* tex_init looks for a free texture slot from this index on; all before it
   are taken. From the start it would look at thousands under the lock.
   Service thread. */
static uint32_t g_tex_low;

static void tex_free(uint32_t slot)
{
    NvnTexHost *const h = nvn_tex_host(slot);
    if (h) {
        h->fini = h->ok = 0;
        __atomic_store_n(&h->used, 0, __ATOMIC_RELEASE);
        g_tex_low = slot - 1 < g_tex_low ? slot - 1 : g_tex_low;
    }
}

/* nvnTextureFinalize, in its place in the queue. A texture with an image is
   kept until O2N_TEX_KEEP others were finalized after it. */
static void tex_fini(uint32_t slot)
{
    NvnTexHost *const h = nvn_tex_host(slot);
    if (h && !h->fini) {
        uint32_t gone = slot;
        if (h->ok) {
            h->fini = 1;
            gone = o2n_tex_keep_add(&g_tex_keep, slot); /* 0: none yet */
        }
        tex_free(gone);
    }
}

/* For o2n_tex_keep_drop: frees a kept texture in pool *arg, whose memory
   goes. */
static bool tex_kept_in_pool(uint32_t slot, void *arg)
{
    const uint32_t *pool = arg;
    const NvnTexHost *h = nvn_tex_host(slot);
    const bool in = h && h->pool == *pool;
    if (in) {
        tex_free(slot);
    }
    return in;
}

/* The GPU address of [off, off + size) of pool slot: in the block over the
   whole pool, else in a partial one, made if needed. 0: not possible. A
   shader code pool's address only names its shaders (nvn_priv.h
   NVN_SHADER_POOL_GPU); with data it is one the GPU can read. */
static uint64_t range_gpu(uint32_t slot, uint64_t off, uint64_t size, bool data)
{
    if (slot - 1u >= NVN_MAX_POOLS) {
        return 0;
    }
    NvnPoolHost *h = &g_nvn.pools[slot - 1];
    if (!h->state && (h->flags & (NVN_POOL_SHADER_CODE | NVN_POOL_VIRTUAL))) {
        pool_block(slot, false); /* the name, or a virtual pool's address range */
    }
    early_settle(slot, true);
    const bool named = data && (h->flags & NVN_POOL_SHADER_CODE);
    if (h->state != 1 || named) {
        const NvnRange *r = range_get(slot, off, size);
        return r ? r->gpu + (off - r->lo) : 0;
    }
    if (off >= h->size) {
        return 0;
    }
    if (h->virt.pool) {
        (void)o2n_nvn_vpool_ensure(slot, off, size); /* runs that wait for a first use */
    }
    return h->gpu + off;
}

/* The stand-in: one zeroed block for all buffers whose memory could not be
   mapped (no room). With no address the game's commands would go to 0, which
   fails the GPU channel, and everything after it is lost. So the GPU reads
   zeros, or what another such buffer's commands wrote there; the CPU's
   writes never get to it. */
#define STANDIN_SIZE (8u << 20) /* and no larger buffer */
static DkMemBlock g_standin;
static uint32_t g_standin_uses; /* buffers that got it */
static bool g_standin_tried;

/* Its GPU address, 0 if there is no memory for it (tried once). */
static uint64_t standin_block(void)
{
    if (!g_standin && !g_standin_tried) {
        g_standin_tried = true;
        DkMemBlockMaker mk;
        dkMemBlockMakerDefaults(&mk, g_nvn.dev, STANDIN_SIZE);
        mk.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
        g_standin = memblock_create(&mk);
        if (!g_standin) {
            O2N_ERR("NVN: no memory for the block that stands in for buffers without any");
            return 0;
        }
        memset(dkMemBlockGetCpuAddr(g_standin), 0, STANDIN_SIZE);
    }
    return g_standin ? dkMemBlockGetGpuAddr(g_standin) : 0;
}

/* The address for a buffer at [off, off + size) of pool slot that got none. */
static uint64_t standin_gpu(uint32_t slot, uint64_t off, uint64_t size)
{
    if (size > STANDIN_SIZE) {
        ONCE("NVN: no GPU memory for a buffer of 0x%lx bytes, and the stand-in block is smaller: "
             "it gets the address 0",
             LU(size));
        return 0;
    }
    const uint64_t gpu = standin_block();
    if (gpu) {
        const uint32_t n = ++g_standin_uses;
        if (n <= 8 || !(n & (n - 1))) {
            O2N_ERR("NVN: a buffer is bound without memory that the GPU has, number %u (pool %u, "
                    "offset 0x%lx, 0x%lx bytes); it gets the block that all such share, and its "
                    "draw comes out wrong",
                    n, slot, LU(off), LU(size));
        }
    }
    return gpu;
}

/* --- memory given back with its data ------------------------------------------- */

/* Whether chunks at addr can be given back while they hold data, with *lazy
   telling how: lazy memory (o2n_commit_drop), or the game's own with
   own-memory reclaims (o2n_gb_drop). A touch brings either back as zeros. */
static bool can_drop(uint64_t addr, bool *lazy)
{
    *lazy = o2n_commit_inside(&g_o2n_commit, addr);
    return *lazy || (gb_ready() && gb_own_on() && addr - g_o2n_gb.base < g_o2n_gb.size);
}

/* Whether a partial block of the pool lies under any of [lo, hi) (CPU
   addresses). Chunks there stay: the kernel keeps memory a device maps. */
static bool under_range(const NvnPoolHost *h, uint64_t lo, uint64_t hi)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
    for (const NvnRange *r = h->part.list; r; r = r->next) {
        if (cpu + r->lo < hi && cpu + r->hi > lo) {
            return true;
        }
    }
    return false;
}

/* The runtime never runs the game's shader code: it has translated shaders
   in its pack. So once nvnProgramSetShaders has a key for all the code in a
   chunk of a shader code pool, the chunk is given back. Such a pool has no
   block over all of it, and chunks with data in partial blocks stay. A
   shader that is set again gets its key from the table, by GPU address or
   (a pool made again on the same memory) by CPU address, and is not hashed
   from the zeros there now.

   NvnPoolHost.seen has a bit for each 256 bytes of code that has a key.
   Sizes are rounded up, which is only right if code starts at multiples of
   256: the first that does not ends this for the run. */
#define SEEN_UNIT 256u
static bool g_seen_off;

/* The shader code pool that holds [addr, addr + size), NULL if none. */
static NvnPoolHost *code_pool(uint64_t addr, uint64_t size)
{
    const uint32_t top = nvn_pools_top();
    for (NvnPoolHost *h = g_nvn.pools; h < g_nvn.pools + top; h++) {
        const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
        if (h->used && cpu && !(cpu % SEEN_UNIT) && (h->flags & NVN_POOL_SHADER_CODE) &&
            addr >= cpu && addr + size <= cpu + h->size) {
            return h;
        }
    }
    return NULL;
}

/* Whether all bits of [u, end) are set. */
static bool seen_all(const uint64_t *seen, uint64_t u, uint64_t end)
{
    while (u < end && (seen[u / 64] >> (u % 64) & 1)) {
        u++;
    }
    return u >= end;
}

/* Sets the bits of [u, end), or clears them. */
static void seen_put(uint64_t *seen, uint64_t u, uint64_t end, bool on)
{
    for (; u < end; u++) {
        const uint64_t bit = 1ull << (u % 64);
        seen[u / 64] = on ? seen[u / 64] | bit : seen[u / 64] & ~bit;
    }
}

/* Gives back the chunk of pool h's code at c, if all its code has a key and
   nothing keeps it. */
static void code_chunk_drop(NvnPoolHost *h, uint64_t c, uint64_t chunk, bool lazy)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
    if (c < cpu || c + chunk > cpu + h->size) {
        return; /* the pool has only a part of it */
    }
    const bool out = lazy ? !o2n_commit_mapped(&g_o2n_commit, c) : o2n_gb_is_out(&g_o2n_gb, c);
    const uint64_t u = (c - cpu) / SEEN_UNIT, end = u + chunk / SEEN_UNIT;
    if (out || under_range(h, c, c + chunk) || !seen_all(h->seen, u, end)) {
        return;
    }
    const bool gone = lazy ? o2n_commit_drop(&g_o2n_commit, c) == 0
                           : o2n_gb_drop(&g_o2n_gb, c, chunk, &k_gb_ops) == chunk;
    if (!gone) {
        return;
    }
    if (!lazy) {
        __atomic_add_fetch(&g_code_drop, chunk, __ATOMIC_RELAXED);
    }
    h->back.dropped += chunk;
    seen_put(h->seen, u, end, false); /* new code there needs a key again */
}

/* The shader code at [addr, addr + size) has its key. */
static void shader_seen(uint64_t addr, uint64_t size)
{
    bool lazy;
    if (g_seen_off || !size || !can_drop(addr, &lazy)) {
        return;
    }
    if (addr % SEEN_UNIT) {
        O2N_ERR("NVN: no more shader code memory is given back: the code at 0x%lx does not start "
                "at a multiple of 256 bytes",
                LU(addr));
        g_seen_off = true;
        return;
    }
    NvnPoolHost *h = code_pool(addr, size);
    if (!h) {
        return;
    }
    if (!h->seen) {
        const uint64_t units = (h->size + SEEN_UNIT - 1) / SEEN_UNIT;
        h->seen = calloc((units + 63) / 64, sizeof(*h->seen));
    }
    if (!h->seen) {
        return;
    }
    const uint64_t off = addr - (uint64_t)(uintptr_t)h->cpu;
    seen_put(h->seen, off / SEEN_UNIT, (off + size + SEEN_UNIT - 1) / SEEN_UNIT, true);
    const uint64_t chunk = lazy ? 1ull << g_o2n_commit.shift : O2N_GB_CHUNK;
    for (uint64_t c = addr & ~(chunk - 1); c < addr + size; c += chunk) {
        code_chunk_drop(h, c, chunk, lazy);
    }
}

/* --- levels textures leave out (texture_size, nvn.c tex_cut) ----------------
 *
 * Nobody reads the levels a texture leaves out, so after its image is made
 * their whole chunks are given back, data and all. Service thread. */
static uint64_t g_cut_tex, g_cut_bytes, g_cut_given;
static uint32_t g_cut_refused, g_cut_over;

/* Those levels are the lead bytes at off of the pool. */
static void cut_drop(uint32_t slot, NvnPoolHost *h, uint64_t off, uint64_t lead)
{
    const uint64_t a = (uint64_t)(uintptr_t)h->cpu + off;
    bool lazy;
    if (!lead || !can_drop(a, &lazy)) {
        return;
    }
    const uint64_t chunk = lazy ? 1ull << g_o2n_commit.shift : O2N_GB_CHUNK;
    const uint64_t hi = (a + lead) & ~(chunk - 1);
    uint64_t given = 0;
    for (uint64_t c = (a + chunk - 1) & ~(chunk - 1); c < hi;) {
        if (under_range(h, c, c + chunk)) {
            c += chunk;
        } else if (lazy) {
            if (o2n_commit_mapped(&g_o2n_commit, c) &&
                o2n_commit_drop(&g_o2n_commit, c) == 0) {
                given += chunk;
            }
            c += chunk;
        } else {
            /* A whole run of free chunks in one call. */
            uint64_t end = c + chunk;
            while (end < hi && !under_range(h, end, end + chunk)) {
                end += chunk;
            }
            given += o2n_gb_drop(&g_o2n_gb, c, end - c, &k_gb_ops);
            c = end;
        }
    }
    const bool first = !h->back.cut_hi;
    h->back.cut_lo = first || off < h->back.cut_lo ? off : h->back.cut_lo;
    h->back.cut_hi = off + lead > h->back.cut_hi ? off + lead : h->back.cut_hi;
    h->back.dropped += given;
    __atomic_add_fetch(&g_cut_given, given, __ATOMIC_RELAXED);
    static uint32_t told;
    if (given && told < 4) {
        told++;
        O2N_INFO("NVN: memory pool %u: %lu KiB went back to the system from the levels that "
                 "texture_size leaves out of a texture; these span %lu KiB",
                 slot, LU(given >> 10), LU(lead >> 10));
    }
}

/* --- the block over a whole pool ------------------------------------------------- */

/* The pool is finalized: all the runtime has for it goes. */
static void pool_close(uint32_t slot, NvnPoolHost *h)
{
    early_settle(slot, false);
    o2n_nvn_gpu_span_drop(slot); /* first: other blocks can get its addresses next */
    (void)o2n_tex_keep_drop(&g_tex_keep, tex_kept_in_pool, &slot);
    /* The virtual pool's mappings, then what the runtime made over it. */
    o2n_nvn_vpool_destroy(slot);
    ranges_destroy(h);
    free(h->seen);
    h->seen = NULL;
    /* A game thread may name the shaders of a pool here again: after both. */
    __atomic_store_n(&h->prekeyed, 0, __ATOMIC_RELEASE);
    o2n_nvn_ximg_destroy(h->ximg);
    h->noimage = false;
    h->ximg = NULL;
    if (h->mb && h->state == 1) {
        g_nvn.pool_bytes -= h->size;
        o2n_nvn_gone_note(slot, h->gpu, h->size);
        dkMemBlockDestroy(h->mb);
    }
    if (__atomic_load_n(&h->back.at_start, __ATOMIC_ACQUIRE) != 0) {
        gb_take_pool(slot);
    }
    /* In this order: the hash is of the bytes as the game left them. */
    o2n_nvn_nocpu_pool_gone(slot);
    fin_keep(slot);
    h->mb = NULL;
    h->gpu = 0;
    __atomic_store_n(&h->state, 0, __ATOMIC_RELEASE);
}

/* Shader code never runs, so it needs no GPU memory, only an address to name
   shaders by. */
static void pool_open_code(uint32_t slot, NvnPoolHost *h)
{
    h->mb = NULL;
    h->gpu = NVN_SHADER_POOL_GPU(slot);
    o2n_nvn_gpu_span_add(slot, h->gpu, h->size, 0);
    O2N_INFO("NVN: memory pool %u is shader code, which never runs: it gets no GPU memory block, "
             "only the address 0x%lx, by which its shaders are named",
             slot, LU(h->gpu));
    __atomic_store_n(&h->state, 1, __ATOMIC_RELEASE);
}

/* Makes the block over pool slot; state 2 keeps a failure. */
static uint32_t pool_open(uint32_t slot, NvnPoolHost *h)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
    uint32_t rc = k_fail;
    if (!cpu || !h->size || ((cpu | h->size) & 0xFFF) || h->size > 0xFFFFF000ull) {
        O2N_ERR("NVN: no deko3d block could be made for memory pool %u (0x%lx bytes at 0x%lx, "
                "flags 0x%x)",
                slot, LU(h->size), LU(cpu), h->flags);
        goto failed;
    }
    if (early_settle(slot, true)) {
        return 0;
    }
    /* Lazy memory has to be mapped, the GPU cannot fault it in. Only if all
       of it fits: a map that failed half way would leave the process with
       nothing. */
    rc = gpu_commit(h, slot, cpu, h->size);
    if (rc) {
        goto failed;
    }
    const bool own = o2n_nvn_own_images();
    uint32_t flags;
    DkMemBlock mb = pool_memblock(slot, h, 0, h->size, &flags);
    h->noimage = mb && !(flags & DkMemBlockFlags_Image);
    if (!mb) {
        O2N_ERR("NVN: memory pool %u: deko3d made no block for all of it, 0x%lx bytes at 0x%lx",
                slot,
                LU(h->size), LU(cpu));
        rc = k_fail;
        goto failed;
    }
    if (h->noimage && !own) {
        O2N_ERR("NVN: the block over memory pool %u came without deko3d's mappings for images; the "
                "runtime makes its own for the textures there",
                slot);
    }
    pool_publish_block(slot, h, mb, flags);
    return 0;
failed:
    __atomic_store_n(&h->state, 2, __ATOMIC_RELEASE);
    return rc;
}

/* Makes what stands for all of pool slot, if it has not been tried yet: 0 or
   an error result. destroy: takes everything of the pool down again. */
static uint32_t pool_block(uint32_t slot, bool destroy)
{
    if (slot - 1u >= NVN_MAX_POOLS) {
        return k_fail;
    }
    NvnPoolHost *h = &g_nvn.pools[slot - 1];
    if (destroy) {
        pool_close(slot, h);
        return 0;
    }
    if (h->state) {
        return h->state == 1 ? 0 : k_fail;
    }
    if (h->flags & NVN_POOL_SHADER_CODE) {
        pool_open_code(slot, h);
        return 0;
    }
    if (make_device(g_nvn.origin, g_nvn.depth) != 0) {
        return k_fail;
    }
    return h->flags & NVN_POOL_VIRTUAL ? o2n_nvn_vpool_reserve(slot) : pool_open(slot, h);
}

/* mb is the block over the whole pool from now on. */
static void pool_publish_block(uint32_t slot, NvnPoolHost *h, DkMemBlock mb, uint32_t flags)
{
    pool_attr_check(slot, h->cpu, h->size, flags);
    g_nvn.pool_bytes += h->size;
    g_nvn.pools_made++;
    h->mb = mb;
    h->gpu = dkMemBlockGetGpuAddr(mb);
    o2n_nvn_gpu_span_add(slot, h->gpu, h->size, 0);
    __atomic_store_n(&h->state, 1, __ATOMIC_RELEASE); /* last: other threads read h now */
    O2N_INFO("NVN: memory pool %u is at GPU 0x%lx (0x%lx bytes, flags 0x%x); in all %lu MiB in "
             "memory blocks and %lu MiB of lazy memory mapped",
             slot, LU(h->gpu), LU(h->size), h->flags, LU(g_nvn.pool_bytes >> 20),
             LU(o2n_commit_bytes(&g_o2n_commit) >> 20));
}
