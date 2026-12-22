/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "o2n/boot.h"
#include "o2n/commit.h"
#include "o2n/commit_boot.h"
#include "o2n/gate.h"
#include "o2n/heapalias.h"
#include "o2n/loader.h"
#include "o2n/log.h"
#include "o2n/pinfault.h"
#include "o2n/reclaim.h"
#include "o2n/util.h"
#include "o2n/zerofill.h"

#define HEAP_ALIGN (2ull << 20)
#define TIMING_FAULTS 32
#define LAZY_WINDOW_MIN (16ull << 20)
#define LAZY_WINDOW_SHOWN 6
#define TEST_CHUNKS (TIMING_FAULTS + 4)
#define ENTRY_STACK 0x2000u
#define KMAP_SIZE (64ull << 30)

extern void o2n_commit_test_regs(uint64_t addr);
extern uint64_t g_o2n_zstack_top;

uint64_t g_o2n_oom_woken;
uint32_t g_o2n_oom_gen_seen;
uint8_t g_o2n_oom_wake;

static bool g_fresh_zero;
static bool g_safe_reads;
static uint64_t g_oom_signalled;

static const char *const k_mem_state[] = {
    "unmapped", "io", "static", "code", "code data", "heap",
    "shared", "alias", "module code", "module data", "ipc0", "stack",
    "tls", "transfer (isolated)", "transfer", "process", "reserved", "ipc1",
    "ipc3", "kernel stack", "code ro", "code rw", "coverage", "insecure"
};

#define MEM_STATES (sizeof(k_mem_state) / sizeof(k_mem_state[0]))

static uint32_t heap_unmap(uint64_t addr, uint64_t size) {
    return o2n_heap_unmap(addr, size);
}

static uint64_t info(uint32_t id) {
    u64 v = 0;
    return R_FAILED(svcGetInfo(&v, id, CUR_PROCESS_HANDLE, 0)) ? 0u : v;
}

static bool mapped_rw(const MemoryInfo *mi) {
    return mi->type != MemType_Unmapped && (mi->perm & Perm_Rw) == Perm_Rw;
}

static void __attribute__((format(printf, 4, 5)))
bad_reg(char *buf, size_t bufsz, unsigned *count, const char *fmt, ...) {
    unsigned prev = (*count)++;
    if (prev >= 8u)
        return;
    size_t len = strlen(buf);
    if (len + 2u >= bufsz)
        return;
    if (len > 0u) {
        buf[len++] = ';';
        buf[len++] = ' ';
        buf[len] = '\0';
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf + len, bufsz - len, fmt, ap);
    va_end(ap);
}

static const char *check_regs(const uint8_t *d, uint64_t addr, char *buf, size_t bufsz) {
    buf[0] = '\0';
    unsigned count = 0;

    uint64_t x0 = o2n_rd64(d + 0x00);
    if (x0 != addr)
        bad_reg(buf, bufsz, &count, "x0 = 0x%lx", (unsigned long)x0);

    for (unsigned n = 1; n <= 30; n++) {
        if (n == 18)
            continue;
        uint64_t v = o2n_rd64(d + (size_t)n * 8u);
        if (v != 0xa500u + n)
            bad_reg(buf, bufsz, &count, "x%u = 0x%lx", n, (unsigned long)v);
    }

    uint64_t nzcv = o2n_rd64(d + 0x100) & 0xF0000000u;
    if (nzcv != 0x60000000u)
        bad_reg(buf, bufsz, &count, "NZCV = 0x%lx", (unsigned long)nzcv);

    for (unsigned n = 0; n < 32; n++) {
        uint64_t lo = o2n_rd64(d + 0x200 + (size_t)n * 16u);
        uint64_t hi = o2n_rd64(d + 0x200 + (size_t)n * 16u + 8u);
        uint64_t want = 0x5100u + n;
        if (lo != want || hi != want)
            bad_reg(buf, bufsz, &count, "q%u = 0x%lx:%lx", n, (unsigned long)hi, (unsigned long)lo);
    }

    if (count == 0u)
        return NULL;
    size_t len = strlen(buf);
    if (len < bufsz) {
        snprintf(buf + len, bufsz - len,
                 " (%u wrong; expected x_n = 0xa500+n, q_n = 0x5100+n)", count);
    }
    return buf;
}

