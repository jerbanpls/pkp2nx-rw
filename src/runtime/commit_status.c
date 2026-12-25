/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Lazy memory's lines in the status log, and the look at the address space
   that they and the set-up need. */

#include <stdio.h>
#include <string.h>

#include "commit_priv.h"
#include "o2n/commit_boot.h"
#include "o2n/gate.h"
#include "o2n/heapalias.h"
#include "o2n/log.h"
#include "o2n/pinfault.h"
#include "o2n/zerofill.h"

#define MIB(bytes) LU((bytes) >> 20)

/* --- the address space ----------------------------------------------------------- */

uint64_t o2n_mem_info(uint32_t id)
{
    u64 value = 0;
    return R_SUCCEEDED(svcGetInfo(&value, id, CUR_PROCESS_HANDLE, 0)) ? value : 0;
}

bool o2n_mem_query(uint64_t addr, MemoryInfo *mi)
{
    u32 page;
    if (R_SUCCEEDED(svcQueryMemory(mi, &page, addr))) {
        return true;
    }
    memset(mi, 0, sizeof(*mi));
    return false;
}

bool o2n_mem_next(O2nMemWalk *walk)
{
    const uint64_t at = walk->at;
    if (at == UINT64_MAX || !o2n_mem_query(at, &walk->block) || !walk->block.size) {
        return false;
    }
    const uint64_t end = walk->block.addr + walk->block.size;
    walk->at = end > at ? end : UINT64_MAX; /* the last block ends at 2^64 */
    return true;
}

O2nMemLook o2n_mem_look(uint64_t addr, uint64_t end)
{
    O2nMemLook look;
    look.free = o2n_mem_query(addr, &look.block) && look.block.type == MemType_Unmapped &&
                look.block.addr + look.block.size >= end;
    return look;
}

VirtmemReservation *o2n_mem_reserve(uint64_t addr, uint64_t size)
{
    virtmemLock();
    VirtmemReservation *kept = virtmemAddReservation((void *)(uintptr_t)addr, size);
    virtmemUnlock();
    return kept;
}

/* --- memory outside the heap ------------------------------------------------------- */

/* By the low byte of svcQueryMemory's type. */
static const char *const k_states[] = {
    [0x00] = "unmapped",     [0x01] = "io",          [0x02] = "static",
    [0x03] = "code",         [0x04] = "code data",   [0x05] = "heap",
    [0x06] = "shared",       [0x07] = "alias",       [0x08] = "module code",
    [0x09] = "module data",  [0x0a] = "ipc0",        [0x0b] = "stack",
    [0x0c] = "tls",          [0x0d] = "transfer (isolated)", [0x0e] = "transfer",
    [0x0f] = "process",      [0x10] = "reserved",    [0x11] = "ipc1",
    [0x12] = "ipc3",         [0x13] = "kernel stack", [0x14] = "code ro",
    [0x15] = "code rw",      [0x16] = "coverage",    [0x17] = "insecure",
};
#define STATES (sizeof(k_states) / sizeof(k_states[0]))

/* The part of [from, to) inside [lo, lo + size). */
static uint64_t overlap(uint64_t from, uint64_t to, uint64_t lo, uint64_t size)
{
    from = from > lo ? from : lo;
    to = to < lo + size ? to : lo + size;
    return from < to ? to - from : 0;
}

/* Logged when the total moved by 4 MiB since it was last, and at the end. */
static void log_outside(const O2nCommit *c, bool final)
{
    static uint64_t logged;
    uint64_t bytes[STATES + 1] = {0}; /* the last: states without a name here */
    uint64_t total = 0;
    const uint64_t heap = c->base, behind = o2n_heap_b(heap); /* the same if it is not aliased */
    O2nMemWalk map = {0};
    for (int blocks = 0; blocks < 8192; blocks++) {
        /* Each chunk of the heap can be a block: both ranges are passed over. */
        if (map.at - heap < c->cap) {
            map.at = heap + c->cap;
        } else if (map.at - behind < c->cap) {
            map.at = behind + c->cap;
        } else if (o2n_mem_next(&map)) {
            const uint32_t state = o2n_mem_state(&map.block);
            const uint64_t from = map.block.addr, size = map.block.size;
            if (state != MemType_Unmapped && state != MemType_Io && state != MemType_Reserved) {
                const uint64_t n = size - overlap(from, from + size, heap, c->cap);
                bytes[state < STATES ? state : STATES] += n;
                total += n;
            }
        } else {
            break;
        }
    }
    const uint64_t moved = total > logged ? total - logged : logged - total;
    if (!final && moved < 4ull << 20) {
        return;
    }
    logged = total;
    char line[256] = "";
    size_t len = 0;
    for (size_t s = 0; s <= STATES && len < sizeof(line); s++) {
        if (bytes[s] >> 20) {
            len += (size_t)snprintf(line + len, sizeof(line) - len, ", %s %lu",
                                    s < STATES ? k_states[s] : "other", MIB(bytes[s]));
        }
    }
    O2N_INFO_LONG("lazy memory: the process also has %lu MiB mapped outside the game's heap%s (MiB by kind "
                  "of memory)",
                  MIB(total), len ? line : ": none");
}

