/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn.c, which includes it. */

/* --- pools and their GPU addresses --------------------------------------------- */

static NvnPoolHost *pool_at(uint32_t slot)
{
    return slot - 1u < NVN_MAX_POOLS ? &g_nvn.pools[slot - 1u] : NULL;
}

/* The runtime's record of the game's pool object, NULL if it is not one. */
static NvnPoolHost *pool_host(const NvnPool *p)
{
    return p && p->magic == NVN_POOL_MAGIC ? pool_at(p->slot) : NULL;
}

/* Whether the pool has one GPU address for all of it: its own memory block,
   a virtual pool's range or a shader code pool's made-up address. */
static bool pool_whole(const NvnPoolHost *h)
{
    return __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == 1;
}

/* The pool's GPU address, 0 if it cannot have one. The first use makes it. */
static uint64_t pool_gpu(const NvnPool *p)
{
    enum { NOT_ASKED }; /* NvnPoolHost.state */
    const NvnPoolHost *const h = pool_host(p);
    if (h && __atomic_load_n(&h->state, __ATOMIC_ACQUIRE) == NOT_ASKED) {
        rpc(&(NvnCall){.op = NC_POOL_BLOCK, .a = {p->slot}});
    }
    return h && pool_whole(h) ? h->gpu : 0;
}

/* The GPU address of [off, off + size) if one partial block of the pool
   covers it, else 0. The window index gives it without a service call. */
static uint64_t partial_addr(const NvnPoolHost *h, uint64_t off, uint64_t size)
{
    NvnRange **win = __atomic_load_n(&h->part.win, __ATOMIC_ACQUIRE);
    uint64_t w = off >> NVN_RANGE_SHIFT;
    if (!win || w >= h->part.nwin) {
        return 0;
    }
    const NvnRange *const r = __atomic_load_n(&win[w], __ATOMIC_ACQUIRE);
    return r && off >= r->lo && off + size <= r->hi ? r->gpu + (off - r->lo) : 0;
}

/* Asks the service thread for the address, and memory where there is none. */
static uint64_t range_call(uint32_t slot, uint64_t off, uint64_t size, uint32_t how)
{
    enum { SLOT, OFFSET, SIZE, GPU, HOW };
    NvnCall c = {.op = NC_RANGE,
                 .a = {[SLOT] = slot, [OFFSET] = off, [SIZE] = size, [HOW] = how}};
    rpc(&c); /* it fails: GPU stays 0 */
    return c.a[GPU];
}

/* The GPU address of [off, off + size) in the pool of a slot; 0 if there is
   none. For whom, in the bits of NC_RANGE:
     0                  the game is told it
     NVN_RANGE_DATA     the GPU itself reads or writes there
     NVN_RANGE_STANDIN  (buffers) if the range cannot get memory, the address of
                        the service's stand-in block, so that the GPU never reads
                        at 0
   The first two differ in a shader code pool only. It can have partial blocks,
   made for textures in it before it had an address of its own, and those are
   for the GPU: the game names its shaders by the addresses it is told, and a
   real one could not be traced back to the shader's code
   (NVN_SHADER_POOL_GPU). It gets the made-up address, from the service
   thread. */
static uint64_t slot_addr(uint32_t slot, int64_t off, uint64_t size, uint32_t who)
{
    NvnPoolHost *const h = pool_at(slot);
    if (!h || off < 0) {
        return 0;
    }
    const uint64_t at = (uint64_t)off, bytes = size ? size : 1;
    const bool code = h->flags & NVN_POOL_SHADER_CODE;
    if (!code) {
        who &= ~NVN_RANGE_DATA;
    }
    if (!(who & NVN_RANGE_DATA)) {
        /* The game now knows an address in this virtual pool, so from here on
           MapVirtual has to map each run at once (nvn_vpool.c). */
        if ((h->flags & NVN_POOL_VIRTUAL) && !__atomic_load_n(&h->virt.told, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&h->virt.told, 1, __ATOMIC_RELEASE);
        }
        /* Runs still to be mapped (virt.pending): the service thread has to map those
           under the range before the address is used. */
        if (pool_whole(h) && !__atomic_load_n(&h->virt.pending, __ATOMIC_ACQUIRE)) {
            return h->gpu + at;
        }
    }
    const bool blocks = !code || (who & NVN_RANGE_DATA);
    const uint64_t gpu = blocks ? partial_addr(h, at, bytes) : 0;
    return gpu ? gpu : range_call(slot, at, bytes, who);
}

