/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- options for the game's memory pools ---------------------------------------- */

/* gpu_map_headroom_mib: what a map of lazy memory for the GPU leaves free for
   the game's own heap. Kept small. A map that is refused costs a wrong
   picture (the stand-in block), or a GPU timeout when it was a buffer of
   every frame; the game's heap grows slowly once it has loaded, and the
   reclaim gives zero pages back all the time. */
static uint32_t g_map_headroom_mib = 128;
/* A map that finds no room waits. MAP_WAIT_FULL_NS long (20 waits) it goes on
   keeping all of that free; then it keeps only GPU_MAP_WAIT_KEEP, and takes
   its memory piece by piece. After MAP_WAIT_MOST_NS, the patience a game
   thread has as well, it gives up (map_wait). */
#define GPU_MAP_WAIT_KEEP MIB(4)
#define MAP_WAIT_FULL_NS (20 * O2N_COMMIT_OOM_WAIT_NS)
#define MAP_WAIT_MOST_NS (O2N_COMMIT_OOM_TRIES * O2N_COMMIT_OOM_WAIT_NS)

/* True the first time it is asked about *seen. */
static bool first_time(bool *seen)
{
    const bool first = !*seen;
    *seen = true;
    return first;
}

/* The process's memory. */
typedef struct {
    uint64_t used, total;
} ProcMem;

/* One number the kernel has for this process. False: it does not tell. */
static bool process_ask(uint32_t what, uint64_t *n)
{
    u64 v = 0;
    const bool told = R_SUCCEEDED(svcGetInfo(&v, what, CUR_PROCESS_HANDLE, 0));
    *n = v;
    return told;
}

static bool process_memory(ProcMem *m)
{
    const bool used = process_ask(InfoType_UsedMemorySize, &m->used);
    return process_ask(InfoType_TotalMemorySize, &m->total) && used;
}

/* What the kernel says of the page at an address. */
typedef struct {
    MemoryInfo is;
    Result rc;
} PageInfo;

static PageInfo page_ask(uint64_t at)
{
    PageInfo p = {0};
    u32 flags;
    p.rc = svcQueryMemory(&p.is, &flags, at);
    return p;
}

/* game.ini gpu_map_headroom */
BOOT_OPTION(o2n_nvn_set_map_headroom, uint32_t, g_map_headroom_mib)

static inline uint64_t map_headroom(void)
{
    return MIB(g_map_headroom_mib);
}

void o2n_nvn_set_shader_prefetch(uint32_t mib)
{
    if (!mib) {
        return;
    }
    g_pf_ents = PF_ENTS_MAX;
    g_pf_bytes = mib << 20;
}

/* gpu_uncached_pools (o2n/config.h). True: pools that the game made
   GPU-uncached are mapped through the GPU's L2 cache like all others. That
   holds writes back until the next submit, so a fence has to write it back
   (op_fence). False: they are mapped past it. */
static bool g_pools_through_l2;
_Static_assert(!O2N_CACHED_POOLS_UNCACHED && O2N_CACHED_POOLS_CACHED, "the mode is a yes or no");
BOOT_OPTION(o2n_nvn_set_uncached_pools, uint32_t, g_pools_through_l2)

bool o2n_nvn_pool_gpu_uncached(uint32_t flags)
{
    return !g_pools_through_l2 && (flags & NVN_POOL_GPU_UNCACHED);
}

/* Whether the runtime makes its own mappings for images, so that deko3d need
   not: they worked in the self-test, or the test switch is on. */
static bool own_images(void)
{
    return __atomic_load_n(&g_nvn_tested.ximg, __ATOMIC_ACQUIRE) == 1 ||
           __atomic_load_n(&g_nvn_tested.force_noimage, __ATOMIC_ACQUIRE);
}

/* Fills mk for a deko3d block over the size bytes at offset off of pool h.
   The runtime's own image mappings are preferred (own_images: no
   compressible mapping, and a generic one only for a first texture); without
   them deko3d is to make its own (DkMemBlockFlags_Image). */