/* --- who touched it ---------------------------------------------------------------- */

#define WINDOW_MIN (16ull << 20) /* mapped since the last status: worth a list */
#define WINDOW_PAIRS 6
#define TOP_PAIRS 12

typedef struct {
    unsigned long whole, tenth;
} Mib;

static Mib chunks_mib(const O2nCommit *c, uint64_t chunks)
{
    const uint64_t tenths = ((chunks << c->shift) * 10) >> 20;
    return (Mib){LU(tenths / 10), LU(tenths % 10)};
}

static void log_pairs(const O2nCommit *c, const O2nCommitPc *pair, uint32_t n)
{
    for (const O2nCommitPc *end = pair + n; pair < end; pair++) {
        char pc[48], lr[48];
        const Mib mib = chunks_mib(c, pair->count);
        o2n_gate_describe(pair->pc, pc, sizeof(pc));
        o2n_gate_describe(pair->lr, lr, sizeof(lr));
        O2N_INFO("  %s (lr %s): %lu (%lu.%lu MiB)", pc, lr, LU(pair->count), mib.whole, mib.tenth);
    }
}

/* Since the last status. A save or a load takes hundreds of MiB at once, and
   the list of the whole run is full of the first minutes' pairs. */
static void log_window(O2nCommit *c)
{
    O2nCommitPc pair[WINDOW_PAIRS];
    O2nCommitPcList top = {.at = pair, .room = WINDOW_PAIRS};
    o2n_commit_window_pcs(c, &top);
    uint64_t all = top.other;
    for (uint32_t i = 0; i < top.n; i++) {
        all += pair[i].count;
    }
    if (all << c->shift < WINDOW_MIN) {
        return;
    }
    const Mib mib = chunks_mib(c, all), rest_mib = chunks_mib(c, top.other);
    O2N_INFO("lazy memory: first touched since the last status: %lu.%lu MiB, by these callers most "
             "(%lu.%lu MiB by others):",
             mib.whole, mib.tenth, rest_mib.whole, rest_mib.tenth);
    log_pairs(c, pair, top.n);
}

static void log_whole_run(const O2nCommit *c)
{
    O2nCommitPc pair[TOP_PAIRS];
    O2nCommitPcList top = {.at = pair, .room = TOP_PAIRS};
    o2n_commit_top_pcs(c, &top);
    if (top.n) {
        O2N_INFO("lazy memory: who touched chunks first, in the whole run:");
        log_pairs(c, pair, top.n);
    }
    if (top.other) {
        O2N_INFO("  other pairs: %lu", LU(top.other));
    }
}

/* --- the status --------------------------------------------------------------------- */

/* A thread's TLS page inside the game's heap is what the set-up tries to
   prevent (find_tls_span in commit_boot.c): an error each time there are more. */
static void check_tls_pages(const O2nCommit *c)
{
    static uint32_t most;
    static uint64_t most_met;
    uint64_t first = 0;
    uint32_t inside = 0;
    O2nMemWalk map = {.at = c->base};
    while (map.at < c->base + c->cap && o2n_mem_next(&map)) {
        if (o2n_mem_state(&map.block) == MemType_ThreadLocal && !inside++) {
            first = map.block.addr;
        }
    }
    const uint64_t met = __atomic_load_n(&g_o2n_heap_stat.tls_pages, __ATOMIC_RELAXED);
    if (inside <= most && met <= most_met) {
        return;
    }
    most = inside > most ? inside : most;
    most_met = met;
    O2N_ERR("lazy memory: the kernel put TLS pages of threads inside the game's heap, which will "
            "overwrite them: %u there now (first at 0x%lx), %lu met while chunks were shown (first "
            "at 0x%lx)",
            inside, LU(first), LU(met),
            LU(__atomic_load_n(&g_o2n_heap_stat.tls_first, __ATOMIC_RELAXED)));
}

