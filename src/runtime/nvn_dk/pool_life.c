/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- the life of a pool's blocks and textures ----------------------------------- */

/* A slot's pool, in use or not; NULL for a number that is no slot. */
static NvnPoolHost *pool_at(uint32_t slot)
{
    return slot - 1u < NVN_MAX_POOLS ? &g_nvn.pools[slot - 1] : NULL;
}

/* Its state (NvnPoolHost.state). Other threads read the rest of h after it,
   so what a state promises is written before. */
static void pool_state_set(NvnPoolHost *h, uint32_t state)
{
    __atomic_store_n(&h->state, state, __ATOMIC_RELEASE);
}

/* A block of pool slot goes, with the runtime's image mappings of it, if there
   are any. */
static void gpu_block_drop(uint32_t slot, DkMemBlock mb, uint64_t gpu, uint64_t size,
                           struct NvnXImg **images)
{
    o2n_nvn_ximg_destroy(*images);
    *images = NULL;
    g_nvn.pool_bytes -= size;
    /* Right before, or the destroy's wrap notes it too. */
    o2n_nvn_space_note(O2N_SPACE_BLOCK_GONE, slot, gpu, size, 0);
    dkMemBlockDestroy(mb);
}

/* All partial blocks of pool slot go. */
static void range_drop_all(uint32_t slot, NvnPoolHost *h)
{
    NvnRange *r = h->part.list;
    h->part.list = NULL;
    while (r) {
        NvnRange *const next = r->next;
        gpu_block_drop(slot, r->mb, r->gpu, r->hi - r->lo, &r->ximg);
        free(r);
        r = next;
    }
    /* Game threads look into the table: out of the pool before it is freed. */
    free(__atomic_exchange_n(&h->part.win, NULL, __ATOMIC_RELEASE));
    h->part.n = h->part.nwin = 0;
    h->part.bytes = h->part.win_bytes = 0;
}

/* Counts the changes to the GPU blocks, for tables made from them: raw global
   memory's (raw_refresh). Never 0 at first, as that is "not built yet" there.
   Raised before the index changes. */
static uint32_t g_gpu_blocks_gen = 1;

static uint32_t gpu_blocks_gen(void)
{
    return __atomic_load_n(&g_gpu_blocks_gen, __ATOMIC_ACQUIRE);
}

static void gpu_blocks_change(void)
{
    __atomic_add_fetch(&g_gpu_blocks_gen, 1, __ATOMIC_RELEASE);
}

/* The mark of a block in that index that does not start on a page of its pool. */
#define SPAN_OFF_NONE UINT32_MAX

/* A GPU block of pool slot, size bytes from pool offset off, goes into the
   index of GPU blocks. If the index does not take it (it is full; blocks
   never overlap) every lookup it cannot answer walks the pools. Service
   thread. */
void o2n_nvn_gpu_span_add(uint32_t slot, uint64_t gpu, uint64_t size, uint64_t off)
{
    static bool full;
    gpu_blocks_change();
    const uint64_t page = off >> 12;
    const bool fits = !(off & 0xFFF) && page < SPAN_OFF_NONE;
    if (!gpu || !size ||
        o2n_spanset_add(&g_nvn_gpu_spans,
                        (O2nSpan){.lo = gpu, .hi = gpu + size, .tag = slot,
                                  .aux = fits ? (uint32_t)page : SPAN_OFF_NONE}) ||
        !first_time(&full)) {
        return;
    }
    O2N_INFO("NVN: the index of GPU memory blocks is full (%u; first left out: pool %u's at GPU "
             "0x%lx, 0x%lx bytes): buffer addresses in 2 MiB pieces that pools share are looked up "
             "by a walk over all pools",
             g_nvn_gpu_spans.n, slot, LU(gpu), LU(size));
}

/* All blocks of pool slot leave the index. */
static void gpu_span_drop_all(uint32_t slot)
{
    gpu_blocks_change();
    o2n_spanset_drop(&g_nvn_gpu_spans, slot);
}

/* The slots of textures. Service thread. */
static struct {
    /* The first one that can be free: all before it are taken. A search from
       the start would look at thousands under the lock. */
    uint32_t low;
    /* Finalized textures whose images stay, for commands the game recorded
       before (o2n/texkeep.h). */
    O2nTexKeep kept;
} g_tex_slots;