static void pool_block_maker(DkMemBlockMaker *mk, const NvnPoolHost *h, uint64_t off, uint64_t size)
{
    dkMemBlockMakerDefaults(mk, g_nvn.dev, (uint32_t)size);
    mk->storage = h->cpu + off;
    const bool cpu_cached = o2n_nvn_pool_cpu_cached(h->flags);
    const bool cpu_uncached = !cpu_cached && !(h->flags & NVN_POOL_CPU_NO_ACCESS);
    const bool gpu_uncached = o2n_nvn_pool_gpu_uncached(h->flags);
    mk->flags = (cpu_cached ? DkMemBlockFlags_CpuCached : 0) |
                (cpu_uncached ? DkMemBlockFlags_CpuUncached : 0) |
                (gpu_uncached ? DkMemBlockFlags_GpuUncached : DkMemBlockFlags_GpuCached) |
                (own_images() ? 0 : DkMemBlockFlags_Image);
}

/* After a block was made over the game's memory [at, at + size): for a
   CPU-uncached one libnx's nvMapCreate has to make the pages uncached, and
   says nothing when that fails. The game's writes would then stay in the
   CPU's cache where the GPU does not see them. Looks at the first and the
   last page; the very first page is logged if it is good, and 8 bad ones. */
static void pool_attr_check(uint32_t slot, uint64_t at, uint64_t size, uint32_t flags)
{
    static uint32_t looked, bad;
    if (!size || (flags & DkMemBlockFlags_CpuAccessMask) != DkMemBlockFlags_CpuUncached) {
        return;
    }
    const uint64_t ends[] = {at, at + size - 0x1000};
    for (uint32_t i = 0; i < 2; i++) {
        const PageInfo page = page_ask(ends[i]);
        const bool first = !looked++;
        if (R_SUCCEEDED(page.rc) && (page.is.attr & MemAttr_IsUncached)) {
            if (first) {
                O2N_INFO("NVN: memory pool %u: the CPU reaches its memory block uncached (state "
                         "0x%x, attributes 0x%x)",
                         slot, page.is.type, page.is.attr);
            }
            continue;
        }
        o2n_nvn_cached_pool_left(); /* the game's flushes are done from now on */
        if (bad++ < 8) {
            O2N_ERR("NVN: memory pool %u: 0x%lx is still CPU-cached (query 0x%x, state 0x%x, "
                    "permission %u, attributes 0x%x) and the GPU may miss what the game writes "
                    "there; its flushes of such pools run from now on",
                    slot, LU(ends[i]), page.rc, page.is.type, page.is.perm, page.is.attr);
        }
    }
}

/* --- chunks of pool memory that go back to the system --------------------------
 *
 * A game reserves big pools for render targets and for virtual pools, and
 * parts of them are never used. If the CPU has no access to a pool and the
 * game mapped its memory itself (alias region, below the lazy heap), each
 * chunk of O2N_GB_CHUNK that holds only zeros at the pool's creation is
 * returned to the system. It comes back when it is needed: in gpu_commit,
 * ahead of a GPU block over it, or when the pool ends. Service thread. */
#define GIVING_POOL_MIN MIB(4) /* the scan of a smaller pool is not worth it */
#define GB_CHUNKS_MAX (1u << 20) /* 64 GiB: no 39-bit address space has more alias region */

/* The state (the exception entry reads it too: commit_asm.s), with a bit
   for each chunk of the region in each map. */
O2nGiveback g_o2n_gb;
O2nGbKeep g_o2n_gb_keep;
typedef uint64_t GbMap[GB_CHUNKS_MAX / 64];
static GbMap g_gb_bits, g_gb_drop_bits;                      /* g_o2n_gb: bits, dropped */
static GbMap g_gb_keep_bits, g_gb_reused_bits, g_gb_lost_bits; /* g_o2n_gb_keep's */

/* They are set up at the first need, and only one try is made in a run. The
   service thread writes this, GB_UP after all else is in place. */
enum { GB_NOT_TRIED, GB_FAILED, GB_UP };
static uint8_t g_gb_state;

/* While the game runs: reads that survive a fault, as nothing holds the range. */
static const O2nReclaimOps k_running = {
    .unmap = o2n_commit_svc_unmap, .map = o2n_commit_svc_map, .all_zero = o2n_safe_all_zero};

/* A chunk's start at or below, and at or above, an address. */
static inline uint64_t gb_floor(uint64_t a)
{
    return a & ~(O2N_GB_CHUNK - 1);
}

