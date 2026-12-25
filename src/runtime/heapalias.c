/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <switch/kernel/svc.h>
#include <switch/result.h>
#include <switch/types.h>

#include "o2n/commit_boot.h"
#include "o2n/heapalias.h"
#include "o2n/loader.h"
#include "o2n/log.h"

#define SHOWING_WAITS   2000u
#define SHOWING_WAIT_NS 50000ll
/* kernel result for memory that is in use and cannot be taken back now */
#define RC_REFUSED      0xd401u

uint64_t g_o2n_heap_delta; /* B - G; 0: off, and nothing else here counts */
O2nHeapAliasStat g_o2n_heap_stat;

/* What the game sees: size bytes from `from` on, 0 while off, in the process
   that the kernel calls name. */
static struct {
    uint64_t from, size;
    Handle process;
} g_game;

static void count(uint64_t *n) {
    __atomic_fetch_add(n, 1u, __ATOMIC_RELAXED);
}

static void note_fail(uint32_t rc) {
    uint32_t none = 0u;
    __atomic_compare_exchange_n(&g_o2n_heap_stat.fail_rc, &none, rc, false,
                                __ATOMIC_RELAXED, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_o2n_heap_stat.fails, 1u, __ATOMIC_RELAXED);
}

/* A page of the kernel's in the range (find_tls_span in commit_boot.c). */
static void note_tls_page(uint64_t at) {
    uint64_t first = 0u;
    __atomic_compare_exchange_n(&g_o2n_heap_stat.tls_first, &first, at, false, __ATOMIC_RELAXED,
                                __ATOMIC_RELAXED);
    count(&g_o2n_heap_stat.tls_pages);
}

/* The end of a step that is counted: a success at n (NULL: not at all), a
   refusal with the others. */
static uint32_t counted(uint32_t rc, uint64_t *n) {
    if (rc != 0u)
        note_fail(rc);
    else if (n != NULL)
        count(n);
    return rc;
}

/* The memory from an address on that the kernel treats alike; to: where it, or
   the range that is looked at, is over. */
typedef struct {
    uint64_t start; /* may lie before that address */
    uint64_t to;
    uint32_t type, attr, perm;
} Part;

static uint32_t part_at(uint64_t at, uint64_t end, Part *p) {
    MemoryInfo mi;
    u32 page = 0;
    const uint32_t rc = svcQueryMemory(&mi, &page, at);
    if (rc != 0u)
        return rc;
    const uint64_t over = mi.addr + mi.size;
    *p = (Part){.start = mi.addr,
                .to = over < end ? over : end,
                .type = mi.type,
                .attr = mi.attr,
                .perm = mi.perm};
    return 0u;
}

/* Whether the game can read and write all of a range already. */
static bool shown_rw(uint64_t g, uint64_t size) {
    const uint64_t end = g + size;
    Part p = {.to = g};
    while (p.to < end) {
        const uint64_t at = p.to;
        if (part_at(at, end, &p) != 0u || p.to <= at ||
            p.type != MemType_ModuleCodeMutable || p.perm != Perm_Rw)
            return false;
    }
    return true;
}

/* The kernel's three steps, on a range of the game's. */
static uint32_t alias(uint64_t g, uint64_t size) {
    return svcMapProcessCodeMemory(g_game.process, g, g + g_o2n_heap_delta, size);
}

static uint32_t give_rights(uint64_t g, uint64_t size) {
    return svcSetProcessMemoryPermission(g_game.process, g, size, Perm_Rw);
}

static uint32_t unalias(uint64_t g, uint64_t size) {
    return svcUnmapProcessCodeMemory(g_game.process, g, g + g_o2n_heap_delta, size);
}

/* All in one step, or not at all. The kernel does it in two: between them
   another thread sees code memory without rights, and may finish it for us
   (show_pieces); then the second step fails here, and that is fine. */