static bool query(uint64_t addr, MemoryInfo *mi) {
    u32 page_info = 0;
    if (R_FAILED(svcQueryMemory(mi, &page_info, addr))) {
        memset(mi, 0, sizeof(*mi));
        return false;
    }
    return true;
}

static bool self_test(O2nCommit *c) {
    uint64_t chunk = 1ull << c->shift;
    uint64_t base = c->base;

    uint32_t rc = c->map(base, chunk);
    MemoryInfo mi;
    query(base, &mi);
    if (rc == 0u && mapped_rw(&mi)) {
        uint64_t nonzero = 0;
        const volatile uint64_t *p = (const volatile uint64_t *)(uintptr_t)base;
        for (uint64_t i = 0; i < chunk / 8u; i++) {
            if (p[i] != 0u)
                nonzero++;
        }
        g_fresh_zero = (nonzero == 0u);
    }

    bool lend_bad = false;
    if (rc == 0u && mapped_rw(&mi)) {
        Handle src = 0;
        Handle self = o2n_loader_self(&src);
        uint32_t lrc = 0, mrc = 0, xrc = 0, rrc = 0;
        uint64_t from = o2n_heap_lend(base, chunk, &lrc);
        MemoryInfo cm = {0};
        uint64_t dst = 0;

        virtmemLock();
        if (self && from)
            dst = (uint64_t)(uintptr_t)virtmemFindCodeMemory(chunk, 0x10000);
        if (dst) {
            mrc = svcMapProcessCodeMemory(self, dst, from, chunk);
            if (mrc == 0u) {
                query(dst, &cm);
                xrc = svcUnmapProcessCodeMemory(self, dst, from, chunk);
            }
        }
        virtmemUnlock();

        if (from != 0u && from != base)
            rrc = o2n_heap_reshow(base, chunk);

        const char *why = !self ? " (no process handle)"
                                : (!dst ? " (no free code address space)" : "");
        O2N_INFO("lazy memory self-test: a chunk aliased as code (ldr:ro's map): "
                 "MapProcessCodeMemory(0x%lx) -> 0x%x (state 0x%x, perm %u), unmap -> 0x%x%s; "
                 "lent 0x%x, shown again 0x%x",
                 (unsigned long)dst, mrc, cm.type, cm.perm, xrc, why, lrc, rrc);
        lend_bad = (lrc != 0u || rrc != 0u);
    }

    uint32_t urc = (rc == 0u) ? heap_unmap(base, chunk) : 0u;
    O2N_INFO("lazy memory self-test: MapPhysicalMemory(0x%lx, 0x%lx) -> 0x%x "
             "(state 0x%x, perm %u, attr 0x%x), %s, unmap -> 0x%x",
             (unsigned long)base, (unsigned long)chunk, rc,
             mi.type, mi.perm, mi.attr,
             g_fresh_zero ? "reads all zero" : "does not read all zero", urc);
    if (rc || urc || lend_bad || !mapped_rw(&mi))
        return false;

    __atomic_store_n(&c->limit, (uint64_t)TEST_CHUNKS << c->shift, __ATOMIC_RELEASE);
    __atomic_store_n(&c->enabled, 1u, __ATOMIC_RELEASE);

    O2N_INFO("lazy memory self-test: deliberate fault at 0x%lx "
             "(if the log ends here, resuming after a fault does not work)",
             (unsigned long)base);
    o2n_logfile_pump();
    o2n_summary_write("Stopped in the lazy memory self-test (a deliberate fault at boot did not resume). See last.log.");

    o2n_commit_test_regs(base);
    char why[200];
    const char *bad = check_regs((const uint8_t *)(uintptr_t)base, base, why, sizeof(why));
    O2N_INFO("lazy memory self-test: fault resumed, %s (%lu fault, %lu repeat)",
             bad ? bad : "every register preserved",
             (unsigned long)c->faults, (unsigned long)c->repeats);
    if (bad != NULL || c->faults != 1u)
        return false;

    uint64_t t0 = armGetSystemTick();
    for (int i = 1; i <= TIMING_FAULTS; i++) {
        volatile uint64_t *p = (volatile uint64_t *)(uintptr_t)(base + ((uint64_t)i << c->shift));
        *p = (uint64_t)i;
    }
    uint64_t ns = armTicksToNs(armGetSystemTick() - t0);
    uint64_t timed = c->faults - 1u;
    O2N_INFO("lazy memory self-test: %lu faults in %lu us (%lu ns each)",
             (unsigned long)timed, (unsigned long)(ns / 1000u),
             (unsigned long)(timed ? ns / timed : 0u));

    uint64_t pre_at = base + ((uint64_t)(TIMING_FAULTS + 1) << c->shift);
    rc = o2n_commit_range(c, pre_at + 16u, 2u * chunk - 32u);
    query(pre_at + chunk, &mi);
    O2N_INFO("lazy memory self-test: o2n_commit_range -> 0x%x, %lu chunks (state 0x%x, perm %u)",
             rc, (unsigned long)c->pre, mi.type, mi.perm);
    if (rc != 0u || c->pre != 2u || !mapped_rw(&mi))
        return false;

    __atomic_store_n(&c->limit, 0u, __ATOMIC_RELEASE);
    rc = o2n_commit_release(c, heap_unmap);
    query(base, &mi);
    O2N_INFO("lazy memory self-test: released -> 0x%x (state 0x%x)", rc, mi.type);
    if (rc != 0u || mi.type != MemType_Unmapped)
        return false;

    uint8_t tmp[64];
    int z = o2n_safe_all_zero((const void *)(uintptr_t)base, 64u);
    int cz = o2n_safe_copy(tmp, (const void *)(uintptr_t)base, 64u);
    g_safe_reads = (z == -1 && cz == -1);
    O2N_INFO("lazy memory self-test: a read of an unmapped page through the safe reader -> %d, "
             "the safe copy -> %d%s",
             z, cz,
             g_safe_reads ? " (as it should)"
                          : "; the zero-page sample and RAM compression are off");
    return true;
}

