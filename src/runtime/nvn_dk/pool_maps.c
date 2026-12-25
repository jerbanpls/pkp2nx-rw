/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- maps of the game's memory for the GPU ------------------------------------------ */

/* Tells RAM compression the range that is about to be mapped, which no pool
   shows yet (memory_status.c, o2n_nvn_gpu_held). */
static void gpu_pend_set(uint64_t addr, uint64_t size);
static bool g_gpu_pools_on;       /* zram_pools: o2n_nvn_gpu_spans */
static uint32_t g_gpu_map_waited; /* maps that had to wait for memory */
/* gpu_map_quick (o2n/gpumap.h): the maps it made at once, and those the
   kernel then refused, so that they waited after all. */
static bool g_map_quick;
static uint32_t g_map_quick_n, g_map_quick_back;
/* Maps that take this long are logged, so many of each kind in a run. */
#define GPU_MAP_SLOW_MS 20u
#define GPU_MAP_SLOW_LINES 256u

/* Milliseconds since tick start; *slow: long enough for a line, and *told
   has room for one more. */
static uint64_t map_ms(uint64_t start, uint32_t *told, bool *slow)
{
    const uint64_t ms = armTicksToNs(armGetSystemTick() - start) / 1000000ull;
    *slow = ms >= GPU_MAP_SLOW_MS && *told < GPU_MAP_SLOW_LINES;
    *told += *slow;
    return ms;
}

/* What a map of a range of lazy memory finds now. */
typedef struct {
    uint64_t need; /* bytes in the range not mapped yet */
    ProcMem mem;
} MapRoom;

static MapRoom room_now(uint64_t addr, uint64_t size)
{
    MapRoom r = {.need = o2n_commit_unmapped(&g_o2n_commit, addr, size)};
    (void)process_memory(&r.mem);
    return r;
}

static uint64_t room_free(const MapRoom *r)
{
    return r->mem.total > r->mem.used ? r->mem.total - r->mem.used : 0;
}

/* Whether it can be mapped and `keep` bytes stay free. */
static bool room_holds(const MapRoom *r, uint64_t keep)
{
    return !r->need || r->mem.used + r->need + keep <= r->mem.total;
}

/* Maps chunks up to `end` from *at on, as many as `room` bytes take. False:
   none now, though the kernel may allow it after the next wait. */
static bool map_piece(uint64_t *at, uint64_t end, uint64_t room)
{
    const uint64_t whole = ~(chunk_size(true) - 1);
    if (*at >= end || !(room & whole)) {
        return false;
    }
    const uint64_t fits = (*at & whole) + (room & whole);
    const uint64_t to = fits < end ? fits : end;
    uint64_t failed = 0;
    if (o2n_commit_try_range(&g_o2n_commit, *at, to - *at, &failed)) {
        return false;
    }
    *at = to;
    return true;
}

/* A map did not find its room: the pool gets one line. */
static void map_no_room(NvnPoolHost *h, uint32_t slot, uint64_t addr, uint64_t size,
                        const MapRoom *r, uint64_t keep)
{
    if (!first_time(&h->warned)) {
        return;
    }
    O2N_ERR("NVN: memory pool %u: 0x%lx bytes at pool offset 0x%lx cannot be mapped for the "
            "GPU: %lu MiB more are needed, with %lu of %lu MiB used and %lu MiB kept for "
            "the game. What uses them is not drawn. (Once for each pool.)",
            slot, LU(size), LU(addr - (uint64_t)(uintptr_t)h->cpu), LU(r->need >> 20),
            LU(r->mem.used >> 20), LU(r->mem.total >> 20), LU(keep >> 20));
}

/* Makes room for [addr, addr + size), which found r: a reclaim pass at once
   (zero pages, then RAM compression; o2n/reclaim.h), then waits like a game
   thread's map, each of which has the supervisor start another pass
   (oom_want). False: there is still none. It does not give up early, because
   a refusal lasts: a whole pool's map is never tried again, and a buffer
   without memory keeps the stand-in's address, and draws wrong, as long as it
   lives.

   Later on the headroom is given up, and the range is mapped in pieces as
   passes free memory: otherwise the game's loading threads can take each page
   before there is room for all of it and the headroom at one time.

   The two limits are times, not numbers of waits: with memory_wait_wake a
   wait ends with each batch a pass gives back, well before its 5 ms. */
