/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "o2n/boot.h"
#include "o2n/commit.h"
#include "o2n/commit_boot.h"
#include "o2n/gate.h"
#include "o2n/loader.h"
#include "o2n/log.h"
#include "o2n/zalias_probe.h"

#define ZP_PAGE          0x1000ull
#define ZP_HAMMER_CYCLES 2000u
#define ZP_TIMING_CHUNKS 32u
#define ZP_SPAN_CHUNKS   1024u

typedef struct {
    uint64_t g;
    uint32_t pages;
    volatile uint32_t cycle;
    volatile uint32_t stop;
    uint64_t reads;
    uint64_t faults;
    uint64_t zeros;
    uint64_t torn;
    uint64_t older;
    uint64_t newer;
    uint64_t first_bad;
} Hammer;

static Hammer g_h;
static uint64_t g_gpu_g, g_gpu_b, g_gpu_chunk;
static VirtmemReservation *g_gpu_rg, *g_gpu_rb;

static uint64_t pattern(uint32_t cycle, uint32_t page) {
    return 0x5A00000000000000ull | ((uint64_t)cycle << 16) | page;
}

static void reader_main(void *arg) {
    (void)arg;
    while (!__atomic_load_n(&g_h.stop, __ATOMIC_ACQUIRE)) {
        for (uint32_t p = 0; p < g_h.pages; p++) {
            uint32_t before = __atomic_load_n(&g_h.cycle, __ATOMIC_ACQUIRE);
            _Alignas(16) uint64_t buf[2] = { 0, 0 };
            int r = o2n_safe_copy(buf, (const void *)(uintptr_t)(g_h.g + p * ZP_PAGE + ZP_PAGE - 16u), 16u);
            uint32_t after = __atomic_load_n(&g_h.cycle, __ATOMIC_ACQUIRE);
            g_h.reads++;
            if (r < 0) {
                g_h.faults++;
                continue;
            }
            uint64_t w = buf[0];
            bool bad = false;
            if (!w && !buf[1]) {
                g_h.zeros++;
                bad = true;
            } else if (buf[1] != w || (w >> 56) != 0x5Aull || (w & 0xFFFFu) != p) {
                g_h.torn++;
                bad = true;
            } else {
                uint32_t c = (uint32_t)(w >> 16);
                if (c < before) { g_h.older++; bad = true; }
                else if (c > after) { g_h.newer++; bad = true; }
            }
            if (bad && !g_h.first_bad) g_h.first_bad = w ? w : 1ull;
        }
    }
}

static bool reader_start(Thread *t) {
    int other = (svcGetCurrentProcessorNumber() == 0) ? 1 : 0;
    Result rc = threadCreate(t, reader_main, NULL, NULL, 0x4000u, 0x2c, other);
    if (R_FAILED(rc)) {
        O2N_ERR("zalias probe: reader thread: 0x%x", rc);
        return false;
    }
    rc = threadStart(t);
    if (R_FAILED(rc)) {
        O2N_ERR("zalias probe: reader thread start: 0x%x", rc);
        threadClose(t);
        return false;
    }
    return true;
}

static void reader_stop(Thread *t) {
    __atomic_store_n(&g_h.stop, 1u, __ATOMIC_RELEASE);
    threadWaitForExit(t);
    threadClose(t);
}

static void reader_log(const char *what) {
    O2N_INFO("zalias probe %s reader: %lu reads, %lu faulted, %lu zero, %lu torn, %lu older, %lu newer (first bad 0x%lx)",
             what, (unsigned long)g_h.reads, (unsigned long)g_h.faults,
             (unsigned long)g_h.zeros, (unsigned long)g_h.torn,
             (unsigned long)g_h.older, (unsigned long)g_h.newer,
             (unsigned long)g_h.first_bad);
}