static bool kmap_window(uint64_t *lo, uint64_t *hi, uint32_t *pages) {
    uint64_t tmin = ~0ull;
    uint64_t tmax = 0u;
    uint32_t n = 0;
    uint64_t a = 0;
    for (int i = 0; i < 65536; i++) {
        MemoryInfo mi;
        if (!query(a, &mi) || mi.size == 0u || mi.addr + mi.size <= a)
            break;
        if ((mi.type & 0xFFu) == MemType_ThreadLocal) {
            if (mi.addr < tmin)
                tmin = mi.addr;
            if (mi.addr + mi.size > tmax)
                tmax = mi.addr + mi.size;
            n++;
        }
        a = mi.addr + mi.size;
    }
    *pages = n;
    if (n == 0u)
        return false;
    *lo = (tmax > KMAP_SIZE) ? (tmax - KMAP_SIZE) : 0u;
    *hi = tmin + KMAP_SIZE;
    return true;
}

static uint32_t tls_inside(uint64_t base, uint64_t size, uint64_t *first) {
    *first = 0u;
    uint32_t n = 0;
    uint64_t end = base + size;
    uint64_t a = base;
    while (a < end) {
        MemoryInfo mi;
        if (!query(a, &mi) || mi.size == 0u || mi.addr + mi.size <= a)
            break;
        if ((mi.type & 0xFFu) == MemType_ThreadLocal) {
            if (*first == 0u)
                *first = mi.addr;
            n++;
        }
        a = mi.addr + mi.size;
    }
    return n;
}