static bool map_wait(NvnPoolHost *h, uint32_t slot, uint64_t addr, uint64_t size, MapRoom r)
{
    const uint64_t need0 = r.need, free0 = room_free(&r);
    const uint64_t start = armGetSystemTick();
    uint64_t keep = g_map_headroom, at = addr;
    o2n_reclaim_now(r.mem.used + r.need + keep - r.mem.total + MIB(32), true);
    const uint64_t passed = armGetSystemTick();
    uint32_t pieces = 0, waits = 0;
    bool room;
    for (;;) {
        r = room_now(addr, size);
        const uint64_t ns = armTicksToNs(armGetSystemTick() - passed);
        if (ns >= MAP_WAIT_FULL_NS && ns < MAP_WAIT_MOST_NS && keep > GPU_MAP_WAIT_KEEP &&
            !room_holds(&r, keep)) {
            keep = GPU_MAP_WAIT_KEEP;
        }
        room = room_holds(&r, keep);
        if (room || ns >= MAP_WAIT_MOST_NS) {
            break;
        }
        const uint64_t left = room_free(&r), usable = left > keep ? left - keep : 0;
        if (ns >= MAP_WAIT_FULL_NS && map_piece(&at, addr + size, usable)) {
            pieces++;
            continue;
        }
        (void)o2n_commit_oom_wait(&g_o2n_commit); /* ended early or not: it is looked at again */
        waits++;
    }
    static uint32_t told;
    bool slow;
    const uint64_t ms = map_ms(start, &told, &slow);
    if (slow) {
        /* Read by scripts/runlines.py, to the last word. */
        O2N_INFO("NVN: memory pool %u: it took %lu ms to get %lu KiB of new memory for a GPU map, "
                 "with %lu KiB free: the service thread reclaimed for %lu ms and waited %u times; "
                 "meanwhile %u pieces were mapped; %s",
                 slot, LU(ms), LU(need0 >> 10), LU(free0 >> 10),
                 LU(armTicksToNs(passed - start) / 1000000ull), waits, pieces,
                 room ? "mapped" : "still no room");
    }
    if (!room) {
        map_no_room(h, slot, addr, size, &r, keep);
        return false;
    }
    if (!waits) {
        return true;
    }
    const uint32_t n = __atomic_add_fetch(&g_gpu_map_waited, 1, __ATOMIC_RELAXED);
    if (n <= 8 || !(n & (n - 1))) {
        O2N_INFO("NVN: memory pool %u: 0x%lx bytes had to wait %lu ms for memory before the GPU "
                 "map; %u such waits so far, here with %u pieces mapped meanwhile and %lu MiB "
                 "kept for the game at the end",
                 slot, LU(size), LU(armTicksToNs(armGetSystemTick() - start) / 1000000), n,
                 pieces, LU(keep >> 20));
    }
    return true;
}

/* gpu_commit for memory the game mapped itself, gb bytes of it given back:
   mapped however full the process is, with reclaim passes for about half a
   second. */
static uint32_t gpu_commit_back(uint32_t slot, uint64_t addr, uint64_t size, uint64_t gb)
{
    static uint32_t told;
    const uint64_t start = armGetSystemTick();
    const uint32_t rc = chunks_refill(addr, size, 100);
    bool slow;
    const uint64_t ms = map_ms(start, &told, &slow);
    if (slow) {
        O2N_INFO("NVN: memory pool %u: %lu KiB given back earlier were mapped for the GPU again in "
                 "%lu ms (0x%x)",
                 slot, LU(gb >> 10), LU(ms), rc);
    }
    if (rc) {
        O2N_ERR("NVN: memory pool %u: 0x%lx bytes given back earlier cannot be mapped again: 0x%x; "
                "draws that need them are skipped",
                slot, LU(size), rc);
    }
    return rc;
}

/* All of a range is mapped, but chunks on probation (zram_pools) are hidden
   from the game until it touches them. The block needs them shown, which
   mapping the range does (zin); that takes no memory. */
static uint32_t lazy_show(uint32_t slot, uint64_t addr, uint64_t size)
{
    const uint32_t rc = g_gpu_pools_on ? o2n_commit_range(&g_o2n_commit, addr, size) : 0;
    if (rc) {
        O2N_ERR("NVN: memory pool %u: 0x%lx bytes of lazy memory cannot be made visible again: "
                "0x%x",
                slot, LU(size), rc);
    }
    return rc;
}