static inline uint64_t gb_ceil(uint64_t a)
{
    return gb_floor(a + O2N_GB_CHUNK - 1);
}

static inline bool gb_up(void)
{
    return __atomic_load_n(&g_gb_state, __ATOMIC_ACQUIRE) == GB_UP;
}

/* Sets the two trackers up over the alias region. Returns the state after. */
static uint8_t gb_set_up(void)
{
    uint64_t base, size;
    if (!process_ask(InfoType_AliasRegionAddress, &base) ||
        !process_ask(InfoType_AliasRegionSize, &size)) {
        return GB_FAILED;
    }
    /* It ends at the lazy heap. The side range below that is the runtime's
       and never a pool's, except for the boot self-test's. */
    const uint64_t end = g_o2n_gate.lazy ? g_o2n_gate.lazy_b : base + size;
    const uint64_t most = base + GB_CHUNKS_MAX * O2N_GB_CHUNK, top = end < most ? end : most;
    if (top <= base || !o2n_gb_init(&g_o2n_gb, base, top - base, g_gb_bits, &k_running,
                                   &g_o2n_reclaim_ops)) {
        O2N_ERR("NVN: no reservation over the alias region (0x%lx, 0x%lx bytes): memory of "
                "GPU-only pools stays with them",
                LU(base), LU(size));
        return GB_FAILED;
    }
    g_o2n_gb.dropped = g_gb_drop_bits; /* after the init, which clears it */
    O2nGbKeep *const keep = &g_o2n_gb_keep;
    keep->of = &g_o2n_gb;
    keep->hash = o2n_gb_hash;
    keep->bits = g_gb_keep_bits;
    keep->lost = g_gb_lost_bits;
    keep->reused = g_gb_reused_bits;
    return GB_UP;
}

bool o2n_nvn_gb_ready(void)
{
    if (g_gb_state == GB_NOT_TRIED) {
        __atomic_store_n(&g_gb_state, gb_set_up(), __ATOMIC_RELEASE);
    }
    return g_gb_state == GB_UP;
}

/* nvnMemoryPoolInitialize (NC_POOL_BLOCK with a[1] = 2): the zero chunks of
   new pool h go, if it is one that gives memory back, before any GPU block
   needs them mapped. */
static void gb_give_pool(uint32_t slot, NvnPoolHost *h)
{
    static uint32_t told;
    const uint32_t f = h->flags;
    const bool gpu_only = (f & NVN_POOL_CPU_NO_ACCESS) &&
                          !(f & (NVN_POOL_VIRTUAL | NVN_POOL_SHADER_CODE)) &&
                          (f & (NVN_POOL_COMPRESSIBLE | NVN_POOL_PHYSICAL));
    const bool untouched = h->used && !h->state && !h->part.list;
    const uint64_t at = (uint64_t)(uintptr_t)h->cpu;
    if (!gpu_only || !untouched || !at || h->size < GIVING_POOL_MIN ||
        g_nvn_tested.giveback == 2 /* it did not work in the self-test */ ||
        o2n_commit_inside(&g_o2n_commit, at) || !o2n_nvn_gb_ready()) {
        return;
    }
    const uint64_t start = armGetSystemTick();
    const uint64_t got = o2n_gb_give(&g_o2n_gb, at, h->size);
    __atomic_store_n(&h->back.at_start, got, __ATOMIC_RELEASE);
    if (!got || told >= 16) {
        return;
    }
    told++;
    O2N_INFO("NVN: memory pool %u (flags 0x%x) gives back %lu of its %lu MiB, which were never "
             "written, until the GPU uses them (took %lu ms); all such pools: %lu MiB",
             slot, h->flags, LU(got >> 20), LU(h->size >> 20),
             LU(armTicksToNs(armGetSystemTick() - start) / 1000000), LU(g_o2n_gb.out >> 20));
}

/* How many bytes are away in the chunks that [addr, addr + size) touches. */
static uint64_t chunks_out(uint64_t addr, uint64_t size)
{
    if (size && g_gb_state == GB_UP) {
        const uint64_t first = gb_floor(addr);
        return o2n_gb_out(&g_o2n_gb, first, gb_ceil(addr + size) - first);
    }
    return 0;
}

/* One wait of 5 ms for free memory. With memory_wait_wake it ends when some
   comes back, and then it was no try (false). */