static uint64_t pool_addr(const NvnPool *p, int64_t off, uint64_t size, uint32_t who)
{
    return pool_host(p) ? slot_addr(p->slot, off, size, who) : 0;
}

/* The shader code pool (its slot) whose made-up addresses have [a, a + n),
   with the offset in it in *off; 0 if none. a is one of NVN_SHADER_POOL_LO
   to HI. */
static uint32_t shader_pool_at(uint64_t a, uint64_t n, uint64_t *off)
{
    const uint32_t slot = (uint32_t)((a - NVN_SHADER_POOL_GPU(0)) >> 32);
    const uint64_t base = NVN_SHADER_POOL_GPU(slot);
    const NvnPoolHost *h = pool_at(slot);
    *off = a - base;
    if (!h || !__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) || !(h->flags & NVN_POOL_SHADER_CODE) ||
        !pool_whole(h) || h->gpu != base) {
        return 0;
    }
    return *off + (n ? n : 1) <= h->size ? slot : 0;
}

/* The game gave a command a buffer address in the space where shader code
   pools have their made-up addresses (nvnBufferGetAddress of a buffer in
   one): the real address of those n bytes, or a itself if no such pool holds
   them. shrink: as for buf_addr. */
static uint64_t shader_pool_data(uint64_t a, uint64_t n, const char *what, bool shrink)
{
    uint64_t off, gpu = 0;
    const uint32_t slot = shader_pool_at(a, shrink ? 1 : n, &off);
    if (slot) {
        const uint64_t room = pool_at(slot)->size - off;
        n = n < room ? n : room;
        gpu = slot_addr(slot, (int64_t)off, n, NVN_RANGE_DATA | NVN_RANGE_STANDIN);
        NOTE_ONCE("NVN: %s: 0x%lx is not a GPU address but the data of shader code pool %u, at + "
                  "0x%lx; 0x%lx is taken for it (0x%lx bytes)",
                  what, (unsigned long)a, slot, (unsigned long)off, (unsigned long)gpu,
                  (unsigned long)n);
    } else {
        ONCE("NVN: %s: address 0x%lx is among those the runtime gives shader code pools, but "
             "no pool has it; used as it is",
             what, (unsigned long)a);
    }
    return gpu ? gpu : a;
}

/* --- buffer addresses that are CPU pointers -------------------------------------
 *
 * On a Switch 2 a pool made over the game's own memory has the same address
 * on the GPU as on the CPU (o2n/nvn_vmap.h), so a game may hand a command the
 * pointer it writes through. Here a pool's GPU address is another one. Every
 * buffer address in a command (copies, ClearBuffer, uniform, storage, vertex
 * and index buffers, indirect and multi-draw arguments, indirect dispatch,
 * counter and value reports, UpdateUniformBuffer) is therefore checked, and
 * a pointer into a pool's memory is turned into the GPU address of its bytes.
 *
 * This runs tens of thousands of times a frame, so it goes in steps. First a
 * bitmap with one bit per 2 MiB of the 39-bit address space, set where any
 * pool ever had memory: a clear bit means a GPU address, and most calls end
 * there. A plain bound on the numbers would not do, as the heap lands
 * somewhere else on every boot and can overlap deko3d's GPU range; when it
 * does, most GPU addresses pass the bitmap. Then the index of all GPU blocks
 * the runtime handed out (g_nvn_gpu_spans, a binary search) says whether it
 * is one of those. Only what is left is looked up in the pools' memory. */