static void fill_chunk(uint64_t at, uint64_t size, uint32_t cycle) {
    uint32_t pages = (uint32_t)(size / ZP_PAGE);
    for (uint32_t p = 0; p < pages; p++) {
        volatile uint64_t *dst = (volatile uint64_t *)(uintptr_t)(at + p * ZP_PAGE + ZP_PAGE - 16u);
        uint64_t w = pattern(cycle, p);
        dst[0] = w;
        dst[1] = w;
    }
}

static uint64_t res_used(void) {
    u64 v = 0;
    svcGetInfo(&v, InfoType_SystemResourceSizeUsed, CUR_PROCESS_HANDLE, 0);
    return v;
}

static uint32_t show(Handle self, uint64_t g, uint64_t b, uint64_t size) {
    uint32_t rc = svcMapProcessCodeMemory(self, g, b, size);
    if (rc) return rc;
    rc = svcSetProcessMemoryPermission(self, g, size, Perm_Rw);
    if (rc) svcUnmapProcessCodeMemory(self, g, b, size);
    return rc;
}

static uint32_t make(Handle self, uint64_t g, uint64_t b, uint64_t size) {
    uint32_t rc = o2n_commit_svc_map(b, size);
    if (rc) return rc;
    rc = show(self, g, b, size);
    if (rc) o2n_commit_svc_unmap(b, size);
    return rc;
}

static void unmake(Handle self, uint64_t g, uint64_t b, uint64_t size) {
    svcUnmapProcessCodeMemory(self, g, b, size);
    o2n_commit_svc_unmap(b, size);
}

static bool probe_hammer(Handle self, uint64_t g, uint64_t b, uint64_t chunk) {
    memset(&g_h, 0, sizeof(g_h));
    g_h.g = g;
    g_h.pages = (uint32_t)(chunk / ZP_PAGE);
    Thread t;
    if (!reader_start(&t)) return false;

    uint64_t t0 = armGetSystemTick();
    uint32_t rc = 0u, step = 0u, cycles = 0u;
    for (uint32_t k = 1u; k <= ZP_HAMMER_CYCLES && !rc; k++) {
        if (k > 1u) {
            step = 1u; rc = svcUnmapProcessCodeMemory(self, g, b, chunk);
            if (rc) break;
            step = 2u; rc = o2n_commit_svc_unmap(b, chunk);
            if (rc) break;
        }
        __atomic_store_n(&g_h.cycle, k, __ATOMIC_RELEASE);
        step = 3u; rc = o2n_commit_svc_map(b, chunk);
        if (rc) break;
        fill_chunk(b, chunk, k);
        step = 4u; rc = show(self, g, b, chunk);
        if (rc) {
            o2n_commit_svc_unmap(b, chunk);
            break;
        }
        cycles = k;
    }
    uint64_t ns = armTicksToNs(armGetSystemTick() - t0);
    reader_stop(&t);
    if (cycles && !rc) unmake(self, g, b, chunk);

    bool pass = !rc && cycles == ZP_HAMMER_CYCLES &&
                !g_h.zeros && !g_h.torn && !g_h.older && !g_h.newer &&
                g_h.reads > g_h.faults;
    unsigned long us_each = cycles ? (unsigned long)(ns / 1000ull / cycles) : 0ul;
    O2N_INFO("zalias probe 1 (alias path under a reader): %s: %u cycles, %lu us each%s",
             pass ? "PASS" : "FAIL", cycles, us_each, rc ? "; stopped by an SVC error" : "");
    reader_log("1");
    if (rc)
        O2N_ERR("zalias probe 1: step %u (1 unalias, 2 unmap, 3 map, 4 alias + read-write) -> 0x%x",
                step, rc);
    return pass;
}