static bool chunks_wait(void)
{
    const bool wakes = g_o2n_oom_wake;
    if (!wakes) {
        svcSleepThread(O2N_COMMIT_OOM_WAIT_NS);
    }
    return !wakes || o2n_commit_oom_wait();
}

/* Maps what is away in [addr, addr + size), in `tries` tries at most while
   the process has no room: between them a reclaim pass, for 32 MiB more than
   is missing so that the next maps do not fail at once, and a wait. Returns
   the last result. */
static uint32_t chunks_refill(uint64_t addr, uint64_t size, uint32_t tries)
{
    uint32_t rc;
    while ((rc = o2n_gb_back(&g_o2n_gb, addr, size)) != 0 && tries > 1 &&
           o2n_commit_rc_waits(rc)) {
        o2n_reclaim_now(chunks_out(addr, size) + MIB(32), true);
        tries -= chunks_wait();
    }
    return rc;
}

/* Whether own-memory reclaims run (o2n/giveback.h own). Then any use of a chunk
   given back maps it again: the exception entry for the CPU's, the SVC gate
   and gate.c walk_pointers for pointers in system calls and IPC requests. */
static bool own_reclaims(void)
{
    return gb_up() && __atomic_load_n(&g_o2n_gb.own, __ATOMIC_ACQUIRE);
}

/* How memory can go back while it holds data; a touch brings it back as
   zeros. Lazy memory by its own chunks (o2n_commit_drop), the game's own with
   own-memory reclaims (o2n_gb_drop). */
typedef enum { DROP_NEVER, DROP_LAZY, DROP_OWN } DropWay;

/* Any thread: atomics only. */
static DropWay drop_way(uint64_t addr)
{
    if (o2n_commit_inside(&g_o2n_commit, addr)) {
        return DROP_LAZY;
    }
    return own_reclaims() && addr - g_o2n_gb.base < g_o2n_gb.size ? DROP_OWN : DROP_NEVER;
}

/* For shader code that has its key (nvnProgramSetShaders then keeps the key
   by CPU address) and levels a texture leaves out (nvn.c tex_cut). */
bool o2n_nvn_may_drop(uint64_t addr)
{
    return drop_way(addr) != DROP_NEVER;
}

/* Lazy memory and the game's own have their chunks in two trackers: the size
   of one, whether the one at c is away, and to give those at [c, c + size)
   back with their data (the bytes that went). */
static inline uint64_t chunk_size(bool lazy)
{
    return lazy ? 1ull << g_o2n_commit.shift : O2N_GB_CHUNK;
}

static bool chunk_away(uint64_t c, bool lazy)
{
    return lazy ? !o2n_commit_mapped(&g_o2n_commit, c) : o2n_gb_is_out(&g_o2n_gb, c);
}

static uint64_t chunks_drop(uint64_t c, uint64_t size, bool lazy)
{
    if (!lazy) {
        return o2n_gb_drop(&g_o2n_gb, c, size); /* a run in one call */
    }
    const uint64_t chunk = chunk_size(true), end = c + size;
    uint64_t gone = 0;
    for (; c < end; c += chunk) {
        if (!chunk_away(c, true) && !o2n_commit_drop(&g_o2n_commit, c)) {
            gone += chunk;
        }
    }
    return gone;
}

/* --- what finalized pools leave --------------------------------------------------- */

/* Bytes, and how often there were any. Relaxed atomics, like all counters for
   the status lines. */
typedef struct {
    uint64_t bytes;
    uint32_t n;
} Tally;

/* How often it was before. */
static uint32_t tally(Tally *t, uint64_t bytes)
{
    __atomic_add_fetch(&t->bytes, bytes, __ATOMIC_RELAXED);
    return __atomic_fetch_add(&t->n, 1, __ATOMIC_RELAXED);
}

/* The memory of pools that ended. `list` guards g_o2n_gb_keep, which has the
   data they left (fin_keep); the rest is for gb_status_log. */
static struct {
    O2nSpin list;
    Tally noted;         /* data put down, by pools */
    uint64_t noted_ns;   /* the time its hashes took */
    uint64_t reclaimed;  /* of it, by reclaims */
    Tally found;         /* later pools over data that is still there, */
    Tally lost;          /* over data a reclaim took, */
    Tally lost_textures; /* textures over that, */
    Tally dropped;       /* and pools over chunks that went with their data otherwise */
    uint64_t left_away;  /* given back by live pools, and not mapped at their end */
    uint64_t code;       /* shader code given back */
} g_ended = {.list = O2N_SPIN_INIT};