enum {
    CPU_GRAIN_SHIFT = 21,
    CPU_GRAINS = 1 << (39 - CPU_GRAIN_SHIFT)
};
static uint64_t g_cpu_map[CPU_GRAINS / 64];
static bool g_cpu_far;      /* a pool had memory past the bitmap's end */
static uint32_t g_pool_top; /* the highest slot a pool ever had */

O2nSpanSet g_nvn_gpu_spans;
NvnAddrStat g_nvn_addr;

/* Raises *high to v, if it is lower. */
static void raise_to(uint32_t *high, uint32_t v)
{
    uint32_t was = __atomic_load_n(high, __ATOMIC_RELAXED);
    while (was < v) {
        if (__atomic_compare_exchange_n(high, &was, v, true, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
            return;
        }
    }
}

/* Sets the bits of the grains from `at` to `last`. */
static void cpu_map_add(uint64_t at, uint64_t last)
{
    if (last >= CPU_GRAINS) {
        /* No bits up there: from now on all such addresses are looked up. */
        __atomic_store_n(&g_cpu_far, true, __ATOMIC_RELEASE);
        last = CPU_GRAINS - 1;
    }
    for (; at <= last; at++) {
        __atomic_fetch_or(&g_cpu_map[at / 64], 1ull << (at % 64), __ATOMIC_RELEASE);
    }
}

/* A pool was made in slot, over [mem, mem + size); a virtual one has no mem. */
static void cpu_span_note(uint32_t slot, const void *mem, uint64_t size)
{
    const uint64_t start = (uint64_t)(uintptr_t)mem;
    if (start && size) {
        cpu_map_add(start >> CPU_GRAIN_SHIFT, (start + size - 1) >> CPU_GRAIN_SHIFT);
    }
    raise_to(&g_pool_top, slot);
}

/* The first step: may a be a pointer into a pool's memory at all? */
static inline bool cpu_grain_hit(uint64_t a)
{
    uint64_t grain = a >> CPU_GRAIN_SHIFT;
    if (grain >= CPU_GRAINS) {
        return __atomic_load_n(&g_cpu_far, __ATOMIC_ACQUIRE);
    }
    return (__atomic_load_n(&g_cpu_map[grain / 64], __ATOMIC_ACQUIRE) >> (grain % 64)) & 1;
}

/* Whether a lies in the pool's whole GPU block or in one of its partial
   blocks: a walk over all its windows, thousands for a large pool. A block
   covers many windows in a row, and is looked at once for them. */
static bool pool_gpu_holds(const NvnPoolHost *h, uint64_t a)
{
    if (pool_whole(h) && h->gpu && a - h->gpu < h->size) {
        return true;
    }
    NvnRange **at = __atomic_load_n(&h->part.win, __ATOMIC_ACQUIRE);
    const NvnRange *last = NULL;
    for (uint32_t left = at ? h->part.nwin : 0; left; left--) {
        const NvnRange *r = __atomic_load_n(at++, __ATOMIC_ACQUIRE);
        if (r == last) {
            continue;
        }
        last = r;
        if (r && a - r->gpu < r->hi - r->lo) {
            return true;
        }
    }
    return false;
}

/* The second step: is a in a GPU block the runtime gave out? The index also
   has partial blocks that a larger one has replaced in the windows. They
   stay mapped as long as the pool lives, so their addresses still count. */
static bool gpu_given(uint64_t a)
{
    const O2nSpanAnswer in = o2n_spanset_find(&g_nvn_gpu_spans, a);
    if (in.found >= 0) {
        const NvnPoolHost *h = in.found ? pool_at(in.span.tag) : NULL;
        return h && __atomic_load_n(&h->used, __ATOMIC_ACQUIRE);
    }
    /* The index cannot say (it was full): look at every pool. */
    __atomic_add_fetch(&g_nvn_addr.walks, 1, __ATOMIC_RELAXED);
    const NvnPoolHost *h = g_nvn.pools;
    const NvnPoolHost *const end = h + __atomic_load_n(&g_pool_top, __ATOMIC_ACQUIRE);
    while (h < end && !(__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) && pool_gpu_holds(h, a))) {
        h++;
    }
    return h < end;
}