/* Whether the kernel has no room for a quick map after all: another thread
   was faster. A try, since o2n_commit_range keeps its first failure for the
   crash report. */
static bool quick_refused(uint64_t addr, uint64_t size)
{
    uint64_t failed = 0;
    const uint32_t rc = o2n_commit_try_range(&g_o2n_commit, addr, size, &failed);
    if (!rc || !o2n_commit_rc_waits(rc)) {
        return false;
    }
    __atomic_add_fetch(&g_map_quick_back, 1, __ATOMIC_RELAXED);
    return true;
}

/* Maps what is left of a range that found `room`, since tick start. */
static uint32_t lazy_map(uint32_t slot, uint64_t addr, uint64_t size, const MapRoom *room,
                         uint64_t start, bool quick)
{
    const uint32_t rc = o2n_commit_range(&g_o2n_commit, addr, size); /* the rest, and zin */
    /* Compressed chunks and the kernel take time as well, which no line above
       has, and a quick map has no other line. */
    static uint32_t told;
    bool slow;
    const uint64_t ms = map_ms(start, &told, &slow);
    if (slow) {
        O2N_INFO("NVN: memory pool %u: it took %lu KiB of fresh memory, and mapping that for the "
                 "GPU lasted %lu ms (when it began %lu KiB were free%s; 0x%x)",
                 slot, LU(room->need >> 10), LU(ms), LU(room_free(room) >> 10),
                 quick ? ", made at once (gpu_map_quick)" : "", rc);
    }
    if (rc) {
        O2N_ERR("NVN: memory pool %u: 0x%lx bytes that lazy memory had left out could not be "
                "mapped: 0x%x", slot,
                LU(size), rc);
    }
    return rc;
}

/* gpu_commit for lazy memory. gpu_map_quick: a small block that leaves what
   the waits would leave in the end is mapped without them (o2n/gpumap.h); the
   second round is for one that the kernel refused. */
static uint32_t gpu_commit_lazy(NvnPoolHost *h, uint32_t slot, uint64_t addr, uint64_t size)
{
    for (bool may = g_map_quick;; may = false) {
        gpu_pend_set(addr, size); /* before a chunk's state is read (o2n_nvn_gpu_held) */
        const MapRoom room = room_now(addr, size);
        if (!room.need) {
            return lazy_show(slot, addr, size);
        }
        const bool fits = room_holds(&room, g_map_headroom);
        const bool quick = !fits && may &&
                           o2n_gpu_map_now(room.mem.used, room.mem.total, room.need,
                                           g_map_headroom, GPU_MAP_WAIT_KEEP);
        if (quick) {
            __atomic_add_fetch(&g_map_quick_n, 1, __ATOMIC_RELAXED);
        } else if (!fits && !map_wait(h, slot, addr, size, room)) {
            return k_fail;
        }
        const uint64_t start = armGetSystemTick();
        if (!quick || !quick_refused(addr, size)) {
            return lazy_map(slot, addr, size, &room, start, quick);
        }
    }
}

/* Gets the memory at [addr, addr + size) mapped for a GPU block over it: the
   GPU cannot fault pages in. 0, or an error result (logged) when there is no
   room. */
static uint32_t gpu_commit(NvnPoolHost *h, uint32_t slot, uint64_t addr, uint64_t size)
{
    if (o2n_commit_inside(&g_o2n_commit, addr)) {
        return gpu_commit_lazy(h, slot, addr, size);
    }
    const uint64_t gb = chunks_out(addr, size);
    return gb ? gpu_commit_back(slot, addr, size, gb) : 0;
}

/* The two for the virtual pools (nvn_vpool.c): how much of a range the GPU
   cannot use yet, and to change that. */
uint64_t o2n_nvn_uncommitted(uint64_t addr, uint64_t size)
{
    const bool lazy = o2n_commit_inside(&g_o2n_commit, addr);
    return lazy ? o2n_commit_unmapped(&g_o2n_commit, addr, size) : chunks_out(addr, size);
}

uint32_t o2n_nvn_commit(NvnPoolHost *pool, uint32_t slot, uint64_t addr, uint64_t size)
{
    return gpu_commit(pool, slot, addr, size);
}

/* gpu_map_quick */
BOOT_OPTION(o2n_nvn_set_map_quick, bool, g_map_quick)

static uint64_t g_nvn_blocks_made; /* partial blocks made so far, for the frame pacing report */