/* For a reclaim (reclaim.c): the lock of the notes, and whether the chunk at an
   address is given back. given: bytes of the noted data that went back to the
   system while it had the lock. */
void o2n_nvn_kept_unlock(uint64_t given)
{
    __atomic_add_fetch(&g_ended.reclaimed, given, __ATOMIC_RELAXED);
    o2n_spin_unlock(&g_ended.list);
}

bool o2n_nvn_kept_trylock(void)
{
    return o2n_spin_trylock(&g_ended.list);
}

bool o2n_nvn_gb_out(uint64_t at)
{
    return gb_up() && o2n_gb_is_out(&g_o2n_gb, at);
}

/* Whether the words of [lo, hi) are all 0; lo is rounded down to a word. */
static bool words_zero(uint64_t lo, uint64_t hi)
{
    const volatile uint64_t *w = (const volatile uint64_t *)(uintptr_t)(lo & ~7ull);
    for (const volatile uint64_t *end = (const volatile uint64_t *)(uintptr_t)(hi & ~7ull);
         w < end; w++) {
        if (*w) {
            return false;
        }
    }
    return true;
}

/* Whether a reclaim took the data of the chunk at c, and [lo, hi) in it reads
   zero now: still away, or mapped again and not written since. */
static bool chunk_lost(uint64_t c, uint64_t lo, uint64_t hi)
{
    return o2n_gb_is_lost(&g_o2n_gb_keep, c) &&
           (chunk_away(c, false) || words_zero(lo, hi));
}

/* A texture was made with its data at [p, p + size) in a pool the CPU cannot
   access (nvnTextureInitialize; game threads, so atomics and reads of memory
   only). How many bytes of it are what a finalized pool had left there and a
   reclaim took (chunk_lost). The game may yet write them. A chunk that goes
   just before it is read here comes back as zeros through the exception
   entry. */
uint64_t o2n_nvn_lost_zero(const uint8_t *p, uint64_t size)
{
    if (!p || !size || !gb_up() || !RLX(g_ended.reclaimed)) {
        return 0;
    }
    const uint64_t end = (uint64_t)(uintptr_t)p + size;
    uint64_t zero = 0;
    for (uint64_t at = end - size, next; at < end; at = next) {
        const uint64_t chunk = gb_floor(at);
        next = chunk + O2N_GB_CHUNK < end ? chunk + O2N_GB_CHUNK : end;
        zero += chunk_lost(chunk, at, next) ? next - at : 0;
    }
    if (zero) {
        tally(&g_ended.lost_textures, zero);
    }
    return zero;
}

/* nvnMemoryPoolFinalize: the game's allocator has the memory back, and may
   give it to the CPU or a service. With own-memory reclaims what the pool
   gave back stays so: it was zero and is zero again when touched, and to
   map it now would take memory just when the game loads its next scene.
   Without them it must be mapped, since nobody would follow a pointer to it
   in an IPC request. What does not fit stays given back: the next GPU block
   or CPU access that needs it maps it (the exception entry), or the game
   maps or unmaps over it itself (o2n_nvn_gb_forget). */
static void gb_pool_end(uint32_t slot, NvnPoolHost *h)
{
    static uint32_t told;
    if (!__atomic_load_n(&h->back.at_start, __ATOMIC_ACQUIRE)) {
        return;
    }
    const uint64_t at = (uint64_t)(uintptr_t)h->cpu;
    if (own_reclaims()) {
        __atomic_add_fetch(&g_ended.left_away, chunks_out(at, h->size), __ATOMIC_RELAXED);
    } else {
        const uint32_t rc = chunks_refill(at, h->size, 2);
        if (rc && told < 8) {
            told++;
            O2N_INFO("NVN: the finalized memory pool %u gave %lu MiB back that do not fit now "
                     "(0x%x): they stay so until something uses them",
                     slot, LU(chunks_out(at, h->size) >> 20), rc);
        }
    }
    __atomic_store_n(&h->back.at_start, 0, __ATOMIC_RELEASE);
}

