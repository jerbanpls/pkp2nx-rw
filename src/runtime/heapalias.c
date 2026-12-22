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

uint64_t g_o2n_heap_delta;
O2nHeapAliasStat g_o2n_heap_stat;

static uint64_t g_lo, g_hi;
static Handle g_self;

static uint64_t min64(uint64_t a, uint64_t b) {
    return a < b ? a : b;
}

static void note_fail(uint32_t rc) {
    uint32_t zero = 0u;
    __atomic_compare_exchange_n(&g_o2n_heap_stat.fail_rc, &zero, rc, false,
                                __ATOMIC_RELAXED, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_o2n_heap_stat.fails, 1u, __ATOMIC_RELAXED);
}

static bool shown_rw(uint64_t g, uint64_t size) {
    uint64_t end = g + size;
    for (uint64_t a = g; a < end; ) {
        MemoryInfo mi;
        u32 pi = 0;
        if (R_FAILED(svcQueryMemory(&mi, &pi, a))) return false;
        if (mi.type != MemType_ModuleCodeMutable || mi.perm != Perm_Rw ||
            mi.addr + mi.size <= a)
            return false;
        a = mi.addr + mi.size;
    }
    return true;
}

static uint32_t show(uint64_t g, uint64_t size) {
    uint64_t b = g + g_o2n_heap_delta;
    uint32_t rc = svcMapProcessCodeMemory(g_self, g, b, size);
    if (rc) return rc;
    rc = svcSetProcessMemoryPermission(g_self, g, size, Perm_Rw);
    if (rc) {
        if (shown_rw(g, size)) return 0u;
        svcUnmapProcessCodeMemory(g_self, g, b, size);
        return rc;
    }
    return 0u;
}

/* The kernel's region at a, and *next where it, or the range up to end, is over. */
static uint32_t region_at(uint64_t a, uint64_t end, MemoryInfo *mi, uint64_t *next) {
    u32 page = 0;
    const uint32_t rc = svcQueryMemory(mi, &page, a);
    if (!rc) *next = min64(mi->addr + mi->size, end);
    return rc;
}

static uint32_t show_pieces(uint64_t g, uint64_t size) {
    uint64_t end = g + size;
    uint64_t d = g_o2n_heap_delta;
    uint32_t waits = 0u;
    for (uint64_t a = g; a < end; ) {
        MemoryInfo mi;
        uint64_t next = end;
        uint32_t rc = region_at(a, end, &mi, &next);
        if (rc) return rc;
        if (mi.type == MemType_ModuleCodeStatic && waits < SHOWING_WAITS) {
            /* Another thread is in show(), or stopped there: finish it, or wait. */
            const uint64_t from = mi.addr > a ? mi.addr : a;
            rc = svcSetProcessMemoryPermission(g_self, from, next - from, Perm_Rw);
            if (R_FAILED(rc)) {
                svcSleepThread(SHOWING_WAIT_NS);
                waits++;
            }
            continue;
        }
        if (mi.type == MemType_ThreadLocal) {
            uint64_t z = 0u;
            __atomic_compare_exchange_n(&g_o2n_heap_stat.tls_first, &z, mi.addr, false,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED);
            __atomic_fetch_add(&g_o2n_heap_stat.tls_pages, 1u, __ATOMIC_RELAXED);
        } else if (mi.type == MemType_Unmapped) {
            for (uint64_t x = a; x < next; ) {
                MemoryInfo bi;
                u32 bpi = 0;
                rc = svcQueryMemory(&bi, &bpi, x + d);
                if (rc) return rc;
                uint64_t xn = min64(bi.addr + bi.size - d, next);
                if (bi.type == MemType_Heap && bi.attr == 0u) {
                    rc = show(x, xn - x);
                    if (rc) {
                        MemoryInfo gi;
                        u32 gpi = 0;
                        if (R_SUCCEEDED(svcQueryMemory(&gi, &gpi, x)) &&
                            gi.type != MemType_Unmapped && waits < SHOWING_WAITS) {
                            waits++;
                            a = x;
                            goto restart;
                        }
                        return rc;
                    }
                }
                x = xn;
            }
        }
        a = next;
    restart:
        ;
    }
    return 0u;
}

static uint32_t unshow(uint64_t g, uint64_t size) {
    uint64_t d = g_o2n_heap_delta;
    uint32_t rc = svcUnmapProcessCodeMemory(g_self, g, g + d, size);
    const uint64_t end = g + size;
    if (!rc) {
        __atomic_fetch_add(&g_o2n_heap_stat.taken, 1u, __ATOMIC_RELAXED);
        return 0u;
    }
    /* In pieces: first look whether all of it may go, then take it. */
    for (int pass = 0; pass < 2; pass++) {
        for (uint64_t a = g, next; a < end; a = next) {
            MemoryInfo mi;
            rc = region_at(a, end, &mi, &next);
            if (rc) return rc;
            if (mi.type != MemType_Unmapped) {
                if (pass == 0) {
                    if ((mi.type != MemType_ModuleCodeStatic &&
                         mi.type != MemType_ModuleCodeMutable) ||
                        mi.attr != 0u)
                        return O2N_HEAP_RC_REFUSED;
                } else {
                    rc = svcUnmapProcessCodeMemory(g_self, a, a + d, next - a);
                    if (rc) return rc;
                }
            }
        }
    }
    __atomic_fetch_add(&g_o2n_heap_stat.taken_pieced, 1u, __ATOMIC_RELAXED);
    return 0u;
}