static void probe_control(uint64_t b, uint64_t chunk) {
    static _Alignas(16) uint8_t page[ZP_PAGE];
    memset(&g_h, 0, sizeof(g_h));
    g_h.g = b;
    g_h.pages = (uint32_t)(chunk / ZP_PAGE);
    Thread t;
    if (!reader_start(&t)) return;

    uint32_t rc = 0u, cycles = 0u;
    for (uint32_t k = 1u; k <= ZP_HAMMER_CYCLES && !rc; k++) {
        if (k > 1u) {
            rc = o2n_commit_svc_unmap(b, chunk);
            if (rc) break;
        }
        __atomic_store_n(&g_h.cycle, k, __ATOMIC_RELEASE);
        for (uint32_t p = 0; p < g_h.pages; p++) {
            uint64_t w = pattern(k, p);
            uint64_t *dst = (uint64_t *)(page + ZP_PAGE - 16u);
            dst[0] = w; dst[1] = w;
            rc = o2n_commit_svc_map(b + p * ZP_PAGE, ZP_PAGE);
            if (rc) {
                o2n_commit_svc_unmap(b, chunk);
                break;
            }
            memcpy((void *)(uintptr_t)(b + p * ZP_PAGE), page, ZP_PAGE);
        }
        if (!rc) cycles = k;
    }
    reader_stop(&t);
    if (cycles && !rc) o2n_commit_svc_unmap(b, chunk);

    O2N_INFO("zalias probe 2 (today's path under the same reader, must see zeros): %s: %u cycles%s",
             g_h.zeros ? "PASS (the gap shows)" : "NOT SEEN (probe 1 proves less)",
             cycles, rc ? "; stopped by an SVC error" : "");
    reader_log("2");
}

static void probe_ipc(uint64_t g) {
    char path[O2N_PATH_MAX];
    snprintf(path, sizeof(path), "%s/zalias-probe.tmp", o2n_log_dir());
    static uint8_t want[ZP_PAGE];
    for (size_t i = 0; i < ZP_PAGE; i++) want[i] = (uint8_t)(i * 7u + 3u);
    size_t wr = 0, rd = 0;
    FILE *f = fopen(path, "wb");
    if (f) { wr = fwrite(want, 1u, ZP_PAGE, f); fclose(f); }
    memset((void *)(uintptr_t)g, 0, ZP_PAGE);
    f = fopen(path, "rb");
    if (f) {
        setvbuf(f, NULL, _IONBF, 0);
        rd = fread((void *)(uintptr_t)g, 1u, ZP_PAGE, f);
        fclose(f);
    }
    remove(path);
    bool same = (wr == ZP_PAGE && rd == ZP_PAGE && memcmp((const void *)(uintptr_t)g, want, ZP_PAGE) == 0);
    O2N_INFO("zalias probe 3 (an aliased chunk): a file read into it: %s (wrote %zu, read %zu)",
             same ? "the data" : "FAILS", wr, rd);
}