/* fin_keep: what happens to the data of a finalized pool that only the GPU
   used (textures, render targets). The game may reuse the memory for other
   things, and then the data is worthless, but it can also build the same pool
   once more and expect its old contents. Giving the memory back at once would
   break the second case, and never giving it back costs memory that many
   games do not touch again. The middle way: whole chunks are remembered with
   a hash of their data (o2n/giveback.h O2nGbKeep), and a reclaim in need of
   memory (src/runtime/reclaim.c) takes the ones that are still unused and
   unchanged.

   Not for chunks that lie partly in another live pool, lazy memory, command
   memory, physical pools (their pages show in virtual ones), or aliases,
   which are part of a physical pool that is still there. */
#define FIN_DROP_SHARED 16 /* most live pools that may have a part of a chunk */
#define FIN_DROP_MIN MIB(1) /* smaller pools are not worth the hashes */

/* Whether fin_keep takes such a pool: one for the GPU only. */
bool o2n_nvn_fin_drop_wanted(const NvnPoolHost *h)
{
    const uint32_t kinds = NVN_POOL_CPU_NO_ACCESS | NVN_POOL_VIRTUAL | NVN_POOL_PHYSICAL |
                           NVN_POOL_SHADER_CODE;
    return (h->flags & kinds) == NVN_POOL_CPU_NO_ACCESS && h->cpu && h->size >= FIN_DROP_MIN &&
           drop_way((uint64_t)(uintptr_t)h->cpu) == DROP_OWN;
}

/* The end of the kernel's memory region at `at`, `limit` at most; 0 when the
   kernel has none to tell. *plain: it is memory from MapPhysicalMemory (type
   5), read-write and without attributes. */
static uint64_t region_end(uint64_t at, uint64_t limit, bool *plain)
{
    const PageInfo page = page_ask(at);
    const MemoryInfo *const is = &page.is;
    const uint64_t end = R_SUCCEEDED(page.rc) ? is->addr + is->size : 0;
    *plain = is->type == 5 && is->perm == Perm_Rw && !is->attr;
    return end <= at ? 0 : end < limit ? end : limit;
}

/* Notes a run as far as the hash can read it: plain memory. Under
   g_ended.list. Returns the bytes noted. */
static uint64_t keep_run(O2nSpan run)
{
    uint64_t noted = 0;
    bool plain;
    for (uint64_t end; run.lo < run.hi && (end = region_end(run.lo, run.hi, &plain)) != 0;
         run.lo = end) {
        if (plain) {
            noted += o2n_gb_keep(&g_o2n_gb_keep, run.lo, end - run.lo);
        }
    }
    return noted;
}

/* A run of whole give-back chunks is an O2nSpan without tag here. The chunks
   in `in` that live pools other than h touch, a run for each pool, in no
   order. Returns how many; more than FIN_DROP_SHARED: they were not all put
   down. */
static uint32_t chunks_shared(const NvnPoolHost *h, O2nSpan in, O2nSpan run[FIN_DROP_SHARED])
{
    uint32_t n = 0;
    const NvnPoolHost *const end = g_nvn.pools + nvn_pools_top();
    for (const NvnPoolHost *o = g_nvn.pools; o < end && n <= FIN_DROP_SHARED; o++) {
        const uint64_t a = (uint64_t)(uintptr_t)o->cpu, z = a + o->size;
        const bool live = o != h && o->used && a && o->size;
        if (!live || a >= in.hi || z <= in.lo) {
            continue;
        }
        if (n < FIN_DROP_SHARED) {
            run[n] = (O2nSpan){.lo = gb_floor(a), .hi = gb_ceil(z)};
        }
        n++;
    }
    return n;
}

/* The first part of `in` from at on that is in none of the runs. Empty (lo is
   in.hi): there is no more. */
static O2nSpan chunks_free(O2nSpan in, uint64_t at, const O2nSpan *run, uint32_t n)
{
    O2nSpan part = {.lo = at, .hi = in.hi};
    for (uint32_t i = 0; i < n;) {
        if (run[i].lo <= part.lo && run[i].hi > part.lo) {
            part.lo = run[i].hi;
            i = 0; /* one looked at before may go on from here */
        } else {
            i++;
        }
    }
    part.lo = part.lo < in.hi ? part.lo : in.hi;
    for (uint32_t i = 0; i < n; i++) {
        if (run[i].lo >= part.lo && run[i].lo < part.hi) {
            part.hi = run[i].lo;
        }
    }
    return part;
}