static uint32_t show(uint64_t g, uint64_t size) {
    const uint32_t unmapped = alias(g, size);
    if (unmapped != 0u)
        return unmapped;
    const uint32_t no_rights = give_rights(g, size);
    if (no_rights == 0u || shown_rw(g, size))
        return 0u;
    (void)unalias(g, size); /* there is nothing to do about a refusal */
    return no_rights;
}

/* Shows what has memory at B of a range that is not mapped at G, and moves *at
   on. It stops early, without an error, at a part that another thread has shown
   meanwhile. */
static uint32_t show_gap(uint64_t *at, uint64_t end, uint32_t *waits) {
    const uint64_t d = g_o2n_heap_delta;
    while (*at < end) {
        Part b, now;
        uint32_t rc = part_at(*at + d, end + d, &b);
        if (rc != 0u)
            return rc;
        const uint64_t to = b.to - d;
        if (b.type == MemType_Heap && b.attr == 0u)
            rc = show(*at, to - *at);
        if (rc != 0u) {
            const bool raced = part_at(*at, end, &now) == 0u && now.type != MemType_Unmapped &&
                               *waits < SHOWING_WAITS;
            *waits += raced;
            return raced ? 0u : rc;
        }
        *at = to;
    }
    return 0u;
}

/* Shows all of a range that is not shown yet, whatever other threads do to it. */
static uint32_t show_pieces(uint64_t g, uint64_t size) {
    const uint64_t end = g + size;
    uint32_t waits = 0u; /* so often in all it looks again at the same place */
    while (g < end) {
        Part p;
        uint32_t rc = part_at(g, end, &p);
        if (rc != 0u)
            return rc;
        if (p.type == MemType_Unmapped) {
            rc = show_gap(&g, p.to, &waits);
            if (rc != 0u)
                return rc;
        } else if (p.type == MemType_ModuleCodeStatic && waits < SHOWING_WAITS) {
            /* Another thread is in show(), or stopped there: finish it, or wait. */
            const uint64_t from = p.start > g ? p.start : g;
            if (give_rights(from, p.to - from) != 0u) {
                waits++;
                svcSleepThread(SHOWING_WAIT_NS);
            }
        } else {
            if (p.type == MemType_ThreadLocal)
                note_tls_page(p.start);
            g = p.to;
        }
    }
    return 0u;
}

/* Whether what is shown of a range may all be taken back: nobody uses it. */
static uint32_t may_unshow(uint64_t g, uint64_t end) {
    for (Part p; g < end; g = p.to) {
        const uint32_t rc = part_at(g, end, &p);
        if (rc != 0u)
            return rc;
        const bool code = p.type == MemType_ModuleCodeMutable || p.type == MemType_ModuleCodeStatic;
        if (p.type != MemType_Unmapped && (!code || p.attr != 0u))
            return RC_REFUSED;
    }
    return 0u;
}

static uint32_t unshow_pieces(uint64_t g, uint64_t end) {
    uint32_t rc = may_unshow(g, end);
    for (Part p; rc == 0u && g < end; g = p.to) {
        rc = part_at(g, end, &p);
        if (rc == 0u && p.type != MemType_Unmapped)
            rc = unalias(g, p.to - g);
    }
    return rc;
}

static uint32_t unshow(uint64_t g, uint64_t size) {
    if (unalias(g, size) == 0u) {
        count(&g_o2n_heap_stat.taken);
        return 0u;
    }
    const uint32_t rc = unshow_pieces(g, g + size);
    if (rc == 0u)
        count(&g_o2n_heap_stat.taken_pieced);
    return rc;
}

/* In one step, or else in pieces: then *pieced is counted, if given. */
static uint32_t show_again(uint64_t g, uint64_t size, uint64_t *pieced) {
    if (show(g, size) == 0u)
        return counted(0u, &g_o2n_heap_stat.shown);
    return counted(show_pieces(g, size), pieced);
}

/* Both only at boot, before there is a chunk or another user. The distance says
   that it is on: it is set last, and goes first. */