/* --- gpu_pool_premap (nvn_premap.h) ---------------------------------------------
 *
 * A pool gets its GPU block at its first use, in the middle of a draw's
 * replay. With this setting a small pool may get it when the game makes the
 * pool. The block then waits in a list, oldest first, until the first use
 * takes it over. Nobody knows its address before that, so one that waits too
 * long, or stands in the way when memory is short, just goes. All on the
 * service thread, but for o2n_nvn_premap_offer. */

static struct {
    struct {
        DkMemBlock mb;
        uint32_t slot, flags, frame; /* its pool, DkMemBlockFlags_*, made in */
    } wait[O2N_PREMAP_BLOCKS];
    uint32_t n;
    O2nPremapSpent spent;
    uint32_t shut; /* the frame in which game threads need not ask any more */
    uint64_t made, used, dropped;
} g_early = {.shut = UINT32_MAX};

BOOT_OPTION(o2n_nvn_set_premap, bool, g_premap_on)

/* frame_gen (o2n/lsfg.h): set at boot; cleared for the run when frame
   generation cannot work (no prepared shaders, an error). */
static bool g_frame_gen_on;
static uint64_t g_fg_pairs; /* game frames shown as a generated + real pair */

BOOT_OPTION(o2n_nvn_set_frame_gen, bool, g_frame_gen_on)

void o2n_nvn_premap_stats(uint64_t *made, uint64_t *used, uint64_t *dropped)
{
    *made = RLX(g_early.made);
    *used = RLX(g_early.used);
    *dropped = RLX(g_early.dropped);
}

/* The driver or a game thread is out of memory. Any thread. */
static bool memory_wanted(void)
{
    return RLX(g_o2n_commit.oom_want) || __atomic_load_n(&g_nv_oom, __ATOMIC_ACQUIRE);
}

/* On game threads: whether it is worth a service call to ask for a block. */
bool o2n_nvn_premap_offer(void)
{
    return g_premap_on && !memory_wanted() && RLX(g_early.shut) != RLX(g_o2n_gfx.frames);
}

/* Takes entry i off the list; its block is the caller's. */
static DkMemBlock early_out(uint32_t i)
{
    const DkMemBlock mb = g_early.wait[i].mb;
    __atomic_store_n(&g_nvn.pools[g_early.wait[i].slot - 1].premap, NULL, __ATOMIC_RELEASE);
    g_early.n--;
    memmove(&g_early.wait[i], &g_early.wait[i + 1], (g_early.n - i) * sizeof(g_early.wait[0]));
    return mb;
}

static void early_drop(uint32_t i)
{
    dkMemBlockDestroy(early_out(i));
    __atomic_add_fetch(&g_early.dropped, 1, __ATOMIC_RELAXED);
}

/* Drops the blocks that have waited for age frames or more. False: none. */
static bool early_trim(uint32_t frame, uint32_t age)
{
    const uint32_t n = g_early.n;
    while (g_early.n && frame - g_early.wait[0].frame >= age) {
        early_drop(0);
    }
    return g_early.n != n;
}

/* Pool slot is used, or not to be used as a whole: its block, if one waits,
   becomes the pool's (true) or goes. */
static bool early_settle(uint32_t slot, bool use)
{
    NvnPoolHost *const h = &g_nvn.pools[slot - 1];
    if (!h->premap) {
        return false;
    }
    uint32_t i = 0;
    while (g_early.wait[i].slot != slot) {
        i++;
    }
    /* Other blocks over the pool came first, or their memory is needed. */
    if (!use || h->state || h->part.list || h->virt.alias || h->back.cut_hi || memory_wanted()) {
        early_drop(i);
        return false;
    }
    const uint32_t flags = g_early.wait[i].flags;
    h->noimage = !(flags & DkMemBlockFlags_Image);
    pool_publish_block(slot, h, early_out(i), flags);
    __atomic_add_fetch(&g_early.used, 1, __ATOMIC_RELAXED);
    return true;
}

/* Whether the process is down to what the GPU maps leave the game. */
static bool memory_low(void)
{
    ProcMem m;
    return memory_wanted() || !process_memory(&m) || m.used + g_map_headroom >= m.total;
}