/* Where in the memory of the pools a range of CPU addresses is. */
typedef struct {
    uint32_t slot; /* of the pool that holds all of it, 0: none does */
    bool cross;    /* then: some pool holds its first byte, but not its last */
    uint64_t off;  /* in the pool */
} CpuPlace;

/* The third step: where [a, a + n) is. */
static CpuPlace cpu_place(uint64_t a, uint64_t n)
{
    CpuPlace found = {0};
    const uint32_t pools = cpu_grain_hit(a) ? __atomic_load_n(&g_pool_top, __ATOMIC_ACQUIRE) : 0;
    for (uint32_t i = 0; i < pools && !found.slot; i++) {
        const NvnPoolHost *const h = &g_nvn.pools[i];
        if (!__atomic_load_n(&h->used, __ATOMIC_ACQUIRE) || !h->cpu || (h->flags & NVN_POOL_VIRTUAL)) {
            continue; /* a virtual pool has no memory of its own */
        }
        const int in =
            o2n_cpuaddr_in_pool(a, n, (uint64_t)(uintptr_t)h->cpu, h->size, &found.off);
        found.slot = in == O2N_CPUADDR_IN ? i + 1 : 0;
        found.cross |= in == O2N_CPUADDR_CROSS;
    }
    return found;
}

/* The info line about n bytes at a, a pointer into the memory of a pool that
   a command was given and that was turned into gpu, 0: into nothing. With what the CPU reads
   halfway in: a movie player fills its source just before the copy, so a GPU
   result that does not match this word means the GPU read other memory. */
