/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Lazy memory: its set-up on the launcher thread, before the game is entered.
   See o2n/commit.h.

   The heap's memory (B) is at the top of the alias region. The game sees either
   that, or, with the heap aliased (o2n/heapalias.h), a range of the same size
   in the code region (G) that shows B's chunks. */

#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#include "commit_priv.h"
#include "o2n/boot.h"
#include "o2n/commit_boot.h"
#include "o2n/gate.h"
#include "o2n/heapalias.h"
#include "o2n/log.h"
#include "o2n/reclaim.h"
#include "o2n/util.h"
#include "o2n/zerofill.h"

#define BLOCK (2ull << 20) /* what the heap range is aligned to */
#define CODE_ALIGN 0x10000

O2nCommit g_o2n_commit;

static void *at(uint64_t addr)
{
    return (void *)(uintptr_t)addr;
}

/* --- where the game's heap goes ---------------------------------------------------- */

/* The kernel puts threads' TLS pages at random in its map region: 64 GiB of a
   39-bit process's code region, placed when the process is made, and named by no
   svcGetInfo. It does not know libnx's reservations, so a page made later can
   land in a hole of the game's heap. The chunk is then shown around it, and the
   game's heap overwrites that thread's TLS. All pages there are now lie in the
   region, so it is within its size of the lowest and of the highest. */
#define TLS_REGION (64ull << 30)

typedef struct {
    uint64_t from, to; /* where the region can be */
    uint32_t pages;    /* found; 0: from and to say nothing */
} TlsSpan;

static TlsSpan find_tls_span(void)
{
    uint64_t lowest = UINT64_MAX, highest = 0;
    TlsSpan span = {0};
    O2nMemWalk map = {0};
    for (int blocks = 0; blocks < 65536 && o2n_mem_next(&map); blocks++) {
        if (o2n_mem_state(&map.block) == MemType_ThreadLocal) {
            lowest = span.pages ? lowest : map.block.addr;
            highest = map.block.addr + map.block.size;
            span.pages++;
        }
    }
    if (span.pages) {
        span.from = highest > TLS_REGION ? highest - TLS_REGION : 0;
        span.to = lowest + TLS_REGION;
    }
    return span;
}

/* A free, aligned range of the code region, outside `avoid` if given;
   0: none. Only with the virtmem lock held. */
static uint64_t free_code_range(uint64_t size, const TlsSpan *avoid)
{
    VirtmemReservation *shut = NULL;
    if (avoid) {
        shut = virtmemAddReservation(at(avoid->from), avoid->to - avoid->from);
        if (!shut) {
            return 0;
        }
    }
    const void *found = virtmemFindCodeMemory(size + BLOCK, CODE_ALIGN);
    if (shut) {
        virtmemRemoveReservation(shut);
    }
    return O2N_ALIGN_UP((uint64_t)(uintptr_t)found, BLOCK);
}

/* The game's side of an aliased heap: where, and that it is reserved with libnx.
   held NULL: it has none. */
typedef struct {
    uint64_t at;
    VirtmemReservation *held;
} GameRange;

/* What the log says about the TLS pages, once the lock is free. */
static void log_tls_span(const TlsSpan *tls, bool avoided)
{
    if (avoided) {
        O2N_INFO("lazy memory: the game's heap kept out of 0x%lx..0x%lx, where the kernel puts "
                 "threads' TLS pages (%u found)", LU(tls->from), LU(tls->to), tls->pages);
        return;
    }
    const char *why = tls->pages ? "no room outside their region" : "no TLS page found";
    O2N_ERR("lazy memory: the game's heap could not be kept away from threads' TLS pages (%s); a "
            "thread made later may have its TLS inside the heap", why);
}

/* A heap that a TLS page can land in is still better than none. */
static GameRange take_game_range(uint64_t size)
{
    const TlsSpan tls = find_tls_span();
    const TlsSpan *avoid = tls.pages ? &tls : NULL;
    GameRange game = {0};
    /* Found and reserved in one go, or another thread's mapping gets there. */
    virtmemLock();
    game.at = free_code_range(size, avoid);
    if (!game.at && avoid) {
        avoid = NULL;
        game.at = free_code_range(size, NULL);
    }
    if (game.at) {
        game.held = virtmemAddReservation(at(game.at), size);
    }
    virtmemUnlock();
    if (game.at) {
        log_tls_span(&tls, avoid != NULL);
    }
    return game;
}

