/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Lazy memory's self-test, at the start of the heap before the game is
   entered. The chunks it uses, from the first: one that is mapped by hand,
   then by a fault with every register checked (its dump of 0x400 bytes fits
   the smallest chunk, 4 KiB); TIMED of them mapped by faults on the clock;
   two mapped ahead of an SVC. All are given back at the end. */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "commit_priv.h"
#include "o2n/boot.h"
#include "o2n/commit_boot.h"
#include "o2n/heapalias.h"
#include "o2n/loader.h"
#include "o2n/log.h"
#include "o2n/util.h"

#define TIMED 32
#define CHUNKS (TIMED + 4)

/* commit_asm.s: loads known values into the registers, stores to addr, which is
   not mapped, and writes the registers there. */
void o2n_commit_test_regs(uint64_t addr);

static bool g_safe_reads;

bool o2n_commit_safe_reads(void)
{
    return g_safe_reads;
}

/* Which state the kernel gives this memory is only logged. */
static bool is_rw(const MemoryInfo *mi)
{
    return mi->perm == Perm_Rw;
}

/* --- the registers ------------------------------------------------------------- */

typedef struct {
    char text[200]; /* goes on a log line of O2N_LOG_LINE_MAX */
    unsigned wrong;
} Mismatch;

#define SHOWN 8 /* mismatches named; the others are only counted */

static void __attribute__((format(printf, 2, 3))) mismatch(Mismatch *m, const char *fmt, ...)
{
    const size_t len = strlen(m->text);
    if (m->wrong++ >= SHOWN || len + 2 >= sizeof(m->text)) {
        return;
    }
    char *at = m->text + len;
    if (len) {
        memcpy(at, "; ", 3);
        at += 2;
    }
    va_list args;
    va_start(args, fmt);
    vsnprintf(at, sizeof(m->text) - (size_t)(at - m->text), fmt, args);
    va_end(args);
}

/* The dump: x0 at 0, x<n> at 8n, NZCV at 0x100, q<n> at 0x200 + 16n. */
static bool registers_kept(uint64_t addr, Mismatch *m)
{
    const uint8_t *dump = (const uint8_t *)(uintptr_t)addr;
    memset(m, 0, sizeof(*m));
    if (o2n_rd64(dump) != addr) {
        mismatch(m, "x0 = 0x%lx", LU(o2n_rd64(dump)));
    }
    for (unsigned n = 1; n < 31; n++) {
        const uint64_t x = o2n_rd64(dump + 8 * n);
        if (n != 18 && x != 0xa500 + n) { /* x18 is the platform's */
            mismatch(m, "x%u = 0x%lx", n, LU(x));
        }
    }
    const uint64_t flags = o2n_rd64(dump + 0x100) & 0xF0000000;
    if (flags != 0x60000000) {
        mismatch(m, "NZCV = 0x%lx", LU(flags));
    }
    for (unsigned n = 0; n < 32; n++) {
        const uint8_t *q = dump + 0x200 + 16 * n;
        const uint64_t low = o2n_rd64(q), high = o2n_rd64(q + 8);
        if (low != 0x5100 + n || high != 0x5100 + n) {
            mismatch(m, "q%u = 0x%lx:%lx", n, LU(high), LU(low));
        }
    }
    if (m->wrong) {
        const size_t len = strlen(m->text);
        snprintf(m->text + len, sizeof(m->text) - len,
                 " (%u wrong; expected x_n = 0xa500+n, q_n = 0x5100+n)", m->wrong);
    }
    return !m->wrong;
}

/* --- the parts ------------------------------------------------------------------ */

static bool reads_zero(uint64_t addr, uint64_t size)
{
    const volatile uint64_t *word = (const volatile uint64_t *)(uintptr_t)addr;
    uint64_t any = 0;
    for (uint64_t i = 0; i < size / sizeof(*word); i++) {
        any |= word[i];
    }
    return any == 0;
}

/* ldr:ro maps modules out of the game's lazy memory as code (o2n/nro.h). By
   the kernel's source svcMapProcessCodeMemory takes plain read-write memory,
   and only this shows whether it takes ours. Only games that load modules need
   it, so its result is logged and no more. What fails the self-test is an
   aliased heap that cannot lend the chunk or show it again. */
static bool test_as_code(uint64_t addr, uint64_t size)
{
    MemoryInfo as_code = {0};
    uint32_t map_rc = 0, unmap_rc = 0, lend_rc = 0, show_rc = 0;
    uint64_t code = 0;
    Handle self;
    o2n_own_process(&self);
    const O2nHeapHidden lent = o2n_heap_lend(addr, size); /* the memory behind the alias */
    const uint64_t from = lent.at;
    lend_rc = lent.rc;
    virtmemLock();
    if (self && from) {
        code = (uint64_t)(uintptr_t)virtmemFindCodeMemory(size, 0x10000);
    }
    if (code) {
        map_rc = svcMapProcessCodeMemory(self, code, from, size);
        if (!map_rc) {
            o2n_mem_query(code, &as_code);
            unmap_rc = svcUnmapProcessCodeMemory(self, code, from, size);
        }
    }
    virtmemUnlock();
    if (from && from != addr) {
        show_rc = o2n_heap_reshow(addr, size);
    }
    O2N_INFO("lazy memory self-test: a chunk as module code: at 0x%lx: map 0x%x, then type 0x%x "
             "permission %u, unmap 0x%x%s; taken from the heap with 0x%x, shown there again with "
             "0x%x",
             LU(code), map_rc, as_code.type, as_code.perm, unmap_rc,
             !self   ? " (no process handle)"
             : !code ? " (no free code address space)"
                     : "",
             lend_rc, show_rc);
    return !lend_rc && !show_rc;
}