static void probe_state(Handle self, uint64_t g, uint64_t b, uint64_t chunk) {
    uint32_t rc = make(self, g, b, chunk);
    if (rc) {
        O2N_ERR("zalias probe 3: map or alias 0x%x", rc);
        return;
    }
    fill_chunk(b, chunk, 7u);
    MemoryInfo mi, mb;
    u32 pi = 0;
    memset(&mi, 0, sizeof(mi));
    memset(&mb, 0, sizeof(mb));
    svcQueryMemory(&mi, &pi, g);
    svcQueryMemory(&mb, &pi, b);
    O2N_INFO("zalias probe 3 (an aliased chunk): state 0x%x perm %u attr 0x%x; B state 0x%x perm %u attr 0x%x",
             mi.type, mi.perm, mi.attr, mb.type, mb.perm, mb.attr);

    uint32_t pn = svcSetMemoryPermission((void *)(uintptr_t)g, chunk, Perm_None);
    uint64_t tmp = 0;
    bool rn_ok = o2n_safe_copy(&tmp, (const void *)(uintptr_t)(g + ZP_PAGE - 16u), 8u) < 0;
    uint32_t pr = svcSetMemoryPermission((void *)(uintptr_t)g, chunk, Perm_R);
    bool rr_ok = o2n_safe_copy(&tmp, (const void *)(uintptr_t)(g + ZP_PAGE - 16u), 8u) == 0 &&
                 tmp == pattern(7u, 0u);
    uint32_t pw = svcSetMemoryPermission((void *)(uintptr_t)g, chunk, Perm_Rw);
    *(volatile uint32_t *)(uintptr_t)g = 0x1234u;
    bool rw_ok = (*(volatile uint32_t *)(uintptr_t)g == 0x1234u);
    O2N_INFO("zalias probe 3 (an aliased chunk): permission none -> 0x%x (a read %s), read -> 0x%x (a read %s), read-write -> 0x%x (a write %s)",
             pn, rn_ok ? "faults" : "did not fault",
             pr, rr_ok ? "matches" : "wrong",
             pw, rw_ok ? "works" : "failed");

    uint32_t ua = svcSetMemoryAttribute((void *)(uintptr_t)g, chunk, 8u, 8u);
    uint32_t ub = ua ? ua : svcSetMemoryAttribute((void *)(uintptr_t)g, chunk, 8u, 0u);

    virtmemLock();
    void *st = virtmemFindStack(chunk, 0x4000u);
    uint32_t sm = st ? svcMapMemory(st, (void *)(uintptr_t)g, chunk) : 0xFFFFu;
    bool st_ok = false;
    uint32_t su = 0u;
    if (!sm && st) {
        *(volatile uint32_t *)st = 0xABCDu;
        su = svcUnmapMemory(st, (void *)(uintptr_t)g, chunk);
        st_ok = (*(volatile uint32_t *)(uintptr_t)g == 0xABCDu);
    }
    virtmemUnlock();

    Handle tm = 0;
    uint32_t tc = svcCreateTransferMemory(&tm, (void *)(uintptr_t)g, chunk, Perm_None);
    uint32_t tclose = tc ? tc : svcCloseHandle(tm);
    O2N_INFO("zalias probe 3 (an aliased chunk): uncached -> 0x%x, back -> 0x%x; stack alias -> 0x%x (%s), unmap 0x%x; transfer memory -> 0x%x, close 0x%x",
             ua, ub, sm, st_ok ? "works" : "failed", su, tc, tclose);

    probe_ipc(g);

    uint64_t mid = chunk / 2u;
    uint32_t up = svcUnmapProcessCodeMemory(self, g + mid, b + mid, ZP_PAGE);
    memset(&mi, 0, sizeof(mi));
    svcQueryMemory(&mi, &pi, g + mid);
    bool mr_ok = o2n_safe_copy(&tmp, (const void *)(uintptr_t)(g + mid), 8u) < 0;
    uint32_t rp = up ? up : show(self, g + mid, b + mid, ZP_PAGE);
    bool rp_ok = !rp && o2n_safe_copy(&tmp, (const void *)(uintptr_t)(g + mid + ZP_PAGE - 16u), 8u) == 0 &&
                 tmp == pattern(7u, (uint32_t)(mid / ZP_PAGE));
    uint32_t ro1 = svcSetMemoryPermission((void *)(uintptr_t)(g + ZP_PAGE), ZP_PAGE, Perm_R);
    uint32_t ro2 = svcSetMemoryPermission((void *)(uintptr_t)(g + ZP_PAGE), ZP_PAGE, Perm_Rw);
    O2N_INFO("zalias probe 3 (single pages): unalias one page -> 0x%x (then state 0x%x, a read %s), alias it again -> 0x%x (%s); one page read-only -> 0x%x, back 0x%x",
             up, mi.type, mr_ok ? "faults" : "did not fault",
             rp, rp_ok ? "matches" : "wrong", ro1, ro2);

    svcSetMemoryPermission((void *)(uintptr_t)g, chunk, Perm_Rw);
    uint32_t u1 = svcUnmapProcessCodeMemory(self, g, b, chunk);
    if (u1) {
        u1 = svcUnmapProcessCodeMemory(self, g, b, mid);
        uint32_t u1b = svcUnmapProcessCodeMemory(self, g + mid + ZP_PAGE, b + mid + ZP_PAGE,
                                                 chunk - mid - ZP_PAGE);
        if (!u1) u1 = u1b;
    }
    uint32_t u2 = o2n_commit_svc_unmap(b, chunk);
    if (u1 || u2)
        O2N_ERR("zalias probe 3: unalias 0x%x, unmap 0x%x", u1, u2);
}