static void leave_game_range(GameRange *game)
{
    if (game->held) {
        virtmemLock();
        virtmemRemoveReservation(game->held);
        virtmemUnlock();
    }
    *game = (GameRange){0};
}

/* The heap at b shown to the game in the code region. */
static GameRange alias_heap(uint64_t b, uint64_t size)
{
    /* Kept for good, also for another try: a thread may be on it. */
    static uint8_t *stack;
    if (!stack) {
        stack = memalign(16, O2N_ENTRY_STACK);
    }
    GameRange game = take_game_range(size);
    if (stack && game.held && o2n_heap_alias(game.at, b, size)) {
        if (!g_o2n_zstack_top) {
            g_o2n_zstack_top = (uint64_t)(uintptr_t)(stack + O2N_ENTRY_STACK);
        }
        return game;
    }
    O2N_ERR("lazy memory: no second address for the heap: %lu MiB of the code region could not be "
            "had or aliased%s; the game sees the heap where it is",
            LU(size >> 20), stack ? "" : " (or no entry stack)");
    leave_game_range(&game);
    return game;
}

static void unalias_heap(GameRange *game)
{
    (void)o2n_heap_alias(0, 0, 0);
    leave_game_range(game);
}

/* The top of the alias region for a heap of this size. 0: it cannot be. */
static uint64_t find_heap(uint64_t heap_size, uint64_t region, uint64_t region_size)
{
    const uint64_t end = region + region_size;
    const uint64_t b = (end - O2N_ALIGN_UP(heap_size, BLOCK)) & ~(BLOCK - 1);
    if (!region_size || b < region || end - b > region_size / 2) {
        O2N_ERR("lazy memory: a %lu MiB heap does not fit the alias region", LU(heap_size >> 20));
        return 0;
    }
    const O2nMemLook look = o2n_mem_look(b, end);
    if (!look.free) {
        O2N_ERR("lazy memory: [0x%lx, 0x%lx) is not free (block 0x%lx+0x%lx type 0x%x)", LU(b),
                LU(end), LU(look.block.addr), LU(look.block.size), look.block.type);
        return 0;
    }
    return b;
}

/* --- the chunks ---------------------------------------------------------------------- */

static void turn_off(O2nCommit *c)
{
    __atomic_store_n(&c->enabled, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&c->limit, 0, __ATOMIC_RELEASE);
}

typedef enum { READY, FAILED, FAILED_ALIASED } Outcome;

/* The heap c made as planned (but for the bitmap, which comes from here), and
   tested. game: its range, if it is aliased. FAILED_ALIASED: all is undone, and
   it can be tried without the alias. */
static Outcome set_up_chunks(O2nCommit *c, O2nCommitPlan plan, GameRange *game, bool *fresh_zero)
{
    const uint64_t chunk = 1ull << plan.shift;
    const size_t words = o2n_commit_bitmap_words(plan.cap, plan.shift);
    plan.bitmap = calloc(words, sizeof(*plan.bitmap));
    if (!plan.bitmap || !o2n_commit_init(c, &plan)) {
        O2N_ERR("lazy memory: off: no room for its bitmap (%zu words), or a plan that cannot be",
                words);
        free(plan.bitmap);
        if (game->held) {
            unalias_heap(game);
        }
        return FAILED;
    }
    if (o2n_commit_self_test(c, fresh_zero)) {
        return READY;
    }
    turn_off(c);
    o2n_commit_release(c);
    if (!game->held) {
        O2N_ERR("lazy memory: off: its self-test failed (the lines above say where)");
        return FAILED;
    }
    /* When showing the first chunk failed, its memory is mapped but not
       marked. The next try must not find it. */
    o2n_heap_unmap(plan.base, chunk);
    o2n_commit_svc_unmap(o2n_heap_b(plan.base), chunk);
    c->bitmap = NULL;
    free(plan.bitmap);
    unalias_heap(game);
    O2N_ERR("lazy memory: the self-test failed with the heap at two addresses (the lines above say "
            "where); trying again with one");
    return FAILED_ALIASED;
}

/* The range below the heap, for the runtime's own mappings: they are given back
   whole when it is done with them. Without it the runtime does with less. */