/* For a pool that has no GPU blocks any more and whose textures have been
   turned back to the Switch 2's order (o2n_nvn_nocpu_pool_gone). Service
   thread. */
static void fin_keep(const NvnPoolHost *h)
{
    if (h->virt.alias || h->cmdmem || !o2n_nvn_fin_drop_wanted(h)) {
        return;
    }
    const uint64_t a = (uint64_t)(uintptr_t)h->cpu;
    const O2nSpan pool = {.lo = gb_ceil(a), .hi = gb_floor(a + h->size)};
    O2nSpan shared[FIN_DROP_SHARED];
    const uint32_t n = pool.lo < pool.hi ? chunks_shared(h, pool, shared) : 0;
    if (pool.lo >= pool.hi || n > FIN_DROP_SHARED) {
        return;
    }
    const uint64_t start = armGetSystemTick();
    uint64_t noted = 0;
    o2n_spin_lock(&g_ended.list);
    for (O2nSpan p = chunks_free(pool, pool.lo, shared, n); p.lo < pool.hi;
         p = chunks_free(pool, p.hi, shared, n)) {
        noted += keep_run(p);
    }
    o2n_spin_unlock(&g_ended.list);
    __atomic_add_fetch(&g_ended.noted_ns, armTicksToNs(armGetSystemTick() - start),
                       __ATOMIC_RELAXED);
    if (noted) {
        tally(&g_ended.noted, noted);
    }
}

/* nvnMemoryPoolInitialize (game threads: atomics only): what the memory of a
   new pool held before.
    - Data a finalized pool left, still there (fin_keep): a game that makes
      pools again and counts on it. The first ones are logged; the chunks
      count as reused, and reclaims take them last.
    - Such data that a reclaim gave back, not mapped again yet: it reads
      zero, and the game may draw it as if it were there. An error, up to
      256 of them.
    - Chunks given back with their data for another reason (o2n_gb_drop:
      shader code already keyed, levels texture_size cut) and not written
      since: zero as well, which is fine if the game fills the new pool. The
      first ones are logged. */
void o2n_nvn_drop_check(uint32_t slot, uint32_t flags, const void *mem, uint64_t size)
{
    if (!mem || !gb_up()) {
        return;
    }
    const uint64_t a = (uint64_t)(uintptr_t)mem;
    uint64_t lost = 0;
    const uint64_t kept = o2n_gb_keep_made_over(&g_o2n_gb_keep, a, size, &lost);
    if (lost && tally(&g_ended.lost, lost) < 256) {
        O2N_ERR("NVN: memory pool %u (0x%lx bytes, flags 0x%x) reads zero in %lu KiB: a finalized "
                "pool left data there, and a reclaim gave them back",
                slot, LU(size), flags, LU(lost >> 10));
    }
    if (kept && tally(&g_ended.found, kept) < 16) {
        O2N_INFO("NVN: %lu KiB of memory pool %u still have the data that a finalized pool left",
                 LU(kept >> 10), slot);
    }
    const uint64_t dropped = __atomic_load_n(&g_o2n_gb.drop_bytes, __ATOMIC_RELAXED)
                                 ? o2n_gb_drop_check(&g_o2n_gb, a, size)
                                 : 0;
    if (dropped && tally(&g_ended.dropped, dropped) < 16) {
        O2N_INFO("NVN: memory pool %u starts over old data of which %lu KiB were given back, from "
                 "texture levels left out or from shader code; the game has not written there "
                 "since, so it finds zeros",
                 slot, (unsigned long)(dropped >> 10));
    }
}

/* True if a part of the shader code in [addr, addr + size) went back to the
   system (shader_seen) and has not been filled anew: it reads as zeros, so a
   hash of it means nothing. Called on game threads; uses atomics only. */
bool o2n_nvn_code_gone(uint64_t addr, uint64_t size)
{
    const bool lazy = o2n_commit_inside(&g_o2n_commit, addr);
    const bool watched = lazy || gb_up();
    const uint64_t chunk = chunk_size(lazy), end = size && watched ? addr + size : 0;
    uint64_t c = addr & ~(chunk - 1);
    while (c < end && !chunk_away(c, lazy)) {
        c += chunk;
    }
    return c < end;
}