static void tex_slot_free(uint32_t slot)
{
    NvnTexHost *const h = nvn_tex_host(slot);
    if (!h) {
        return;
    }
    h->fini = h->ok = 0;
    __atomic_store_n(&h->used, 0, __ATOMIC_RELEASE);
    if (g_tex_slots.low >= slot) {
        g_tex_slots.low = slot - 1;
    }
}

/* nvnTextureFinalize, in its place in the queue. A texture with an image is
   kept until O2N_TEX_KEEP others were finalized after it. False: there is no
   such slot. */
static bool tex_fini(uint32_t slot)
{
    NvnTexHost *const h = nvn_tex_host(slot);
    if (h && !h->fini) {
        h->fini = h->ok != 0;
        tex_slot_free(h->fini ? o2n_tex_keep_add(&g_tex_slots.kept, slot) : slot); /* 0: none */
    }
    return h != NULL;
}

/* For o2n_tex_keep_drop: a kept texture of pool *arg, whose memory goes, is
   freed. */
static bool tex_of_pool_free(uint32_t slot, void *arg)
{
    const uint32_t *const pool = arg;
    const NvnTexHost *const h = nvn_tex_host(slot);
    const bool its = h && h->pool == *pool;
    if (its) {
        tex_slot_free(slot);
    }
    return its;
}

/* A part of a pool that a command or an address is for. */
typedef struct {
    uint32_t slot;
    uint64_t off, size;
} PoolPart;

/* --- memory given back with its data ------------------------------------------- */

/* drop_way for the service thread, which sets the tracker of the game's own
   memory up if that was not tried yet. *lazy: it is lazy memory. */
static bool can_drop(uint64_t addr, bool *lazy)
{
    *lazy = o2n_commit_inside(&g_o2n_commit, addr);
    return *lazy || (o2n_nvn_gb_ready() && drop_way(addr) == DROP_OWN);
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

   NvnPoolHost.seen marks each 256 bytes of code that has a key, and knows
   when the game has put other code there since (o2n/codemark.h). Sizes are
   rounded up, which is only right if code starts at multiples of 256: the
   first that does not ends this for the run. */
static bool g_seen_off;

/* The shader code pool that holds [addr, addr + size), NULL if none. */
static NvnPoolHost *code_pool(uint64_t addr, uint64_t size)
{
    const uint32_t top = nvn_pools_top();
    for (NvnPoolHost *h = g_nvn.pools; h < g_nvn.pools + top; h++) {
        const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
        if (h->used && cpu && !(cpu % O2N_CODE_UNIT) && (h->flags & NVN_POOL_SHADER_CODE) &&
            addr >= cpu && addr + size <= cpu + h->size) {
            return h;
        }
    }
    return NULL;
}

/* Gives back the chunk of pool h's code at c, if all its code has a key and
   nothing keeps it. */
static void code_chunk_drop(NvnPoolHost *h, uint64_t c, uint64_t chunk, bool lazy)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
    if (c < cpu || c + chunk > cpu + h->size) {
        return; /* the pool has only a part of it */
    }
    if (chunk_away(c, lazy) || under_range(h, c, c + chunk)) {
        return;
    }
    const uint64_t stale = h->seen.stale;
    if (!o2n_code_all_marked(&h->seen, h->cpu, c - cpu, chunk)) {
        static uint32_t told;
        const uint64_t more = h->seen.stale - stale;
        if (more && told < 8) {
            told++;
            O2N_INFO("NVN: the game put other shaders over %lu KiB of code that had its key, at "
                     "0x%lx: that chunk stays until they have theirs",
                     LU(more * O2N_CODE_UNIT >> 10), LU(c));
        }
        return;
    }
    if (chunks_drop(c, chunk, lazy) != chunk) {
        return;
    }
    if (!lazy) {
        __atomic_add_fetch(&g_ended.code, chunk, __ATOMIC_RELAXED);
    }
    h->back.dropped += chunk;
    o2n_code_given(&h->seen, c - cpu, chunk);
}

/* For the line about a shader whose key is lost (programs.c, game threads): how
   often the memory at addr went back, and how many marks of its pool were of
   code that was not there any more. A shader set before its code was loaded
   shows as never given back. */