static void keep_side_range(uint64_t b, uint64_t region)
{
    const uint64_t side = b - O2N_SIDE_SIZE;
    if (side <= region || !o2n_mem_look(side, b).free || !o2n_mem_reserve(side, O2N_SIDE_SIZE)) {
        return;
    }
    g_o2n_gate.lazy_side = side;
    O2N_INFO("lazy memory: side range 0x%lx+0x%lx kept for the runtime's own mappings", LU(side),
             LU(O2N_SIDE_SIZE));
}

/* Zero pages can go, as the page mapped later in their place reads zero too. */
static void start_reclaim(void)
{
    if (o2n_reclaim_init()) {
        O2N_INFO("memory reclaim: on: with less than %u MiB free, heap pages that hold only zeros "
                 "go back to the system, but for those in NVN pools (a new page reads zero)",
                 512u);
    }
}

/* The game's memset (hooked) need not map a chunk only to clear it. */
static void start_zero_fill(void)
{
    o2n_zero_fill_start();
    O2N_INFO("lazy memory: the game's memset is hooked: clearing %u KiB or more skips chunks "
             "that have no memory yet (a new chunk reads zero)",
             O2N_ZERO_FILL_MIN >> 10);
}

bool o2n_commit_start(uint64_t heap_size, uint32_t chunk_shift, bool aliased)
{
    const uint64_t resource = o2n_mem_info(InfoType_SystemResourceSizeTotal);
    const uint64_t region = o2n_mem_info(InfoType_AliasRegionAddress);
    const uint64_t region_size = o2n_mem_info(InfoType_AliasRegionSize);
    O2N_INFO("lazy memory: starting: system resource %lu KiB (%lu KiB used), alias region "
             "0x%lx+0x%lx, game heap up to %lu MiB in chunks of %lu KiB",
             LU(resource >> 10), LU(o2n_mem_info(InfoType_SystemResourceSizeUsed) >> 10),
             LU(region), LU(region_size), LU(heap_size >> 20), LU((1ull << chunk_shift) >> 10));
    if (!resource) {
        O2N_ERR("lazy memory: off: the kernel maps memory only for a title that sets "
                "system_resource_size in its npdm, and this one has 0");
        return false;
    }
    const uint64_t b = find_heap(heap_size, region, region_size);
    if (!b) {
        return false;
    }
    const uint64_t size = region + region_size - b;
    GameRange game = {0};
    if (aliased) {
        game = alias_heap(b, size);
    }
    const uint64_t g = game.at;
    const O2nCommitPlan plan = {
        .base = g ? g : b,
        .cap = size,
        .shift = chunk_shift,
        .map = g ? o2n_heap_map : o2n_commit_svc_map,
        .unmap = o2n_heap_unmap,
    };
    bool fresh_zero = false;
    switch (set_up_chunks(&g_o2n_commit, plan, &game, &fresh_zero)) {
    case FAILED_ALIASED:
        return o2n_commit_start(heap_size, chunk_shift, false);
    case FAILED:
        return false;
    case READY:
        break;
    }
    /* A chunk that is not mapped looks free to libnx. */
    if (!o2n_mem_reserve(b, size)) {
        O2N_ERR("lazy memory: off: libnx would not keep its own mappings out of the heap's range");
        turn_off(&g_o2n_commit);
        return false;
    }
    o2n_gate_lazy_setup(plan.base, b, size, heap_size, region);
    if (g) {
        O2N_INFO("lazy memory: two addresses for the heap: the game uses 0x%lx+0x%lx (code region), "
                 "and a chunk is filled at 0x%lx+0x%lx (alias region) before the game sees it",
                 LU(g), LU(size), LU(b), LU(size));
    }
    keep_side_range(b, region);
    const bool hooked = g_o2n_zero_fill.body != 0;
    if (fresh_zero) {
        start_reclaim();
        if (hooked) {
            start_zero_fill();
        }
    } else {
        O2N_INFO("memory reclaim: off: a chunk just mapped did not read zero, so pages of zeros cannot "
                 "go back");
        if (hooked) {
            O2N_INFO("lazy memory: zero fills map what they clear (a fresh chunk did not read "
                     "zero)");
        }
    }
    O2N_INFO("lazy memory: ready: chunks are mapped at their first use in 0x%lx+0x%lx (%lu MiB); "
             "0x%lx bytes of the alias region are left for the game to map itself",
             LU(plan.base), LU(size), LU(size >> 20), LU(b - region));
    o2n_summary_write("The memory was set up, but the game's own code did not start. See last.log.");
    return true;
}