/* Makes the block of pool slot and puts it in the list, which has room. */
static void early_make(uint32_t slot, NvnPoolHost *h, uint32_t frame)
{
    DkMemBlockMaker mk;
    pool_block_maker(&mk, h, 0, h->size);
    g_space_pool = slot;
    g_premap_making = true;
    const DkMemBlock mb = memblock_create(&mk);
    g_premap_making = false;
    if (!mb) {
        return;
    }
    const uint32_t i = g_early.n++;
    g_early.wait[i].mb = mb;
    g_early.wait[i].slot = slot;
    g_early.wait[i].flags = mk.flags;
    g_early.wait[i].frame = frame;
    __atomic_store_n(&h->premap, mb, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_early.made, 1, __ATOMIC_RELAXED);
}

/* NC_POOL_BLOCK a[1] 3: the game has made pool slot. */
static void pool_premap(uint32_t slot)
{
    NvnPoolHost *const h = &g_nvn.pools[slot - 1];
    const uint64_t cpu = (uintptr_t)h->cpu, last = cpu + h->size - 1;
    const bool fresh = !h->premap && !h->state && !h->part.list && !h->virt.alias &&
                       !h->back.cut_hi && !h->back.dropped;
    if (!g_premap_on || !g_nvn.dev || !fresh || !o2n_premap_fits(h->flags, cpu, h->size)) {
        return;
    }
    const uint32_t frame = RLX(g_o2n_gfx.frames);
    const uint64_t begun = armGetSystemTick();
    bool left = o2n_premap_left(&g_early.spent, frame);
    if (memory_low()) {
        early_trim(frame, 0);
        return;
    }
    if (left && g_early.n < O2N_PREMAP_BLOCKS) {
        g_early.spent.tries++;
        /* Nothing may have to be mapped for it, nor go back to the system
           under it. These checks take time too. */
        if (!o2n_nvn_may_drop(cpu) && !o2n_nvn_may_drop(last) &&
            !o2n_nvn_uncommitted(cpu, h->size) && !memory_wanted() &&
            g_early.spent.ns + armTicksToNs(armGetSystemTick() - begun) < O2N_PREMAP_FRAME_NS) {
            early_make(slot, h, frame);
        }
        g_early.spent.ns += armTicksToNs(armGetSystemTick() - begun);
        left = o2n_premap_left(&g_early.spent, frame);
    } else {
        left = false;
    }
    if (!left) {
        __atomic_store_n(&g_early.shut, frame, __ATOMIC_RELAXED);
    }
}

/* --- GPU blocks over pools ----------------------------------------------------- */

/* A deko3d block over [off, off + size) of pool slot, for its tag in the
   address space list. *flags: what it was made with. Where deko3d cannot make
   its image mappings the block still serves buffers. */
static DkMemBlock pool_memblock(uint32_t slot, const NvnPoolHost *h, uint64_t off, uint64_t size,
                                uint32_t *flags)
{
    DkMemBlockMaker mk;
    pool_block_maker(&mk, h, off, size);
    g_space_pool = slot;
    DkMemBlock mb = memblock_create(&mk);
    if (!mb && (mk.flags & DkMemBlockFlags_Image)) {
        mk.flags &= ~DkMemBlockFlags_Image;
        g_space_pool = slot;
        mb = memblock_create(&mk);
    }
    *flags = mk.flags;
    return mb;
}

/* The partial block of h that holds [off, end), NULL if none does. */
static NvnRange *range_find(const NvnPoolHost *h, uint64_t off, uint64_t end)
{
    /* Its window names the largest block there: nearly always the one. */
    NvnRange *r = h->part.win[off >> NVN_RANGE_SHIFT];
    if (!r || off < r->lo || end > r->hi) {
        for (r = h->part.list; r && (off < r->lo || end > r->hi); r = r->next) {
        }
    }
    return r;
}

/* Puts the new block r in the pool's list and names it in its windows where
   it is the largest. A block it covers stays mapped, listed and in the
   index: addresses in it are in use. */
static void range_publish(uint32_t slot, NvnPoolHost *h, NvnRange *r)
{
    const uint64_t size = r->hi - r->lo;
    o2n_nvn_gpu_span_add(slot, r->gpu, size, r->lo); /* before a window names it */
    r->next = h->part.list;
    h->part.list = r;
    for (uint64_t at = r->lo; at < r->hi; at += 1ull << NVN_RANGE_SHIFT) {
        NvnRange **win = &h->part.win[at >> NVN_RANGE_SHIFT];
        const NvnRange *was = *win;
        if (!was) {
            const uint64_t left = h->size - at;
            h->part.win_bytes += left < (1ull << NVN_RANGE_SHIFT) ? left : 1ull << NVN_RANGE_SHIFT;
        }
        if (!was || was->hi - was->lo < size) {
            __atomic_store_n(win, r, __ATOMIC_RELEASE);
        }
    }
    h->part.n++;
    h->part.bytes += size;
    g_nvn.pool_bytes += size;
    g_nvn_blocks_made++;
}