static bool start(uint64_t heap_size, uint32_t chunk_shift, bool aliased) {
    uint64_t sr_total = info(InfoType_SystemResourceSizeTotal);
    uint64_t sr_used = info(InfoType_SystemResourceSizeUsed);
    uint64_t alias = info(InfoType_AliasRegionAddress);
    uint64_t alias_size = info(InfoType_AliasRegionSize);

    O2N_INFO("lazy memory: system resource %lu KiB (%lu used), alias region 0x%lx+0x%lx; "
             "heap %lu MiB in %lu KiB chunks",
             (unsigned long)(sr_total >> 10), (unsigned long)(sr_used >> 10),
             (unsigned long)alias, (unsigned long)alias_size,
             (unsigned long)(heap_size >> 20), (unsigned long)((1ull << chunk_shift) >> 10));

    if (sr_total == 0u) {
        O2N_ERR("lazy memory: the title has no system resource (npdm system_resource_size), "
                "which svcMapPhysicalMemory needs");
        return false;
    }

    uint64_t alias_end = alias + alias_size;
    uint64_t base = (alias_end - O2N_ALIGN_UP(heap_size, HEAP_ALIGN)) & ~(HEAP_ALIGN - 1u);
    uint64_t cap = alias_end - base;
    if (!alias_size || base < alias || cap > alias_size / 2u) {
        O2N_ERR("lazy memory: a %lu MiB heap does not fit the alias region",
                (unsigned long)(heap_size >> 20));
        return false;
    }

    MemoryInfo mi;
    if (!query(base, &mi) || mi.type != MemType_Unmapped || mi.addr + mi.size < alias_end) {
        O2N_ERR("lazy memory: [0x%lx, 0x%lx) is not free (block 0x%lx+0x%lx type 0x%x)",
                (unsigned long)base, (unsigned long)alias_end,
                (unsigned long)mi.addr, (unsigned long)mi.size, mi.type);
        return false;
    }

    uint64_t b = base;
    VirtmemReservation *rg = NULL;
    if (aliased) {
        static uint8_t *stack = NULL;
        if (!stack)
            stack = memalign(16, ENTRY_STACK);

        uint64_t klo = 0, khi = 0;
        uint32_t kpages = 0;
        bool kwin = kmap_window(&klo, &khi, &kpages);

        virtmemLock();
        VirtmemReservation *kr = kwin ? virtmemAddReservation((void *)(uintptr_t)klo, khi - klo) : NULL;
        uint64_t g = (uint64_t)(uintptr_t)virtmemFindCodeMemory(cap + HEAP_ALIGN, 0x10000);
        if (kr)
            virtmemRemoveReservation(kr);
        bool kclear = (kr != NULL && g != 0u);
        if (g == 0u)
            g = (uint64_t)(uintptr_t)virtmemFindCodeMemory(cap + HEAP_ALIGN, 0x10000);
        if (g != 0u)
            g = O2N_ALIGN_UP(g, HEAP_ALIGN);
        if (g != 0u)
            rg = virtmemAddReservation((void *)(uintptr_t)g, cap);
        virtmemUnlock();

        if (kclear) {
            O2N_INFO("lazy memory: the game's heap kept out of 0x%lx..0x%lx, "
                     "where the kernel puts threads' TLS pages (%u found)",
                     (unsigned long)klo, (unsigned long)khi, kpages);
        } else if (g != 0u) {
            O2N_ERR("lazy memory: the game's heap could not be kept away from threads' TLS pages (%s); "
                    "a thread made later may have its TLS inside the heap",
                    kwin ? "no room outside their region" : "no TLS page found");
        }

        if (stack && rg && o2n_heap_alias_setup(g, b, cap)) {
            if (g_o2n_zstack_top == 0u)
                g_o2n_zstack_top = (uint64_t)(uintptr_t)(stack + ENTRY_STACK);
            base = g;
        } else {
            O2N_ERR("lazy memory: no %lu MiB of code address space%s; the heap is not aliased",
                    (unsigned long)(cap >> 20), stack ? "" : " (or no entry stack)");
            if (rg) {
                virtmemLock();
                virtmemRemoveReservation(rg);
                virtmemUnlock();
                rg = NULL;
            }
            aliased = false;
        }
    }

    size_t words = o2n_commit_bitmap_words(cap, chunk_shift);
    uint64_t *bitmap = calloc(words, sizeof(uint64_t));
    if (!o2n_commit_init(&g_o2n_commit, base, cap, chunk_shift, bitmap,
                         aliased ? o2n_heap_map : o2n_commit_svc_map)) {
        O2N_ERR("lazy memory: set-up failed (bitmap of %zu words)", words);
        free(bitmap);
        if (aliased) {
            o2n_heap_alias_off();
            if (rg) {
                virtmemLock();
                virtmemRemoveReservation(rg);
                virtmemUnlock();
            }
        }
        return false;
    }

    if (!self_test(&g_o2n_commit)) {
        __atomic_store_n(&g_o2n_commit.enabled, 0u, __ATOMIC_RELEASE);
        __atomic_store_n(&g_o2n_commit.limit, 0u, __ATOMIC_RELEASE);
        o2n_commit_release(&g_o2n_commit, heap_unmap);
        if (aliased) {
            uint64_t chunk = 1ull << chunk_shift;
            o2n_heap_unmap(g_o2n_commit.base, chunk);
            o2n_commit_svc_unmap(o2n_heap_b(g_o2n_commit.base), chunk);
            g_o2n_commit.bitmap = NULL;
            free(bitmap);
            o2n_heap_alias_off();
            if (rg) {
                virtmemLock();
                virtmemRemoveReservation(rg);
                virtmemUnlock();
            }
            O2N_ERR("lazy memory: self-test failed with the heap aliased; trying without");
            return start(heap_size, chunk_shift, false);
        }
        O2N_ERR("lazy memory: self-test failed; not used");
        return false;
    }

    virtmemLock();
    VirtmemReservation *rb = virtmemAddReservation((void *)(uintptr_t)b, cap);
    virtmemUnlock();
    if (!rb) {
        O2N_ERR("lazy memory: libnx virtmem reservation failed; not used");
        __atomic_store_n(&g_o2n_commit.enabled, 0u, __ATOMIC_RELEASE);
        return false;
    }

    o2n_gate_lazy_setup(base, b, cap, heap_size, alias);
    if (aliased) {
        O2N_INFO("lazy memory: the heap is aliased: the game's heap 0x%lx+0x%lx (code region) "
                 "shows chunks of 0x%lx+0x%lx (alias region) once they are filled",
                 (unsigned long)base, (unsigned long)cap, (unsigned long)b, (unsigned long)cap);
    }

    uint64_t side = b - O2N_SIDE_SIZE;
    if (side > alias && query(side, &mi) && mi.type == MemType_Unmapped && mi.addr + mi.size >= b) {
        virtmemLock();
        VirtmemReservation *rs = virtmemAddReservation((void *)(uintptr_t)side, O2N_SIDE_SIZE);
        virtmemUnlock();
        if (rs) {
            g_o2n_gate.lazy_side = side;
            O2N_INFO("lazy memory: side range 0x%lx+0x%lx kept for the runtime's own mappings",
                     (unsigned long)side, (unsigned long)O2N_SIDE_SIZE);
        }
    }

    if (g_fresh_zero && o2n_reclaim_init()) {
        O2N_INFO("memory reclaim: on; below %u MiB free, all-zero heap pages outside the NVN pools "
                 "are given back (a fresh page reads zero)", 512u);
    } else if (!g_fresh_zero) {
        O2N_INFO("memory reclaim: off (a fresh chunk did not read zero)");
    }

    if (g_o2n_zero_fill.body && g_fresh_zero) {
        __atomic_store_n(&g_o2n_zero_fill.on, 1u, __ATOMIC_RELEASE);
        O2N_INFO("lazy memory: zero fills of %u KiB or more leave never-mapped chunks alone "
                 "(memset hooked; a fresh chunk reads zero)",
                 (unsigned)(O2N_ZERO_FILL_MIN >> 10));
    } else if (g_o2n_zero_fill.body) {
        O2N_INFO("lazy memory: zero fills map what they clear (a fresh chunk did not read zero)");
    }

    O2N_INFO("lazy memory: heap range 0x%lx+0x%lx (%lu MiB) reserved; "
             "the game sees an alias region of 0x%lx bytes",
             (unsigned long)base, (unsigned long)cap,
             (unsigned long)(cap >> 20), (unsigned long)(b - alias));
    o2n_summary_write("Lazy memory ready; the game had not been entered yet. See last.log.");
    return true;
}

