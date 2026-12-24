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
#define ENTRY_STACK 0x2000 /* the exception entry's own stack, for o2n_heap_map */

extern uint64_t g_o2n_zstack_top; /* its top; RAM compression sets one of its own */

static void *at(uint64_t addr)
{
    return (void *)(uintptr_t)addr;
}

static VirtmemReservation *reserve(uint64_t addr, uint64_t size)
{
    virtmemLock();
    VirtmemReservation *r = virtmemAddReservation(at(addr), size);
    virtmemUnlock();
    return r;
}

static void unreserve(VirtmemReservation *r)
{
    virtmemLock();
    virtmemRemoveReservation(r);
    virtmemUnlock();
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
    uint64_t lowest = UINT64_MAX, highest = 0, addr = 0;
    TlsSpan span = {0};
    MemoryInfo mi;
    for (int blocks = 0; blocks < 65536 && o2n_mem_next(&addr, &mi); blocks++) {
        if (o2n_mem_state(&mi) == MemType_ThreadLocal) {
            lowest = span.pages ? lowest : mi.addr;
            highest = mi.addr + mi.size;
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

/* Where the game's heap goes, reserved with libnx: *held. 0: nowhere. A heap
   that a TLS page can land in is still better than none. */
static uint64_t find_game_range(uint64_t size, VirtmemReservation **held)
{
    const TlsSpan tls = find_tls_span();
    /* Found and reserved in one go, or another thread's mapping gets there. */
    virtmemLock();
    uint64_t g = tls.pages ? free_code_range(size, &tls) : 0;
    const bool clear = g != 0;
    if (!clear) {
        g = free_code_range(size, NULL);
    }
    *held = g ? virtmemAddReservation(at(g), size) : NULL;
    virtmemUnlock();
    if (clear) {
        O2N_INFO("lazy memory: the game's heap kept out of 0x%lx..0x%lx, where the kernel "
                 "puts threads' TLS pages (%u found)",
                 LU(tls.from), LU(tls.to), tls.pages);
    } else if (g) {
        O2N_ERR("lazy memory: the game's heap could not be kept away from threads' TLS "
                "pages (%s); a thread made later may have its TLS inside the heap",
                tls.pages ? "no room outside their region" : "no TLS page found");
    }
    return *held ? g : 0;
}

/* The heap at b shown to the game in the code region: where. 0: it is not. */
static uint64_t alias_heap(uint64_t b, uint64_t size, VirtmemReservation **held)
{
    static uint8_t *stack;
    if (!stack) {
        stack = memalign(16, ENTRY_STACK);
    }
    const uint64_t g = find_game_range(size, held);
    if (stack && g && o2n_heap_alias_setup(g, b, size)) {
        if (!g_o2n_zstack_top) {
            g_o2n_zstack_top = (uint64_t)(uintptr_t)(stack + ENTRY_STACK);
        }
        return g;
    }
    O2N_ERR("lazy memory: no %lu MiB of code address space%s; the heap is not aliased",
            LU(size >> 20), stack ? "" : " (or no entry stack)");
    if (*held) {
        unreserve(*held);
        *held = NULL;
    }
    return 0;
}

static void unalias_heap(VirtmemReservation *held)
{
    o2n_heap_alias_off();
    unreserve(held);
}

/* The top of the alias region for a heap of this size. 0: it cannot be. */
static uint64_t find_heap(uint64_t heap_size, uint64_t region, uint64_t region_size)
{
    MemoryInfo mi;
    const uint64_t end = region + region_size;
    const uint64_t b = (end - O2N_ALIGN_UP(heap_size, BLOCK)) & ~(BLOCK - 1);
    if (!region_size || b < region || end - b > region_size / 2) {
        O2N_ERR("lazy memory: a %lu MiB heap does not fit the alias region", LU(heap_size >> 20));
        return 0;
    }
    if (!o2n_mem_free_to(b, end, &mi)) {
        O2N_ERR("lazy memory: [0x%lx, 0x%lx) is not free (block 0x%lx+0x%lx type 0x%x)", LU(b),
                LU(end), LU(mi.addr), LU(mi.size), mi.type);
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

/* g_o2n_commit on [base, base + size), tested. held: the reservation of an
   aliased heap, else NULL. FAILED_ALIASED: all is undone, and it can be tried
   without the alias. */
static Outcome set_up_chunks(uint64_t base, uint64_t size, uint32_t shift,
                             VirtmemReservation *held, bool *fresh_zero)
{
    O2nCommit *c = &g_o2n_commit;
    const size_t words = o2n_commit_bitmap_words(size, shift);
    uint64_t *bitmap = calloc(words, sizeof(*bitmap));
    if (!bitmap ||
        !o2n_commit_init(c, base, size, shift, bitmap, held ? o2n_heap_map : o2n_commit_svc_map)) {
        O2N_ERR("lazy memory: set-up failed (bitmap of %zu words)", words);
        free(bitmap);
        if (held) {
            unalias_heap(held);
        }
        return FAILED;
    }
    if (o2n_commit_self_test(c, fresh_zero)) {
        return READY;
    }
    turn_off(c);
    o2n_commit_release(c, o2n_heap_unmap);
    if (!held) {
        O2N_ERR("lazy memory: self-test failed; not used");
        return FAILED;
    }
    /* When showing the first chunk failed, its memory is mapped but not
       marked. The next try must not find it. */
    o2n_heap_unmap(base, 1ull << shift);
    o2n_commit_svc_unmap(o2n_heap_b(base), 1ull << shift);
    c->bitmap = NULL;
    free(bitmap);
    unalias_heap(held);
    O2N_ERR("lazy memory: self-test failed with the heap aliased; trying without");
    return FAILED_ALIASED;
}

/* The range below the heap, for the runtime's own mappings: they are given back
   whole when it is done with them. Without it the runtime does with less. */
static void keep_side_range(uint64_t b, uint64_t region)
{
    MemoryInfo mi;
    const uint64_t side = b - O2N_SIDE_SIZE;
    if (side <= region || !o2n_mem_free_to(side, b, &mi) || !reserve(side, O2N_SIDE_SIZE)) {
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
        O2N_INFO("memory reclaim: on; below %u MiB free, all-zero heap pages outside the NVN pools "
                 "are given back (a fresh page reads zero)",
                 512u);
    }
}

/* The game's memset (hooked) need not map a chunk only to clear it. */
static void start_zero_fill(void)
{
    __atomic_store_n(&g_o2n_zero_fill.on, 1, __ATOMIC_RELEASE);
    O2N_INFO("lazy memory: zero fills of %u KiB or more leave never-mapped chunks alone "
             "(memset hooked; a fresh chunk reads zero)",
             O2N_ZERO_FILL_MIN >> 10);
}

bool o2n_commit_start(uint64_t heap_size, uint32_t chunk_shift, bool aliased)
{
    const uint64_t resource = o2n_mem_info(InfoType_SystemResourceSizeTotal);
    const uint64_t region = o2n_mem_info(InfoType_AliasRegionAddress);
    const uint64_t region_size = o2n_mem_info(InfoType_AliasRegionSize);
    O2N_INFO("lazy memory: system resource %lu KiB (%lu used), alias region 0x%lx+0x%lx; heap "
             "%lu MiB in %lu KiB chunks",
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
    VirtmemReservation *held = NULL;
    const uint64_t g = aliased ? alias_heap(b, size, &held) : 0;
    const uint64_t base = g ? g : b;
    bool fresh_zero = false;
    switch (set_up_chunks(base, size, chunk_shift, held, &fresh_zero)) {
    case FAILED_ALIASED:
        return o2n_commit_start(heap_size, chunk_shift, false);
    case FAILED:
        return false;
    case READY:
        break;
    }
    /* A chunk that is not mapped looks free to libnx. */
    if (!reserve(b, size)) {
        O2N_ERR("lazy memory: off: libnx would not keep its own mappings out of the heap's range");
        turn_off(&g_o2n_commit);
        return false;
    }
    o2n_gate_lazy_setup(base, b, size, heap_size, region);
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
        O2N_INFO("memory reclaim: off (a fresh chunk did not read zero)");
        if (hooked) {
            O2N_INFO("lazy memory: zero fills map what they clear (a fresh chunk did not read "
                     "zero)");
        }
    }
    O2N_INFO("lazy memory: ready: chunks are mapped at their first use in 0x%lx+0x%lx (%lu MiB); "
             "0x%lx bytes of the alias region are left for the game to map itself",
             LU(base), LU(size), LU(size >> 20), LU(b - region));
    o2n_summary_write("The memory was set up, but the game's own code did not start. See last.log.");
    return true;
}