static void probe_timing(Handle self, uint64_t g, uint64_t b, uint64_t chunk) {
    uint64_t t0 = armGetSystemTick();
    uint32_t n = 0;
    for (; n < ZP_TIMING_CHUNKS; n++) {
        if (make(self, g + n * chunk, b + n * chunk, chunk)) break;
    }
    uint64_t ns = armTicksToNs(armGetSystemTick() - t0);
    unsigned long us = (unsigned long)(ns / 1000ull);
    unsigned long each = n ? (unsigned long)(us / n) : 0ul;

    static _Alignas(16) uint8_t data[65536];
    uint32_t rrc = 0u;
    unsigned long rus = 0ul;
    uint32_t first = 0u;
    if (n > 0u && chunk <= sizeof(data)) {
        memset(data, 0x3C, (size_t)chunk);
        unmake(self, g, b, chunk);
        uint64_t r0 = armGetSystemTick();
        rrc = o2n_commit_svc_map(b, chunk);
        if (!rrc) {
            memcpy((void *)(uintptr_t)b, data, (size_t)chunk);
            rrc = show(self, g, b, chunk);
            if (rrc) o2n_commit_svc_unmap(b, chunk);
        }
        rus = (unsigned long)(armTicksToNs(armGetSystemTick() - r0) / 1000ull);
        first = rrc ? 1u : 0u;
    }
    O2N_INFO("zalias probe 4 (timings): %u fresh chunks aliased in %lu us (%lu us each, 3 SVCs); one restore (map, 64 KiB copy, alias) %lu us%s",
             n, us, each, rus, rrc ? " (failed)" : "");
    for (uint32_t i = first; i < n; i++)
        unmake(self, g + i * chunk, b + i * chunk, chunk);
}

static void probe_resource(Handle self, uint64_t g, uint64_t b, uint64_t chunk,
                           uint32_t step, const char *layout) {
    uint64_t before = res_used();
    uint32_t rc = 0u, n = 0u, i = 0u;
    for (; i < ZP_SPAN_CHUNKS; i += step) {
        rc = make(self, g + i * chunk, b + i * chunk, chunk);
        if (rc) break;
        n++;
    }
    uint64_t after = res_used();
    u64 total = 0;
    svcGetInfo(&total, InfoType_SystemResourceSizeTotal, CUR_PROCESS_HANDLE, 0);
    uint64_t diff = after > before ? (after - before) : 0ull;
    O2N_INFO("zalias probe 5 (system resource, %s): %u chunks aliased: %lu KiB more used (%lu bytes a chunk), %lu of %lu KiB used%s",
             layout, n, (unsigned long)(diff >> 10),
             n ? (unsigned long)(diff / n) : 0ul,
             (unsigned long)(after >> 10), (unsigned long)(total >> 10),
             rc ? "; stopped" : "");
    if (rc) O2N_ERR("zalias probe 5: chunk %u -> 0x%x", i, rc);
    for (uint32_t k = 0; k < n; k++)
        unmake(self, g + (uint64_t)(k * step) * chunk, b + (uint64_t)(k * step) * chunk, chunk);
    O2N_INFO("zalias probe 5: after the clean-up %lu KiB used", (unsigned long)(res_used() >> 10));
}