static void log_outside(const O2nCommit *c, bool final) {
    static uint64_t last_total = 0;
    uint64_t lazy_lo = c->base;
    uint64_t lazy_hi = c->base + c->cap;
    uint64_t b_lo = o2n_heap_b(lazy_lo);
    uint64_t b_hi = b_lo + c->cap;
    bool aliased = (b_lo != lazy_lo);

    uint64_t by[MEM_STATES] = {0};
    uint64_t other = 0;
    uint64_t total = 0;
    uint64_t a = 0;

    for (int i = 0; i < 8192; i++) {
        MemoryInfo mi;
        if (!query(a, &mi) || mi.size == 0u || mi.addr + mi.size <= a)
            break;
        if (mi.addr >= lazy_lo && mi.addr < lazy_hi) {
            a = lazy_hi;
            continue;
        }
        if (aliased && mi.addr >= b_lo && mi.addr < b_hi) {
            a = b_hi;
            continue;
        }
        uint32_t t = mi.type & 0xFFu;
        if (t != MemType_Unmapped && t != MemType_Io && t != MemType_Reserved) {
            uint64_t n = mi.size;
            uint64_t end = mi.addr + n;
            if (mi.addr < lazy_hi && end > lazy_lo) {
                uint64_t ol = mi.addr > lazy_lo ? mi.addr : lazy_lo;
                uint64_t oh = end < lazy_hi ? end : lazy_hi;
                if (oh > ol)
                    n -= (oh - ol);
            }
            if (t < MEM_STATES)
                by[t] += n;
            else
                other += n;
            total += n;
        }
        a = mi.addr + mi.size;
    }

    uint64_t diff = total > last_total ? (total - last_total) : (last_total - total);
    if (!final && diff < (4ull << 20))
        return;
    last_total = total;

    char buf[256];
    buf[0] = '\0';
    size_t len = 0;
    for (size_t i = 0; i < MEM_STATES; i++) {
        if (by[i] >= (1ull << 20) && len < sizeof(buf)) {
            len += (size_t)snprintf(buf + len, sizeof(buf) - len,
                                    ", %s %lu", k_mem_state[i], (unsigned long)(by[i] >> 20));
        }
    }
    if (other >= (1ull << 20) && len < sizeof(buf)) {
        snprintf(buf + len, sizeof(buf) - len, ", other %lu", (unsigned long)(other >> 20));
    }
    O2N_INFO("memory: outside lazy memory %lu MiB mapped (MiB by state%s; io and reserved not counted)",
             (unsigned long)(total >> 20), buf[0] ? buf : ": none");
}