bool o2n_heap_alias(uint64_t g, uint64_t b, uint64_t size) {
    if (size == 0u) {
        __atomic_store_n(&g_o2n_heap_delta, 0ull, __ATOMIC_RELEASE);
        g_game.from = g_game.size = 0u;
        return true;
    }
    Handle process;
    const uint32_t why = o2n_own_process(&process);
    if (process == INVALID_HANDLE) {
        O2N_ERR("lazy memory: no process handle (0x%x); the heap is not aliased", why);
        return false;
    }
    g_game.from = g;
    g_game.size = size;
    g_game.process = process;
    __atomic_store_n(&g_o2n_heap_delta, b - g, __ATOMIC_RELEASE);
    return true;
}

bool o2n_heap_alias_on(void) {
    return __atomic_load_n(&g_o2n_heap_delta, __ATOMIC_ACQUIRE) != 0u;
}

bool o2n_heap_inside(uint64_t addr, uint64_t size) {
    const uint64_t into = addr - g_game.from; /* wraps to a large one below it */
    return into < g_game.size && size <= g_game.size - into;
}

uint64_t o2n_heap_b(uint64_t g) {
    return o2n_heap_inside(g, 1u) ? (g + g_o2n_heap_delta) : g;
}

uint32_t o2n_heap_map(uint64_t g, uint64_t size) {
    const bool aliased = o2n_heap_inside(g, size);
    const uint32_t rc = o2n_commit_svc_map(aliased ? g + g_o2n_heap_delta : g, size);
    return rc != 0u || !aliased ? rc : show_again(g, size, &g_o2n_heap_stat.pieced);
}

uint32_t o2n_heap_unmap(uint64_t g, uint64_t size) {
    const O2nHeapHidden part = o2n_heap_lend(g, size);
    if (part.rc != 0u)
        return part.rc;
    const uint32_t rc = o2n_commit_svc_unmap(part.at, size);
    if (rc != 0u && part.at != g) { /* the game goes on with it */
        note_fail(rc);
        (void)show_pieces(g, size);
    }
    return rc;
}

uint32_t o2n_heap_show(uint64_t g, uint64_t size) {
    return o2n_heap_inside(g, size) ? counted(show(g, size), &g_o2n_heap_stat.shown) : 0u;
}

O2nHeapHidden o2n_heap_lend(uint64_t g, uint64_t size) {
    const bool aliased = o2n_heap_inside(g, size);
    const uint32_t rc = aliased ? unshow(g, size) : 0u;
    if (rc != 0u)
        return (O2nHeapHidden){.rc = rc};
    return (O2nHeapHidden){.at = aliased ? g + g_o2n_heap_delta : g};
}

/* Whether a range is plain heap that can be read and written, in no use. */
static uint32_t all_plain(uint64_t b, uint64_t end) {
    for (Part p; b < end; b = p.to) {
        const uint32_t rc = part_at(b, end, &p);
        if (rc != 0u)
            return rc;
        if (p.attr != 0u || p.type != MemType_Heap || (p.perm & Perm_Rw) != Perm_Rw)
            return RC_REFUSED;
    }
    return 0u;
}

O2nHeapHidden o2n_heap_take(uint64_t g, uint64_t size) {
    const uint64_t b = g + g_o2n_heap_delta;
    uint32_t rc = o2n_heap_inside(g, size) ? unshow(g, size) : RC_REFUSED;
    if (rc != 0u)
        return (O2nHeapHidden){.rc = rc};
    rc = all_plain(b, b + size);
    if (rc != 0u) {
        (void)show_pieces(g, size);
        return (O2nHeapHidden){.rc = rc};
    }
    return (O2nHeapHidden){.at = b};
}

uint32_t o2n_heap_reshow(uint64_t g, uint64_t size) {
    return o2n_heap_inside(g, size) ? show_again(g, size, NULL) : 0u;
}