/* The game mapped or unmapped [addr, addr + size) itself (gate.c, game
   threads: atomics only): chunks wholly inside are not ours any more. */
void o2n_nvn_gb_forget(uint64_t addr, uint64_t size)
{
    if (gb_up()) {
        o2n_gb_forget(&g_o2n_gb, addr, size);
        o2n_gb_keep_forget(&g_o2n_gb_keep, addr, size);
    }
}

/* The lines about finalized pools in gb_status_log. */
static void gb_status_finalized(void)
{
    const uint64_t noted = RLX(g_ended.noted.bytes), left = RLX(g_ended.left_away),
                   code = RLX(g_ended.code);
    if (!(noted | left | code)) {
        return;
    }
    uint32_t used, full;
    used = full = 0;
    o2n_nvn_shader_cache_stats(&used, &full);
    o2n_spin_lock(&g_ended.list);
    const uint64_t now = g_o2n_gb_keep.bytes, pushed = g_o2n_gb_keep.pushed;
    const uint32_t runs = g_o2n_gb_keep.n;
    o2n_spin_unlock(&g_ended.list);
    O2N_INFO_LONG("memory: finalized pools: %lu MiB of their data kept now, in %u runs (noted so "
                  "far %lu MiB from %u pools, hashed in %lu ms; given back by reclaims %lu MiB; "
                  "off the full list %lu MiB). Later pools were made over %lu MiB of it (%u "
                  "pools). Given back while the pools lived, and left so: %lu MiB. Game shader "
                  "code given back: %lu MiB (key table %u used, %u not kept). Cut levels or "
                  "shader code given back with their data, then under later pools: %lu KiB (%u "
                  "pools)",
                  LU(now >> 20), runs, LU(noted >> 20), RLX(g_ended.noted.n),
                  LU(RLX(g_ended.noted_ns) / 1000000), LU(RLX(g_ended.reclaimed) >> 20),
                  LU(pushed >> 20), LU(RLX(g_ended.found.bytes) >> 20), RLX(g_ended.found.n),
                  LU(left >> 20), LU(code >> 20), used, full,
                  LU(RLX(g_ended.dropped.bytes) >> 10), RLX(g_ended.dropped.n));
    const uint32_t pools = RLX(g_ended.lost.n), textures = RLX(g_ended.lost_textures.n);
    if (pools || textures) {
        O2N_INFO("memory: where data reclaims emptied finalized pools, %u new pools were made "
                 "(which find zeros in %lu KiB) and %u textures (which find zeros in %lu KiB)",
                 pools, LU(RLX(g_ended.lost.bytes) >> 10), textures,
                 LU(RLX(g_ended.lost_textures.bytes) >> 10));
    }
}

/* The status lines about memory given back, when something moved since the
   last ones. */
static void gb_status_log(void)
{
    static uint64_t moved_told;
    const uint64_t given = RLX(g_o2n_gb.given), taken = RLX(g_o2n_gb.taken);
    /* Both only grow. */
    if (!gb_up() || given + taken == moved_told) {
        return;
    }
    moved_told = given + taken;
    char touched[96] = "", by_reclaims[96] = "";
    const uint64_t faults = RLX(g_o2n_gb.faults), own = RLX(g_o2n_gb.reclaimed);
    if (faults) {
        snprintf(touched, sizeof(touched), "; %lu chunks came back as the CPU used them",
                 LU(faults));
    }
    if (RLX(g_o2n_gb.own)) {
        snprintf(by_reclaims, sizeof(by_reclaims), "; own-memory reclaims did %lu MiB of it",
                 LU(own >> 20));
    }
    O2N_INFO("memory: the system holds %lu MiB taken from the game's %s, %lu MiB at the most; "
             "since the start %lu MiB went there and %lu MiB came back%s%s",
             LU(RLX(g_o2n_gb.out) >> 20),
             own ? "GPU-only pools and own memory" : "GPU-only pools",
             LU(RLX(g_o2n_gb.peak) >> 20), LU(given >> 20), LU(taken >> 20), touched,
             by_reclaims);
    gb_status_finalized();
}