/* The table of a pool's windows, made at the first partial block. */
static bool range_windows(NvnPoolHost *h)
{
    if (!h->part.win) {
        const uint64_t n = (h->size + (1ull << NVN_RANGE_SHIFT) - 1) >> NVN_RANGE_SHIFT;
        NvnRange **win = calloc(n, sizeof(*win));
        if (win) {
            h->part.nwin = (uint32_t)n;
            __atomic_store_n(&h->part.win, win, __ATOMIC_RELEASE);
        }
    }
    return h->part.win != NULL;
}

/* Whether deko3d's device is there, made if it is not: no block without it. */
static bool device_ready(void)
{
    return make_device(g_nvn.origin, g_nvn.depth) == 0;
}

/* deko3d's blocks have a size of 32 bits, in whole pages. */
#define BLOCK_SIZE_MAX 0xFFFFF000ull

/* Makes the block over [lo, hi) of pool slot and puts it into its list. */
static NvnRange *range_make(uint32_t slot, NvnPoolHost *h, uint64_t lo, uint64_t hi)
{
    const uint64_t start = armGetSystemTick(), at = (uint64_t)(uintptr_t)h->cpu + lo;
    if (gpu_commit(h, slot, at, hi - lo) != 0) {
        return NULL;
    }
    uint32_t flags;
    DkMemBlock mb = pool_memblock(slot, h, lo, hi - lo, &flags);
    if (!mb) {
        O2N_ERR("NVN: memory pool %u: no deko3d block could be made for its part 0x%lx..0x%lx",
                slot, LU(lo), LU(hi));
        return NULL;
    }
    pool_attr_check(slot, at, hi - lo, flags);
    NvnRange *r = calloc(1, sizeof(*r));
    if (!r) {
        dkMemBlockDestroy(mb);
        return NULL;
    }
    *r = (NvnRange){.lo = lo, .hi = hi, .mb = mb, .gpu = dkMemBlockGetGpuAddr(mb),
                    .image = flags & DkMemBlockFlags_Image};
    range_publish(slot, h, r);
    g_blk_ticks += armGetSystemTick() - start;
    const uint32_t made = h->part.n;
    if (made <= 4 || !(made & (made - 1))) {
        O2N_INFO("NVN: memory pool %u: GPU block %u is made, over pool offsets 0x%lx..0x%lx%s; mapped now: "
                 "%lu of %lu MiB of this pool, %lu MiB of lazy memory",
                 slot, made, LU(lo), LU(hi),
                 r->image || o2n_nvn_own_images() ? "" : " (without deko3d's image mappings)",
                 LU(h->part.win_bytes >> 20), LU(h->size >> 20),
                 LU(o2n_commit_bytes(&g_o2n_commit) >> 20));
    }
    return r;
}

/* The partial block of pool slot that holds [off, off + size), made in whole
   windows (NVN_RANGE_SHIFT) if there is none. NULL: not possible. Service
   thread. */
static NvnRange *range_get(uint32_t slot, uint64_t off, uint64_t size)
{
    NvnPoolHost *const h = &g_nvn.pools[slot - 1];
    size = size ? size : 1;
    const bool memory = h->used && h->cpu && !(h->flags & NVN_POOL_VIRTUAL) &&
                        !(((uintptr_t)h->cpu | h->size) & 0xFFF);
    const bool inside = off < h->size && size <= h->size - off;
    if (!memory || !inside || !range_windows(h)) {
        return NULL;
    }
    NvnRange *const there = range_find(h, off, off + size);
    if (there || !device_ready()) {
        return there;
    }
    const uint64_t in_window = (1ull << NVN_RANGE_SHIFT) - 1;
    const uint64_t lo = off & ~in_window, end = (off + size + in_window) & ~in_window;
    const uint64_t hi = end < h->size ? end : h->size;
    if (hi - lo > BLOCK_SIZE_MAX) {
        ONCE("NVN: deko3d has no memory blocks past 4 GiB, which a texture or buffer here would "
             "need");
        return NULL;
    }
    return range_make(slot, h, lo, hi);
}