void o2n_nvn_code_told(uint64_t addr, uint32_t *given, uint64_t *stale)
{
    const NvnPoolHost *const h = code_pool(addr, 1);
    *given = h ? o2n_code_times_given(&h->seen, addr - (uint64_t)(uintptr_t)h->cpu) : 0;
    *stale = h ? __atomic_load_n(&h->seen.stale, __ATOMIC_RELAXED) : 0;
}

/* The shader code at [addr, addr + size) has its key. */
static void shader_seen(uint64_t addr, uint64_t size)
{
    bool lazy;
    if (g_seen_off || !size || !can_drop(addr, &lazy)) {
        return;
    }
    if (addr % O2N_CODE_UNIT) {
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
    if (!h->seen.group && !o2n_code_marks_make(&h->seen, h->size)) {
        return;
    }
    o2n_code_mark(&h->seen, h->cpu, addr - (uint64_t)(uintptr_t)h->cpu, size);
    const uint64_t chunk = chunk_size(lazy);
    for (uint64_t c = addr & ~(chunk - 1); c < addr + size; c += chunk) {
        code_chunk_drop(h, c, chunk, lazy);
    }
}

/* --- texture_size: levels that textures leave out --------------------------------
 *
 * Nobody reads the levels a texture leaves out, so after its image is made
 * their whole chunks are given back, data and all. Service thread. */

/* For their status line (cut_log), relaxed atomics. */
static struct {
    uint64_t textures;       /* that are cut */
    uint64_t bytes, given;   /* left out, and of that given back */
    uint32_t refused, over;  /* uses of such a level; textures laid over some */
} g_cut;

/* Those levels are that part of pool h. */
static void cut_drop(NvnPoolHost *h, PoolPart cut)
{
    const uint64_t a = (uint64_t)(uintptr_t)h->cpu + cut.off, end = cut.off + cut.size;
    bool lazy;
    if (!cut.size || !can_drop(a, &lazy)) {
        return;
    }
    /* Runs of whole chunks between the partial blocks. */
    const uint64_t chunk = chunk_size(lazy), hi = (a + cut.size) & ~(chunk - 1);
    uint64_t given = 0, run = (a + chunk - 1) & ~(chunk - 1);
    for (uint64_t c = run; c < hi; c += chunk) {
        if (under_range(h, c, c + chunk)) {
            given += c > run ? chunks_drop(run, c - run, lazy) : 0;
            run = c + chunk;
        }
    }
    given += hi > run ? chunks_drop(run, hi - run, lazy) : 0;
    if (!h->back.cut_hi || cut.off < h->back.cut_lo) {
        h->back.cut_lo = cut.off;
    }
    h->back.cut_hi = end > h->back.cut_hi ? end : h->back.cut_hi;
    h->back.dropped += given;
    __atomic_add_fetch(&g_cut.given, given, __ATOMIC_RELAXED);
    static uint32_t told;
    if (given && told < 4) {
        told++;
        O2N_INFO("NVN: memory pool %u: %lu KiB went back to the system from the levels that "
                 "texture_size leaves out of a texture; these span %lu KiB",
                 cut.slot, LU(given >> 10), LU(cut.size >> 10));
    }
}

/* --- the block over a whole pool ------------------------------------------------- */

/* The end of a pool, in the four steps of pool_close. First its places in the
   index, before anything else: other blocks can get its addresses next. Then
   what shows its memory to the GPU in parts. */
static void pool_close_parts(uint32_t slot, NvnPoolHost *h)
{
    gpu_span_drop_all(slot);
    o2n_tex_keep_drop(&g_tex_slots.kept, tex_of_pool_free, &slot);
    o2n_nvn_vpool_destroy(slot);
    range_drop_all(slot, h);
}

/* What is known of its shader code. */
static void pool_close_code(NvnPoolHost *h)
{
    o2n_code_marks_end(&h->seen);
    /* Last: a game thread may name the shaders of a pool here from now on. */
    __atomic_store_n(&h->prekeyed, 0, __ATOMIC_RELEASE);
}

/* The block over all of it, which a virtual or shader code pool has not. */
static void pool_close_whole(uint32_t slot, NvnPoolHost *h)
{
    if (h->mb && h->state == 1) {
        gpu_block_drop(slot, h->mb, h->gpu, h->size, &h->ximg);
    }
    h->noimage = false;
}

/* The GPU sees none of its memory now. In this order: what the runtime notes
   of the data is a hash of the bytes as the game left them. */
static void pool_close_memory(uint32_t slot, NvnPoolHost *h)
{
    gb_pool_end(slot, h);
    o2n_nvn_nocpu_pool_gone(slot);
    fin_keep(h);
}

/* The pool is finalized: all the runtime has for it goes. */
static uint32_t pool_close(uint32_t slot)
{
    NvnPoolHost *const h = pool_at(slot);
    if (!h) {
        return k_fail;
    }
    early_settle(slot, false);
    pool_close_parts(slot, h);
    pool_close_code(h);
    pool_close_whole(slot, h);
    pool_close_memory(slot, h);
    h->mb = NULL;
    h->gpu = 0;
    pool_state_set(h, 0);
    return 0;
}

/* Pool slot has its GPU address, over all of it: other threads use it from
   here on. */
static void pool_open_done(uint32_t slot, NvnPoolHost *h, DkMemBlock mb, uint64_t gpu)
{
    h->mb = mb;
    h->gpu = gpu;
    o2n_nvn_gpu_span_add(slot, gpu, h->size, 0);
    pool_state_set(h, 1);
}

/* Shader code never runs, so it needs no GPU memory, only an address to name
   shaders by. */
static void pool_open_code(uint32_t slot, NvnPoolHost *h)
{
    pool_open_done(slot, h, NULL, NVN_SHADER_POOL_GPU(slot));
    O2N_INFO("NVN: memory pool %u is shader code, which never runs: it gets no GPU memory block, "
             "only the address 0x%lx, by which its shaders are named",
             slot, LU(h->gpu));
}

/* Makes the block over pool slot. */
static uint32_t pool_open(uint32_t slot, NvnPoolHost *h)
{
    const uint64_t cpu = (uint64_t)(uintptr_t)h->cpu;
    if (!cpu || !h->size || ((cpu | h->size) & 0xFFF) || h->size > BLOCK_SIZE_MAX) {
        O2N_ERR("NVN: no deko3d block could be made for memory pool %u (0x%lx bytes at 0x%lx, "
                "flags 0x%x)",
                slot, LU(h->size), LU(cpu), h->flags);
        return k_fail;
    }
    if (early_settle(slot, true)) {
        return 0;
    }
    /* Lazy memory has to be mapped, the GPU cannot fault it in. Only if all
       of it fits: a map that failed half way would leave the process with
       nothing. */
    const uint32_t rc = gpu_commit(h, slot, cpu, h->size);
    if (rc) {
        return rc;
    }
    const bool own = own_images();
    uint32_t flags;
    DkMemBlock mb = pool_memblock(slot, h, 0, h->size, &flags);
    h->noimage = mb && !(flags & DkMemBlockFlags_Image);
    if (!mb) {
        O2N_ERR("NVN: memory pool %u: deko3d made no block for all of it, 0x%lx bytes at 0x%lx",
                slot, LU(h->size), LU(cpu));
        return k_fail;
    }
    if (h->noimage && !own) {
        O2N_ERR("NVN: the block over memory pool %u came without deko3d's mappings for images; the "
                "runtime makes its own for the textures there",
                slot);
    }
    pool_publish_block(slot, h, mb, flags);
    return 0;
}

/* What stands for all of pool slot is there: 0, or an error result. It is made
   if that was not tried yet; a failure lasts. */
static uint32_t pool_ready(uint32_t slot)
{
    NvnPoolHost *const h = pool_at(slot);
    if (!h || h->state) {
        return h && h->state == 1 ? 0 : k_fail;
    }
    uint32_t rc = 0;
    if (h->flags & NVN_POOL_SHADER_CODE) {
        pool_open_code(slot, h);
    } else if (!device_ready()) {
        rc = k_fail; /* and may be asked again */
    } else if (h->flags & NVN_POOL_VIRTUAL) {
        rc = o2n_nvn_vpool_reserve(slot);
    } else if ((rc = pool_open(slot, h)) != 0) {
        pool_state_set(h, 2);
    }
    return rc;
}

/* mb is the block over the whole pool from now on. */
static void pool_publish_block(uint32_t slot, NvnPoolHost *h, DkMemBlock mb, uint32_t flags)
{
    pool_attr_check(slot, (uint64_t)(uintptr_t)h->cpu, h->size, flags);
    g_nvn.pool_bytes += h->size;
    pool_open_done(slot, h, mb, dkMemBlockGetGpuAddr(mb));
    O2N_INFO("NVN: memory pool %u is at GPU 0x%lx (0x%lx bytes, flags 0x%x); in all %lu MiB in "
             "memory blocks and %lu MiB of lazy memory mapped",
             slot, LU(h->gpu), LU(h->size), h->flags, LU(g_nvn.pool_bytes >> 20),
             LU(o2n_commit_bytes(&g_o2n_commit) >> 20));
}

/* --- the GPU address of a part of a pool ------------------------------------------ */

/* The part's GPU address: in the block over the whole pool, else in a partial
   one, made if needed. 0: not possible. A shader code pool's address only
   names its shaders (nvn_priv.h NVN_SHADER_POOL_GPU); with data it is one the
   GPU can read. */
static uint64_t pool_part_gpu(PoolPart p, bool data)
{
    const NvnPoolHost *const h = pool_at(p.slot);
    if (!h) {
        return 0;
    }
    const uint32_t code = h->flags & NVN_POOL_SHADER_CODE;
    if (!h->state && (code || (h->flags & NVN_POOL_VIRTUAL))) {
        pool_ready(p.slot); /* the name, or a virtual pool's address range */
    }
    early_settle(p.slot, true);
    if (h->state != 1 || (data && code)) {
        const NvnRange *r = range_get(p.slot, p.off, p.size);
        return r ? r->gpu + (p.off - r->lo) : 0;
    }
    if (p.off >= h->size) {
        return 0;
    }
    if (h->virt.pool) {
        (void)o2n_nvn_vpool_ensure(p.slot, p.off, p.size); /* runs that wait for a first use */
    }
    return h->gpu + p.off;
}

/* The stand-in: one zeroed block for all buffers whose memory could not be
   mapped (no room). With no address the game's commands would go to 0, which
   fails the GPU channel, and everything after it is lost. So the GPU reads
   zeros, or what another such buffer's commands wrote there; the CPU's
   writes never get to it. */
#define STANDIN_SIZE (8u << 20) /* and no larger buffer */
static struct {
    DkMemBlock mb;
    bool tried;    /* once for a device */
    uint32_t uses; /* buffers that got it */
} g_standin;

/* All of it; address 0 if there is no memory for it. */
static DkBufExtents standin_buf(void)
{
    if (first_time(&g_standin.tried)) {
        DkMemBlockMaker mk;
        dkMemBlockMakerDefaults(&mk, g_nvn.dev, STANDIN_SIZE);
        mk.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
        g_standin.mb = memblock_create(&mk);
        if (g_standin.mb) {
            memset(dkMemBlockGetCpuAddr(g_standin.mb), 0, STANDIN_SIZE);
        } else {
            O2N_ERR("NVN: no memory for the block that stands in for buffers without any");
        }
    }
    return (DkBufExtents){g_standin.mb ? dkMemBlockGetGpuAddr(g_standin.mb) : 0, STANDIN_SIZE};
}

/* The device goes; the next one gets a new block when it needs it. */
static void standin_drop(void)
{
    block_free(&g_standin.mb);
    g_standin.tried = false;
}

/* The address for a buffer in a part of a pool that got none. */
static uint64_t standin_gpu(PoolPart p)
{
    if (p.size > STANDIN_SIZE) {
        ONCE("NVN: no GPU memory for a buffer of 0x%lx bytes, and the stand-in block is smaller: "
             "it gets the address 0",
             LU(p.size));
        return 0;
    }
    const uint64_t gpu = standin_buf().addr;
    if (gpu) {
        const uint32_t n = ++g_standin.uses;
        if (n <= 8 || !(n & (n - 1))) {
            O2N_ERR("NVN: a buffer is bound without memory that the GPU has, number %u (pool %u, "
                    "offset 0x%lx, 0x%lx bytes); it gets the block that all such share, and its "
                    "draw comes out wrong",
                    n, p.slot, LU(p.off), LU(p.size));
        }
    }
    return gpu;
}