bool o2n_heap_alias_setup(uint64_t g, uint64_t b, uint64_t size) {
    uint32_t rc = 0u;
    Handle self = o2n_loader_self(&rc);
    if (!self) {
        O2N_ERR("lazy memory: no process handle (0x%x); the heap is not aliased", rc);
        return false;
    }
    g_self = self;
    g_lo = g;
    g_hi = g + size;
    __atomic_store_n(&g_o2n_heap_delta, b - g, __ATOMIC_RELEASE);
    return true;
}

void o2n_heap_alias_off(void) {
    __atomic_store_n(&g_o2n_heap_delta, 0ull, __ATOMIC_RELEASE);
    g_lo = 0u;
    g_hi = 0u;
}

bool o2n_heap_alias_on(void) {
    return __atomic_load_n(&g_o2n_heap_delta, __ATOMIC_ACQUIRE) != 0u;
}

bool o2n_heap_inside(uint64_t addr, uint64_t size) {
    return g_o2n_heap_delta != 0u && addr >= g_lo && addr < g_hi && size <= g_hi - addr;
}

uint64_t o2n_heap_b(uint64_t g) {
    return o2n_heap_inside(g, 1u) ? (g + g_o2n_heap_delta) : g;
}

uint32_t o2n_heap_map(uint64_t g, uint64_t size) {
    if (!o2n_heap_inside(g, size)) return o2n_commit_svc_map(g, size);
    uint32_t rc = o2n_commit_svc_map(g + g_o2n_heap_delta, size);
    if (rc) return rc;
    rc = show(g, size);
    if (!rc) {
        __atomic_fetch_add(&g_o2n_heap_stat.shown, 1u, __ATOMIC_RELAXED);
        return 0u;
    }
    rc = show_pieces(g, size);
    if (rc) note_fail(rc);
    else __atomic_fetch_add(&g_o2n_heap_stat.pieced, 1u, __ATOMIC_RELAXED);
    return rc;
}

uint32_t o2n_heap_unmap(uint64_t g, uint64_t size) {
    if (!o2n_heap_inside(g, size)) return o2n_commit_svc_unmap(g, size);
    uint32_t rc = unshow(g, size);
    if (!rc) {
        rc = o2n_commit_svc_unmap(g + g_o2n_heap_delta, size);
        if (rc) { /* the game goes on with it */
            note_fail(rc);
            (void)show_pieces(g, size);
        }
    }
    return rc;
}

uint32_t o2n_heap_show(uint64_t g, uint64_t size) {
    if (!o2n_heap_inside(g, size)) return 0u;
    uint32_t rc = show(g, size);
    if (rc) note_fail(rc);
    else __atomic_fetch_add(&g_o2n_heap_stat.shown, 1u, __ATOMIC_RELAXED);
    return rc;
}

uint64_t o2n_heap_lend(uint64_t g, uint64_t size, uint32_t *rc) {
    if (!o2n_heap_inside(g, size)) {
        *rc = 0u;
        return g;
    }
    *rc = unshow(g, size);
    return *rc ? 0ull : (g + g_o2n_heap_delta);
}

uint64_t o2n_heap_take(uint64_t g, uint64_t size, uint32_t *rc) {
    if (!o2n_heap_inside(g, size)) {
        *rc = O2N_HEAP_RC_REFUSED;
        return 0ull;
    }
    *rc = unshow(g, size);
    if (*rc) return 0ull;
    uint64_t b = g + g_o2n_heap_delta;
    uint64_t end = b + size;
    for (uint64_t a = b; a < end; ) {
        MemoryInfo mi;
        u32 pi = 0;
        uint32_t qrc = svcQueryMemory(&mi, &pi, a);
        if (qrc || mi.type != MemType_Heap || mi.attr != 0u || (mi.perm & Perm_Rw) != Perm_Rw) {
            show_pieces(g, size);
            *rc = qrc ? qrc : O2N_HEAP_RC_REFUSED;
            return 0ull;
        }
        a = min64(mi.addr + mi.size, end);
    }
    return b;
}

uint32_t o2n_heap_reshow(uint64_t g, uint64_t size) {
    if (!o2n_heap_inside(g, size)) return 0u;
    uint32_t rc = show(g, size);
    if (!rc) {
        __atomic_fetch_add(&g_o2n_heap_stat.shown, 1u, __ATOMIC_RELAXED);
        return 0u;
    }
    rc = show_pieces(g, size);
    if (rc) note_fail(rc);
    return rc;
}