void o2n_zalias_probe(void) {
    uint64_t chunk = 1ull << g_o2n_commit.shift;
    uint64_t span = ZP_SPAN_CHUNKS * chunk;
    uint32_t src = 0u;
    Handle self = o2n_loader_self(&src);
    if (!self || !g_o2n_commit.base) {
        O2N_ERR("zalias probe: not run (%s)", !self ? "no process handle" : "no lazy memory");
        return;
    }
    uint64_t top = g_o2n_gate.lazy_side ? g_o2n_gate.lazy_side : g_o2n_gate.lazy_b;
    uint64_t b = (top - span - (16ull << 20)) & ~(chunk - 1ull);
    MemoryInfo mi;
    u32 pi = 0;
    memset(&mi, 0, sizeof(mi));
    svcQueryMemory(&mi, &pi, b);

    virtmemLock();
    uint64_t g = (uint64_t)(uintptr_t)virtmemFindCodeMemory((size_t)span, 0x10000u);
    VirtmemReservation *rg = g ? virtmemAddReservation((void *)(uintptr_t)g, (size_t)span) : NULL;
    bool b_free = (mi.type == MemType_Unmapped && mi.addr + mi.size >= b + span);
    VirtmemReservation *rb = b_free ? virtmemAddReservation((void *)(uintptr_t)b, (size_t)span) : NULL;
    virtmemUnlock();

    O2N_INFO("zalias probe: B 0x%lx, G 0x%lx, %lu MiB each, chunk %lu KiB (if the log ends in a probe, that probe stopped the boot)",
             (unsigned long)b, (unsigned long)g,
             (unsigned long)(span >> 20), (unsigned long)(chunk >> 10));
    o2n_logfile_pump();
    o2n_summary_write("Stopped in the zalias probe (game.ini zalias_probe). See last.log.");

    bool hammer = false;
    if (rg && rb) {
        hammer = probe_hammer(self, g, b, chunk); o2n_logfile_pump();
        probe_control(b, chunk); o2n_logfile_pump();
        probe_state(self, g, b, chunk); o2n_logfile_pump();
        probe_timing(self, g, b, chunk); o2n_logfile_pump();
        probe_resource(self, g, b, chunk, 1u, "side by side"); o2n_logfile_pump();
        probe_resource(self, g, b, chunk, 2u, "every other chunk"); o2n_logfile_pump();
    } else {
        O2N_ERR("zalias probe: not run (%s)",
                !g ? "no free code address space" : (!b_free ? "B is not free" : "no reservation"));
    }

    virtmemLock();
    if (rg) virtmemRemoveReservation(rg);
    if (rb) virtmemRemoveReservation(rb);
    if (rg && rb && hammer) {
        g_gpu_rg = virtmemAddReservation((void *)(uintptr_t)g, (size_t)chunk);
        g_gpu_rb = virtmemAddReservation((void *)(uintptr_t)b, (size_t)chunk);
        if (g_gpu_rg && g_gpu_rb) {
            g_gpu_g = g;
            g_gpu_b = b;
            g_gpu_chunk = chunk;
        }
    }
    virtmemUnlock();

    if (!g_gpu_chunk)
        O2N_INFO("zalias probe 6 (GPU): not run (%s)",
                 hammer ? "no reservation" : "probe 1 did not pass");
    o2n_summary_write("Lazy memory ready; the game had not been entered yet. See last.log.");
    o2n_logfile_pump();
}