static void log_alias(const O2nCommit *c)
{
    const O2nHeapAliasStat *const h = &g_o2n_heap_stat;
    if (!o2n_heap_alias_on()) {
        return;
    }
    O2N_INFO("lazy memory: heap at two addresses: shown to the game %lu times in one step and %lu in "
             "pieces, hidden %lu and %lu times; %u kernel calls refused (the first with 0x%x)",
             LU(h->shown), LU(h->pieced), LU(h->taken), LU(h->taken_pieced), h->fails,
             h->fail_rc);
    check_tls_pages(c);
}

static void log_pinned(void)
{
    const O2nPinStat p = o2n_pin_stat();
    if (p.faults || p.refused || p.gave_up) {
        O2N_INFO("lazy memory: threads that could not wait themselves: a helper served %lu faults "
                 "(longest %lu us) and left %lu; last address 0x%lx",
                 LU(p.faults), LU(p.longest_ns / 1000), LU(p.refused + p.gave_up),
                 LU(p.last_far));
    }
}

static void log_waits(const O2nCommit *c)
{
    const uint64_t waits = __atomic_load_n(&c->oom_waits, __ATOMIC_RELAXED);
    uint64_t woken = __atomic_load_n(&g_o2n_oom_woken, __ATOMIC_RELAXED);
    if (!waits) {
        return;
    }
    woken = woken < waits ? woken : waits; /* counted at another moment */
    O2N_INFO("lazy memory: %lu waits of threads whose chunk the kernel had no memory for: %lu lasted "
             "the full %lu ms, %lu ended early because memory was "
             "given back",
             LU(waits), LU(waits - woken), LU(O2N_COMMIT_OOM_WAIT_NS / 1000000), LU(woken));
    const uint64_t late = __atomic_load_n(&g_o2n_oom_late, __ATOMIC_RELAXED);
    if (late) {
        O2N_INFO("lazy memory: %lu maps were given up after %lu s, though memory was given back: "
                 "other threads took it first",
                 LU(late), LU(O2N_COMMIT_OOM_MOST_NS / 1000000000));
    }
}

void o2n_commit_log_status(bool final)
{
    O2nCommit *const c = &g_o2n_commit;
    if (!g_o2n_gate.lazy) {
        return;
    }
    O2N_INFO("lazy memory: %lu MiB mapped in %lu chunks (%lu faults, %lu mapped ahead, %lu repeats) of "
             "a %lu MiB heap; system resource %lu of %lu KiB, process memory %lu of %lu "
             "MiB",
             MIB(o2n_commit_bytes(c)), LU(c->chunks), LU(c->faults), LU(c->pre), LU(c->repeats),
             MIB(__atomic_load_n(&c->limit, __ATOMIC_RELAXED)),
             LU(o2n_mem_info(InfoType_SystemResourceSizeUsed) >> 10),
             LU(o2n_mem_info(InfoType_SystemResourceSizeTotal) >> 10),
             MIB(o2n_mem_info(InfoType_UsedMemorySize)),
             MIB(o2n_mem_info(InfoType_TotalMemorySize)));
    log_alias(c);
    log_pinned();
    log_outside(c, final);
    const uint64_t skipped = __atomic_load_n(&g_o2n_zero_fill.skipped, __ATOMIC_RELAXED);
    const uint64_t dropped = __atomic_load_n(&c->dropped, __ATOMIC_RELAXED);
    if (skipped || dropped) {
        O2N_INFO("lazy memory: zero fills left %lu MiB unmapped that had no memory anyway; %lu MiB went "
                 "back because their contents were of no more use",
                 MIB(skipped << c->shift), MIB(dropped << c->shift));
    }
    log_waits(c);
    if (c->fail_count) {
        O2N_ERR("lazy memory: %u maps failed; the first at 0x%lx with 0x%x",
                c->fail_count, LU(c->fail_addr), c->fail_rc);
    }
    if (c->gave_up) {
        O2N_ERR("lazy memory: %u fault(s) kept repeating on a chunk marked mapped", c->gave_up);
    }
    if (final) {
        log_whole_run(c);
    } else {
        log_window(c);
    }
}