static unsigned long chunk_tenths(const O2nCommit *c, uint64_t n) {
    return (unsigned long)(((n << c->shift) * 10u) >> 20);
}

static void log_pairs(const O2nCommit *c, const O2nCommitPc *top, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        char pc_buf[48], lr_buf[48];
        o2n_gate_describe(top[i].pc, pc_buf, sizeof(pc_buf));
        o2n_gate_describe(top[i].lr, lr_buf, sizeof(lr_buf));
        unsigned long t = chunk_tenths(c, top[i].count);
        O2N_INFO("  %s (lr %s): %lu (%lu.%lu MiB)",
                 pc_buf, lr_buf, (unsigned long)top[i].count, t / 10u, t % 10u);
    }
}

bool o2n_commit_safe_reads(void) {
    return g_safe_reads;
}

bool o2n_commit_start(uint64_t heap_size, uint32_t chunk_shift, bool aliased) {
    return start(heap_size, chunk_shift, aliased);
}

void o2n_commit_log_status(bool final) {
    static uint32_t s_n = 0;
    static uint64_t s_met = 0;
    if (!g_o2n_gate.lazy)
        return;
    const O2nCommit *c = &g_o2n_commit;
    uint64_t used = info(InfoType_UsedMemorySize);
    uint64_t total = info(InfoType_TotalMemorySize);
    uint64_t sr_used = info(InfoType_SystemResourceSizeUsed);
    uint64_t sr_total = info(InfoType_SystemResourceSizeTotal);
    O2N_INFO("lazy memory: %lu MiB mapped (%lu chunks: %lu faults, %lu pre, %lu repeats, limit %lu MiB); "
             "system resource %lu/%lu KiB; process %lu/%lu MiB",
             (unsigned long)(o2n_commit_bytes(c) >> 20),
             (unsigned long)c->chunks, (unsigned long)c->faults,
             (unsigned long)c->pre, (unsigned long)c->repeats,
             (unsigned long)(__atomic_load_n(&c->limit, __ATOMIC_RELAXED) >> 20),
             (unsigned long)(sr_used >> 10), (unsigned long)(sr_total >> 10),
             (unsigned long)(used >> 20), (unsigned long)(total >> 20));

    if (o2n_heap_alias_on()) {
        const O2nHeapAliasStat *h = &g_o2n_heap_stat;
        O2N_INFO("lazy memory alias: shown %lu (pieced %lu), taken %lu (pieced %lu), fails %u (rc 0x%x)",
                 (unsigned long)h->shown, (unsigned long)h->pieced,
                 (unsigned long)h->taken, (unsigned long)h->taken_pieced,
                 h->fails, h->fail_rc);
        uint64_t first = 0;
        uint32_t n = tls_inside(c->base, c->cap, &first);
        uint64_t met = __atomic_load_n(&h->tls_pages, __ATOMIC_RELAXED);
        if (n > s_n || met > s_met) {
            s_n = n;
            s_met = met;
            O2N_ERR("lazy memory alias: %u TLS pages inside heap (first 0x%lx), %lu met on fault (first 0x%lx)",
                    n, (unsigned long)first, (unsigned long)met,
                    (unsigned long)__atomic_load_n(&h->tls_first, __ATOMIC_RELAXED));
        }
    }

    const O2nPinStat *ps = &g_o2n_pin_stat;
    if (ps->faults || ps->refused || ps->gave_up) {
        O2N_INFO("pin faults: %lu helper-mapped (longest %lu us), %lu unhandled, last far 0x%lx",
                 (unsigned long)ps->faults, (unsigned long)(ps->longest_ns / 1000u),
                 (unsigned long)(ps->refused + ps->gave_up),
                 (unsigned long)ps->last_far);
    }

    log_outside(c, final);

    uint64_t skipped = __atomic_load_n(&g_o2n_zero_fill.skipped, __ATOMIC_RELAXED);
    uint64_t dropped = __atomic_load_n(&c->dropped, __ATOMIC_RELAXED);
    if (skipped || dropped) {
        O2N_INFO("lazy memory: zero-fill skipped %lu MiB, reclaim gave back %lu MiB",
                 (unsigned long)(skipped >> 20), (unsigned long)(dropped >> 20));
    }

    uint64_t waits = __atomic_load_n(&c->oom_waits, __ATOMIC_RELAXED);
    if (waits) {
        uint64_t woken = __atomic_load_n(&g_o2n_oom_woken, __ATOMIC_RELAXED);
        if (woken > waits)
            woken = waits;
        O2N_INFO("lazy memory OOM waits: %lu total (%lu full %lu ms, %lu woken)",
                 (unsigned long)waits, (unsigned long)(waits - woken),
                 (unsigned long)(O2N_COMMIT_OOM_WAIT_NS / 1000000ull),
                 (unsigned long)woken);
    }

    if (c->fail_count) {
        O2N_ERR("lazy memory: %lu map failures (last addr 0x%lx, rc 0x%x)",
                (unsigned long)c->fail_count, (unsigned long)c->fail_addr, c->fail_rc);
    }
    if (c->gave_up) {
        O2N_ERR("lazy memory: gave up on %lu repeating faults on mapped chunks",
                (unsigned long)c->gave_up);
    }

    if (!final) {
        O2nCommitPc win[LAZY_WINDOW_SHOWN];
        uint64_t other = 0;
        uint32_t n = o2n_commit_window_pcs(c, win, LAZY_WINDOW_SHOWN, &other);
        uint64_t sum = other;
        for (uint32_t i = 0; i < n; i++)
            sum += win[i].count;
        if ((sum << c->shift) >= LAZY_WINDOW_MIN) {
            unsigned long tot = chunk_tenths(c, sum);
            unsigned long oth = chunk_tenths(c, other);
            O2N_INFO("lazy memory window: %lu.%lu MiB (%lu.%lu MiB other):",
                     tot / 10u, tot % 10u, oth / 10u, oth % 10u);
            log_pairs(c, win, n);
        }
        return;
    }

    O2nCommitPc top[12];
    uint64_t other = 0;
    uint32_t n = o2n_commit_top_pcs(c, top, 12u, &other);
    if (n > 0u)
        O2N_INFO("lazy memory top fault sites:");
    log_pairs(c, top, n);
    if (other > 0u)
        O2N_INFO("  other pairs: %lu", (unsigned long)other);
}