void o2n_zalias_probe_gpu(DkDevice dev) {
    uint64_t g = g_gpu_g, b = g_gpu_b, chunk = g_gpu_chunk;
    if (!chunk || !dev) return;
    g_gpu_chunk = 0u;

    uint32_t src = 0u;
    Handle self = o2n_loader_self(&src);
    uint32_t rc = self ? make(self, g, b, chunk) : 0xFFFFu;
    bool out_ok = false, in_ok = false;
    const char *bad = NULL;

    if (rc) {
        O2N_INFO("zalias probe 6 (GPU): the alias failed: 0x%x", rc);
    } else {
        uint64_t half = chunk / 2u;
        uint64_t *gp = (uint64_t *)(uintptr_t)g;
        for (uint64_t i = 0; i < half / 8u; i++) gp[i] = 0x6A00000000000000ull | i;
        memset((uint8_t *)(uintptr_t)g + half, 0, (size_t)half);
        armDCacheFlush((void *)(uintptr_t)g, (size_t)chunk);

        DkMemBlockMaker mm;
        dkMemBlockMakerDefaults(&mm, dev, (uint32_t)chunk);
        mm.flags = DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached;
        mm.storage = (void *)(uintptr_t)g;
        DkMemBlock gb = dkMemBlockCreate(&mm);

        dkMemBlockMakerDefaults(&mm, dev, (uint32_t)chunk);
        DkMemBlock own = dkMemBlockCreate(&mm);

        dkMemBlockMakerDefaults(&mm, dev, 0x10000u);
        DkMemBlock cmd = dkMemBlockCreate(&mm);

        DkCmdBuf cb = NULL;
        DkQueue q = NULL;
        if (gb && own && cmd) {
            DkCmdBufMaker cbm;
            dkCmdBufMakerDefaults(&cbm, dev);
            cb = dkCmdBufCreate(&cbm);
            if (cb) {
                DkQueueMaker qm;
                dkQueueMakerDefaults(&qm, dev);
                qm.flags = DkQueueFlags_Graphics | DkQueueFlags_Compute | DkQueueFlags_DisableZcull;
                q = dkQueueCreate(&qm);
            }
        }
        bad = !gb ? "no memory block over it" : (!q ? "no deko3d queue or buffers" : NULL);
        if (q) {
            uint64_t *op = (uint64_t *)dkMemBlockGetCpuAddr(own);
            memset(op, 0, (size_t)half);
            for (uint64_t i = 0; i < half / 8u; i++) op[half / 8u + i] = 0x6B00000000000000ull | i;
            DkGpuAddr ga = dkMemBlockGetGpuAddr(gb);
            DkGpuAddr oa = dkMemBlockGetGpuAddr(own);
            dkCmdBufAddMemory(cb, cmd, 0, 0x10000u);
            dkCmdBufCopyBuffer(cb, ga, oa, (uint32_t)half);
            dkCmdBufCopyBuffer(cb, oa + half, ga + half, (uint32_t)half);
            dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_L2Cache);
            DkCmdList list = dkCmdBufFinishList(cb);
            dkQueueSubmitCommands(q, list);
            dkQueueWaitIdle(q);
            armDCacheFlush((void *)(uintptr_t)g, (size_t)chunk);
            out_ok = true;
            in_ok = true;
            for (uint64_t i = 0; i < half / 8u; i++) {
                if (op[i] != (0x6A00000000000000ull | i)) out_ok = false;
                if (gp[half / 8u + i] != (0x6B00000000000000ull | i)) in_ok = false;
            }
        }
        if (q) dkQueueDestroy(q);
        if (cb) dkCmdBufDestroy(cb);
        if (cmd) dkMemBlockDestroy(cmd);
        if (own) dkMemBlockDestroy(own);
        if (gb) dkMemBlockDestroy(gb);
        unmake(self, g, b, chunk);
        O2N_INFO("zalias probe 6 (GPU, an aliased chunk as a deko3d memory block): %s; the GPU reads it: %s, writes it: %s",
                 bad ? bad : "made", out_ok ? "yes" : "NO", in_ok ? "yes" : "NO");
    }

    virtmemLock();
    if (g_gpu_rg) virtmemRemoveReservation(g_gpu_rg);
    if (g_gpu_rb) virtmemRemoveReservation(g_gpu_rb);
    g_gpu_rg = NULL;
    g_gpu_rb = NULL;
    virtmemUnlock();
}