static void cpu_pointer_log(const char *what, uint64_t a, uint64_t n, const CpuPlace *at,
                            uint64_t gpu)
{
    if (!gpu) {
        O2N_INFO("NVN: %s: 0x%lx is where the CPU sees pool %u, at + 0x%lx, and the GPU has no "
                 "address for those 0x%lx bytes; the number is used as it is",
                 what, (unsigned long)a, at->slot, (unsigned long)at->off, (unsigned long)n);
        return;
    }
#define CPU_POINTER_LOG(more, ...)                                                                 \
    O2N_INFO("NVN: %s: 0x%lx is not a GPU address here but where the CPU sees pool %u, at + "      \
             "0x%lx (on a Switch 2 both are the same); 0x%lx is taken for it (0x%lx bytes" more,   \
             what, (unsigned long)a, at->slot, (unsigned long)at->off, (unsigned long)gpu,         \
             (unsigned long)n, ##__VA_ARGS__)
    if (g_nvn.pools[at->slot - 1].flags & NVN_POOL_CPU_NO_ACCESS) {
        CPU_POINTER_LOG(")"); /* its pages may have been given back: not read */
    } else {
        const uint64_t mid = (a + n / 2) & ~3ull;
        CPU_POINTER_LOG("; at +0x%lx the CPU now reads %08x)", (unsigned long)(mid - a),
                        *(const volatile uint32_t *)(uintptr_t)mid);
    }
#undef CPU_POINTER_LOG
}

/* a is in a GPU block the runtime gave out. A number that is a pointer as well
   counts as the GPU address; the first few are looked up all the same, to
   have that logged. */
static void gpu_address_look(uint64_t a, uint64_t n, const char *what)
{
    enum { LOOKS = 16 };
    static uint32_t looks;
    if (__atomic_add_fetch(&looks, 1, __ATOMIC_RELAXED) <= LOOKS && cpu_place(a, n).slot) {
        NOTE_ONCE("NVN: %s: address 0x%lx fits both a GPU address the game got from the "
                  "runtime and the memory of a pool; taken as the GPU address",
                  what, (unsigned long)a);
    }
}

/* Steps two and three. *noted: this command's one info line was written. */
static uint64_t buf_addr_lookup(uint64_t a, uint64_t n, const char *what, bool *noted,
                                bool shrink)
{
    if (gpu_given(a)) {
        gpu_address_look(a, n, what);
        return a;
    }
    CpuPlace at = cpu_place(a, n);
    const bool runs_out = !at.slot && at.cross;
    if (runs_out && shrink) {
        ONCE("NVN: %s: the 0x%lx bytes at 0x%lx start inside a pool's memory and run out of it; "
             "they are taken up to its end",
             what, (unsigned long)n, (unsigned long)a);
        at = cpu_place(a, 1);
        n = at.slot ? pool_at(at.slot)->size - at.off : 1;
    }
    if (at.slot) {
        const uint64_t gpu =
            slot_addr(at.slot, (int64_t)at.off, n, NVN_RANGE_DATA | NVN_RANGE_STANDIN);
        if (!__atomic_exchange_n(noted, true, __ATOMIC_RELAXED)) {
            cpu_pointer_log(what, a, n, &at, gpu);
        }
        return gpu ? gpu : a;
    }
    if (at.cross) {
        ONCE("NVN: %s: the 0x%lx bytes at 0x%lx start inside a pool's memory and run out of it; "
             "their address is not translated",
             what, (unsigned long)n, (unsigned long)a);
    }
    return a; /* no pool's: the game's own business */
}

/* The GPU address for the n bytes at a, an address the game gave the command
   what. shrink: bytes that run past the end of the pool they begin in are
   still moved, those up to its end, instead of left alone. */
static uint64_t buf_addr(uint64_t a, uint64_t n, const char *what, bool *noted, bool shrink)
{
    if (a >= NVN_SHADER_POOL_LO && a < NVN_SHADER_POOL_HI) {
        return shader_pool_data(a, n, what, shrink); /* past the GPU's 40 bits: a made-up address */
    }
    if (cpu_grain_hit(a)) {
        const uint64_t start = armGetSystemTick();
        a = buf_addr_lookup(a, n, what, noted, shrink);
        __atomic_add_fetch(&g_nvn_addr.slow, 1, __ATOMIC_RELAXED);
        __atomic_add_fetch(&g_nvn_addr.ticks, armGetSystemTick() - start, __ATOMIC_RELAXED);
    }
    return a;
}

static uint64_t game_buf_addr(uint64_t a, uint64_t n, const char *what, bool *noted)
{
    return buf_addr(a, n, what, noted, false);
}

/* Index buffers: indices past the pool's end are wrong whatever is done, but
   the ones before it can still be right. And the arguments of multi-draws: the
   game may name more draws than it has room for, as a count says how many
   there are. */
static uint64_t game_idx_addr(uint64_t a, uint64_t n, const char *what, bool *noted)
{
    return buf_addr(a, n, what, noted, true);
}

/* The pool (1-based slot) with a GPU block around gpu, from the index alone:
   0 none, -1 the index cannot say. Diagnostics read a descriptor per draw,
   and walking thousands of pools for each would eat the service thread. */
int o2n_nvn_gpu_pool(uint64_t gpu)
{
    const O2nSpanAnswer in = o2n_spanset_find(&g_nvn_gpu_spans, gpu);
    if (in.found <= 0) {
        return in.found;
    }
    return in.span.tag <= nvn_pools_top() ? (int)in.span.tag : 0;
}

/* Where the CPU sees [gpu, gpu + size) if h has all of it, with one GPU block
   and CPU memory; else NULL. */
static const uint8_t *pool_cpu_at(const NvnPoolHost *h, uint64_t gpu, uint64_t size)
{
    if (!h->used || !h->cpu || !pool_whole(h) || gpu < h->gpu) {
        return NULL;
    }
    const uint64_t off = gpu - h->gpu;
    return off + size <= h->size ? h->cpu + off : NULL;
}

/* The CPU's pointer to [gpu, gpu + size), if one pool with a whole GPU block
   and CPU memory holds it all; else NULL. */
const uint8_t *o2n_nvn_gpu_to_cpu(uint64_t gpu, uint64_t size)
{
    const int in = o2n_nvn_gpu_pool(gpu);
    /* The one pool, or all of them where the index cannot say. */
    const NvnPoolHost *h = &g_nvn.pools[in > 0 ? in - 1 : 0];
    const NvnPoolHost *const end = h + (in < 0 ? nvn_pools_top() : in > 0);
    const uint8_t *found = NULL;
    while (!found && h < end) {
        found = pool_cpu_at(h++, gpu, size);
    }
    return found;
}

/* --- CPU caches (gpu_cached_pools) -----------------------------------------------
 *
 * In the Switch 2's NVN driver nvnMemoryPoolFlushMappedRange and
 * InvalidateMappedRange are a bare ret: its GPU sees the CPU's caches. So its
 * games write CPU-cached pools and never flush what matters, and may have no
 * uncached pool at all. The Switch 1's GPU does not see the caches, and a
 * write that stays in a line is lost to it. By default (uncached) the memory
 * blocks of such pools are therefore mapped uncached for the CPU, as a
 * Switch 1 maps CPU-uncached pools: writes land in memory, reads are slow.
 * Pools the GPU never uses (shader code, command memory, which holds the
 * runtime's own records) get no block and stay cached. */
static uint32_t g_cached_pools = O2N_CACHED_POOLS_UNCACHED;
/* The kernel left some GPU block over a cached pool cached for the CPU, as it
   does when a page is in an IPC call (libnx ignores that refusal; nvn_dk.c
   pool_attr_check finds it). From then on the game's flushes are done. */
static bool g_cached_left;

/* True for a pool that is cached for the CPU on the Switch 1 too. */
bool o2n_nvn_pool_cpu_cached(uint32_t flags)
{
    return g_cached_pools == O2N_CACHED_POOLS_CACHED && (flags & NVN_POOL_CPU_CACHED);
}

/* Service thread. For good: a flush too many costs little. */
void o2n_nvn_cached_pool_left(void)
{
    __atomic_store_n(&g_cached_left, true, __ATOMIC_RELAXED);
}

/* dcache_flush, but not of lazy memory that is not mapped yet: there is
   nothing in the caches for it, and dc civac there faults and maps it, so
   flushing a large new pool could use up all memory. */
static void dcache_flush_lazy(uint8_t *p, uint64_t n)
{
    const O2nCommit *const heap = &g_o2n_commit;
    uint64_t a = (uintptr_t)p;
    const uint64_t end = a + n;
    if (!o2n_commit_inside(heap, a)) { /* a pool is in the lazy heap or not, as a whole */
        dcache_flush(p, n);
        return;
    }
    const uint64_t chunk = 1ull << heap->shift;
    while (a < end) {
        uint64_t start = a;
        while (a < end && o2n_commit_mapped(heap, a)) {
            a = (a & ~(chunk - 1)) + chunk;
        }
        if (a != start) { /* a run of mapped chunks */
            dcache_flush((void *)(uintptr_t)start, (a < end ? a : end) - start);
        }
        a = (a & ~(chunk - 1)) + chunk; /* over the one that is not */
    }
}

/* The game's flush or invalidate of a pool range. With gpu_cached_pools =
   uncached there is nothing to do: what a GPU block covers is uncached, and
   the rest is cleaned when a block is made over it (libnx nvMapCreate, and
   the kernel as it changes the attribute). */
static void cache_flush(const NvnPool *p, int64_t off, size_t n)
{
    const NvnPoolHost *h = pool_host(p);
    if (!h || !h->cpu || !(h->flags & NVN_POOL_CPU_CACHED) || off < 0 ||
        (uint64_t)off >= h->size || !n) {
        return;
    }
    if (g_cached_pools != O2N_CACHED_POOLS_CACHED &&
        !__atomic_load_n(&g_cached_left, __ATOMIC_RELAXED)) {
        return;
    }
    uint64_t room = h->size - (uint64_t)off;
    dcache_flush_lazy(h->cpu + off, n < room ? n : room);
}