/* A chunk mapped by hand, and what is in it. */
static bool test_map(O2nCommit *c, uint64_t size, bool *fresh_zero)
{
    MemoryInfo mi;
    const uint32_t rc = c->map(c->base, size);
    o2n_mem_query(c->base, &mi);
    const bool usable = !rc && is_rw(&mi);
    *fresh_zero = usable && reads_zero(c->base, size);
    const bool lent = !usable || test_as_code(c->base, size);
    const uint32_t unmap_rc = rc ? 0 : o2n_heap_unmap(c->base, size);
    O2N_INFO("lazy memory self-test: mapped 0x%lx+0x%lx: 0x%x, type 0x%x, permission %u, attributes "
             "0x%x, %s; unmapped: 0x%x",
             LU(c->base), LU(size), rc, mi.type, mi.perm, mi.attr,
             *fresh_zero ? "reads all zero" : "does not read all zero", unmap_rc);
    return usable && lent && !unmap_rc;
}

/* A fault on purpose. When the entry does not come back the console stops here,
   so the log and the summary say so first. */
static bool test_fault(O2nCommit *c)
{
    Mismatch m;
    O2N_INFO("lazy memory self-test: writing to 0x%lx, which is not mapped (a log that ends here "
             "means that the exception entry did not come back)",
             LU(c->base));
    o2n_logfile_pump();
    o2n_summary_write("Stopped in the lazy memory self-test at boot. A setting on the SD card can "
                      "cause this: in exosphere.ini, disable_user_exception_handlers must be 0; "
                      "in bootloader/hekate_ipl.ini, nouserexceptions must be 0 or not there. "
                      "Restart the console after a change. See last.log.");
    o2n_commit_test_regs(c->base);
    const bool kept = registers_kept(c->base, &m);
    O2N_INFO("lazy memory test: %s; %lu faults, %lu again",
             kept ? "every register preserved" : m.text, LU(c->faults), LU(c->repeats));
    return kept && c->faults == 1;
}

static void time_faults(const O2nCommit *c)
{
    const uint64_t before = c->faults;
    const u64 from = armGetSystemTick();
    for (uint64_t i = 1; i <= TIMED; i++) {
        *(volatile uint64_t *)(uintptr_t)(c->base + (i << c->shift)) = i;
    }
    const u64 ns = armTicksToNs(armGetSystemTick() - from);
    const uint64_t faults = c->faults - before;
    O2N_INFO("lazy memory self-test: %lu faults in %lu us (%lu ns each)", LU(faults),
             LU(ns / 1000), LU(faults ? ns / faults : 0));
}

/* A range that begins and ends inside a chunk, as an SVC's buffer would. */
static bool test_ahead(O2nCommit *c, uint64_t size)
{
    MemoryInfo mi;
    const uint64_t first = c->base + (TIMED + 1) * size;
    const uint32_t rc = o2n_commit_range(c, first + 16, 2 * size - 32);
    o2n_mem_query(first + size, &mi);
    O2N_INFO("lazy memory self-test: ahead of an SVC: 0x%x, %lu chunks mapped, type 0x%x permission %u",
             rc, LU(c->pre), mi.type, mi.perm);
    return !rc && c->pre == 2 && is_rw(&mi);
}

static bool give_back(O2nCommit *c)
{
    MemoryInfo mi;
    __atomic_store_n(&c->limit, 0, __ATOMIC_RELEASE);
    const uint32_t rc = o2n_commit_release(c);
    o2n_mem_query(c->base, &mi);
    O2N_INFO("lazy memory self-test: all given back: 0x%x, then type 0x%x", rc, mi.type);
    return !rc && mi.type == MemType_Unmapped;
}

/* The readers that live through a fault, on memory that is not there. When they
   fail, what needs them is off, but lazy memory works. */
static void test_safe_reads(uint64_t addr)
{
    uint64_t to[8];
    const void *from = (const void *)(uintptr_t)addr;
    const int zero = o2n_safe_all_zero(from, sizeof(to));
    const int copy = o2n_safe_copy(to, from, sizeof(to));
    g_safe_reads = zero == -1 && copy == -1;
    O2N_INFO("lazy memory self-test: reads of memory that is not there: look for zeros %d, copy "
             "%d%s",
             zero, copy,
             g_safe_reads ? " (as it should)"
                          : "; the zero-page sample and RAM compression are off");
}

bool o2n_commit_self_test(O2nCommit *c, bool *fresh_zero)
{
    const uint64_t size = 1ull << c->shift;
    if (!test_map(c, size, fresh_zero)) {
        return false;
    }
    __atomic_store_n(&c->limit, CHUNKS * size, __ATOMIC_RELEASE);
    __atomic_store_n(&c->enabled, 1, __ATOMIC_RELEASE);
    if (!test_fault(c)) {
        return false;
    }
    time_faults(c);
    if (!test_ahead(c, size) || !give_back(c)) {
        return false;
    }
    test_safe_reads(c->base);
    return true;
}