void o2n_commit_set_oom_wake(bool on) {
    g_o2n_oom_wake = on ? 1u : 0u;
}

bool o2n_commit_oom_wake(void) {
    return g_o2n_oom_wake != 0u;
}

bool o2n_commit_oom_wait(O2nCommit *c) {
    uint32_t g = __atomic_load_n(&c->oom_gen, __ATOMIC_ACQUIRE);
    __atomic_store_n(&c->oom_want, 1u, __ATOMIC_RELEASE);
    __atomic_fetch_add(&c->oom_waits, 1u, __ATOMIC_SEQ_CST);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (g_o2n_oom_wake)
        svcSignalToAddress(&c->oom_want, SignalType_Signal, 0, 1);
    Result rc = svcWaitForAddress(&c->oom_gen, ArbitrationType_WaitIfEqual,
                                  (s32)g, (s64)O2N_COMMIT_OOM_WAIT_NS);
    if (rc == 0 || rc == (Result)O2N_COMMIT_RC_ARB_CHANGED) {
        __atomic_fetch_add(&g_o2n_oom_woken, 1u, __ATOMIC_RELAXED);
        return false;
    }
    return true;
}

void o2n_commit_oom_freed(O2nCommit *c) {
    if (!g_o2n_oom_wake)
        return;
    __atomic_fetch_add(&c->oom_gen, 1u, __ATOMIC_SEQ_CST);
    uint64_t w = __atomic_load_n(&c->oom_waits, __ATOMIC_SEQ_CST);
    if (w == __atomic_load_n(&g_oom_signalled, __ATOMIC_RELAXED))
        return;
    __atomic_store_n(&g_oom_signalled, w, __ATOMIC_RELAXED);
    svcSignalToAddress(&c->oom_gen, SignalType_Signal, 0, -1);
}
