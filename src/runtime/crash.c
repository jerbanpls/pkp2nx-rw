/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The report of a CPU exception. The kernel enters a process at its entry for
   any thread that faults, so this sees the game's threads as well as the
   launcher's. commit_asm.s lets one thread at a time through, on libnx's one
   exception stack. The thread's libnx state is not to be touched: this file is
   built with -mgeneral-regs-only and logs into the lock-free ring. */

#include <switch/types.h>
#include <switch/arm/counter.h>
#include <switch/arm/thread_context.h>
#include <switch/kernel/svc.h>
#include <switch/result.h>

#include "o2n/commit.h"
#include "o2n/crash.h"
#include "o2n/gate.h"
#include "o2n/giveback.h"
#include "o2n/log.h"
#include "o2n/util.h"
#include "o2n/zram.h"

#define LU(x) ((unsigned long)(x))
#define FP 29
#define LR 30
#define SP 31

/* The report's parts with a text or a table each: put into the handler, they
   would keep the room of all of them on the one stack from start to end. */
#define OWN_FRAME __attribute__((noinline))

/* What libnx's exception entry runs this on. The report's lines are formatted
   there, too. */
enum { REPORT_STACK = 32 << 10 };
_Alignas(16) uint8_t __nx_exception_stack[REPORT_STACK];
uint64_t __nx_exception_stack_size = REPORT_STACK;

/* commit_asm.s: whose crash is reported (its TLS address, 0: nobody's), and how
   many other threads faulted since and wait. */
uint64_t g_o2n_crash_owner, g_o2n_crash_parked;

static uint64_t g_launcher; /* its main thread's id; 0: not known */

void o2n_launcher_thread_note(void)
{
    svcGetThreadId(&g_launcher, CUR_THREAD_HANDLE);
}

bool o2n_launcher_thread_is(uint64_t id)
{
    return id == g_launcher;
}

__attribute__((weak)) void o2n_on_launcher_crash(void) {}

static const char *cause_name(uint32_t class)
{
    static const struct {
        uint8_t class;
        const char *name;
    } k_names[] = {{0x00, "undefined instruction"}, {0x0E, "illegal execution state"},
                   {0x15, "svc"},                   {0x18, "system register trap"},
                   {0x20, "instruction abort"},     {0x21, "instruction abort"},
                   {0x22, "pc alignment"},          {0x24, "data abort"},
                   {0x25, "data abort"},            {0x26, "sp alignment"},
                   {0x2F, "serror"},                {0x3C, "brk"}};
    for (unsigned k = 0; k < O2N_ARRAY_SIZE(k_names); k++) {
        if (k_names[k].class == class) {
            return k_names[k].name;
        }
    }
    return "exception of another class"; /* the esr is in the same line */
}

static uint64_t reg_of(const ThreadExceptionDump *ctx, int r)
{
    return r < FP ? ctx->cpu_gprs[r].x : r == FP ? ctx->fp.x : r == LR ? ctx->lr.x : ctx->sp.x;
}

/* An address as module and offset, for a line. */
typedef struct {
    char text[48];
} Place;

static Place place_of(uint64_t at)
{
    Place place;
    o2n_gate_describe(at, place.text, sizeof(place.text));
    return place;
}

/* The words at a readable address. */
static const uint32_t *words32(uint64_t at)
{
    return (const uint32_t *)(uintptr_t)at;
}

static const uint64_t *words64(uint64_t at)
{
    return (const uint64_t *)(uintptr_t)at;
}

/* --- loads made again --------------------------------------------------------- */

/* A crash on a bad pointer: was it bad in memory, or was the memory being
   written, or not there yet (a compressed chunk on its way back, o2n/zram.h)?
   The plain loads, adds and moves right before the fault are run again. A
   register that they do not write has what the code used, so they can start
   from there. If a result differs from what the game got, the memory changed.
   (A branch into the middle of them is not seen.) */

typedef enum { STEP_OTHER, STEP_LOAD, STEP_LOAD_FP, STEP_ADD, STEP_MOVE } Step;

static Step step_of(uint32_t insn)
{
    if ((insn & 0xBFC00000) == 0xB9400000) {
        return STEP_LOAD; /* ldr w/x, [xn, #imm] */
    }
    if ((insn & 0xBFC00000) == 0xBD400000) {
        return STEP_LOAD_FP; /* ldr s/d, [xn, #imm]: writes no x register */
    }
    if ((insn & 0xFF800000) == 0x91000000 && (insn & 31) != SP) {
        return STEP_ADD; /* add xd, xn, #imm */
    }
    return (insn & 0xFFE0FFE0) == 0xAA0003E0 ? STEP_MOVE : STEP_OTHER; /* mov xd, xm */
}

typedef struct {
    uint64_t reg[32];
    uint32_t known; /* a bit per register: its value then */
} Again;

static bool step_again(Again *a, uint32_t insn, uint64_t at, uint64_t *value)
{
    const uint32_t rd = insn & 31, rn = (insn >> 5) & 31, rm = (insn >> 16) & 31;
    const uint64_t imm = (insn >> 10) & 0xFFF;
    const Step step = step_of(insn);
    if (step == STEP_MOVE) {
        *value = a->reg[rm];
        return rm != 31 && (a->known >> rm & 1); /* 31 is xzr here */
    }
    if (!(a->known >> rn & 1)) {
        return false;
    }
    if (step == STEP_ADD) {
        *value = a->reg[rn] + (insn >> 22 & 1 ? imm << 12 : imm);
        return true;
    }
    const uint32_t size = insn >> 30 & 1 ? 8 : 4;
    const uint64_t from = a->reg[rn] + imm * size;
    const Place where = place_of(at);
    if (!o2n_gate_readable(from, size)) {
        O2N_ERR("  read again, %s: x%u = [0x%lx]: not mapped now", where.text, rd, LU(from));
        return false;
    }
    *value = size == 8 ? *words64(from) : *words32(from);
    O2N_ERR("  read again, %s: x%u = [0x%lx] = 0x%lx now", where.text, rd, LU(from),
            LU(*value));
    return true;
}

/* pc: the instruction that faulted, which can be read. */
static OWN_FRAME void read_again(const ThreadExceptionDump *ctx, uint64_t pc)
{
    enum { STEPS = 16 };
    Again a;
    uint32_t written = 0;
    int n = 0;
    for (; n < STEPS && o2n_gate_readable(pc - 4 * (n + 1), 4); n++) {
        const uint32_t insn = *words32(pc - 4 * (n + 1));
        const Step step = step_of(insn);
        if (step == STEP_OTHER) {
            break;
        }
        written |= step == STEP_LOAD_FP ? 0 : 1u << (insn & 31);
    }
    written &= ~(1u << SP); /* as rd it is xzr */
    a.known = ~written;
    for (int r = 0; r <= SP; r++) {
        a.reg[r] = reg_of(ctx, r);
    }
    for (; n > 0; n--) {
        const uint64_t at = pc - 4 * n;
        const uint32_t insn = *words32(at), rd = insn & 31;
        uint64_t value = 0;
        if (step_of(insn) == STEP_LOAD_FP) {
            continue;
        }
        const bool got = step_again(&a, insn, at, &value);
        if (rd != 31) {
            a.reg[rd] = value;
            a.known = got ? a.known | 1u << rd : a.known & ~(1u << rd);
        }
    }
    /* What counts is the base register of the load or store that faulted. That
       it comes out the same rules out a passing value only. */
    const uint32_t fault = *words32(pc);
    const uint32_t base = (fault & 0x0A000000) == 0x08000000 ? (fault >> 5) & 31 : SP;
    for (uint32_t left = written; left; left &= left - 1) {
        const uint32_t r = (uint32_t)__builtin_ctz(left);
        const uint64_t had = reg_of(ctx, (int)r);
        const char *is_base = r == base ? " (the fault's base)" : "";
        if (!(a.known >> r & 1)) {
            if (r == base) {
                O2N_ERR("  read again: x%u%s could not be read again", r, is_base);
            }
        } else if (a.reg[r] != had) {
            O2N_ERR("  read again: x%u%s: the game had 0x%lx, the same loads give 0x%lx now: another "
                    "thread wrote there, or the memory was on its way",
                    r, is_base, LU(had), LU(a.reg[r]));
        } else if (r == base) {
            O2N_ERR("  read again: x%u%s: 0x%lx both times, so that value stands in memory (whether a "
                    "write of a better one was lost cannot be told)",
                    r, is_base, LU(had));
        }
    }
}

/* --- the report ------------------------------------------------------------------ */

static void tell_registers(const ThreadExceptionDump *ctx)
{
    for (int r = 0; r < 28; r += 4) {
        O2N_ERR("  x%-2d %016lx %016lx %016lx %016lx", r, LU(reg_of(ctx, r)),
                LU(reg_of(ctx, r + 1)), LU(reg_of(ctx, r + 2)), LU(reg_of(ctx, r + 3)));
    }
    O2N_ERR("  x28 %016lx fp %016lx lr %016lx sp %016lx pstate %x", LU(reg_of(ctx, 28)),
            LU(ctx->fp.x), LU(ctx->lr.x), LU(ctx->sp.x), ctx->pstate);
}

/* What a register points at, if that looks like an object: its first words, as
   places in the modules where they are (a job and its function, a vtable).
   Written straight into the line, as the exception stack is all there is. */
static OWN_FRAME void tell_pointed(const ThreadExceptionDump *ctx)
{
    enum { WORDS = 6, PLACE = 40 };
    for (int r = 0; r <= SP; r++) {
        const uint64_t at = reg_of(ctx, r);
        const bool object = at >= 0x10000 && !(at & 7);
        if (r == LR || !object || !o2n_gate_readable(at, WORDS * 8)) {
            continue; /* lr: code, not data */
        }
        char line[WORDS * PLACE];
        char *end = line;
        for (const uint64_t *w = words64(at); w < words64(at) + WORDS; w++) {
            if (end != line) {
                *end++ = ' ';
            }
            o2n_gate_describe(*w, end, PLACE);
            end += o2n_strlen(end);
        }
        if (r < FP) {
            O2N_ERR("  [x%d] %s", r, line);
        } else {
            O2N_ERR("  [%s] %s", r == FP ? "fp" : "sp", line);
        }
    }
}

static void tell_code(uint64_t pc)
{
    const uint32_t *at = words32(pc);
    if (o2n_gate_readable(pc - 8, 20)) {
        O2N_ERR("  code at pc-8: %08x %08x [%08x] %08x %08x", at[-2], at[-1], at[0], at[1], at[2]);
    }
}

static OWN_FRAME void tell_callers(const ThreadExceptionDump *ctx)
{
    typedef struct {
        uint64_t outer, back; /* the caller's frame, and where it goes on */
    } Frame;
    uint64_t at = ctx->fp.x, inner = 0;
    for (int depth = 0; depth < 24; depth++) {
        /* Frames lie further up from one to the next, or the chain is broken. */
        if (at <= inner || at % sizeof(Frame) || !o2n_gate_readable(at, sizeof(Frame))) {
            return;
        }
        const Frame *frame = (const Frame *)words64(at);
        O2N_ERR("  #%-2d %s", depth, place_of(frame->back).text);
        inner = at;
        at = frame->outer;
    }
}

/* Objects in the lazy heap as they are now. A compressed chunk is not mapped,
   and is not brought back for this. */
static void tell_objects(const ThreadExceptionDump *ctx)
{
    for (int r = 0; r < FP; r++) {
        const uint64_t at = reg_of(ctx, r);
        if ((at & 7) || !o2n_commit_inside(&g_o2n_commit, at) || !o2n_gate_readable(at, 128)) {
            continue;
        }
        for (uint32_t offset = 0; offset < 128; offset += 32) {
            const uint64_t *w = words64(at + offset);
            O2N_ERR("  [x%d+0x%02x] %016lx %016lx %016lx %016lx", r, offset, LU(w[0]), LU(w[1]),
                    LU(w[2]), LU(w[3]));
        }
    }
}

/* A translation fault in the lazy heap that the exception entry passed on.
   True: there was no memory for the chunk. */
static bool tell_heap(const ThreadExceptionDump *ctx)
{
    const O2nCommit *c = &g_o2n_commit;
    const bool translation = ctx->esr >> 26 == 0x24 && (ctx->esr & 0x3C) == 0x04;
    if (!translation || !o2n_commit_inside(c, ctx->far.x)) {
        return false;
    }
    if (c->fail_count) {
        O2N_ERR("  lazy memory: no memory for a chunk, %u time(s) by now; first at 0x%lx, with "
                "result 0x%x; %lu MiB are mapped", c->fail_count,
                LU(c->fail_addr), c->fail_rc, LU(o2n_commit_bytes(c) >> 20));
        return true;
    }
    if (c->gave_up) {
        O2N_ERR("  lazy memory: this access faulted over and over although its chunk is mapped");
    }
    return false;
}

static void tell_game_memory(void)
{
#define NOW(x) LU(__atomic_load_n(&(x), __ATOMIC_RELAXED))
    const O2nGatePhys *const p = &g_o2n_gate_phys;
    if (NOW(p->maps)) {
        O2N_ERR("  game memory: the game itself has %lu MiB mapped, of which %lu MiB are given "
                "back (at most %lu MiB so far); %lu maps failed%s",
                NOW(p->mapped) >> 20, NOW(g_o2n_gb.out) >> 20, NOW(p->peak) >> 20,
                NOW(p->failed),
                NOW(p->pending) ? ", the last one too: no map has succeeded since" : "");
    }
#undef NOW
}

/* Which thread, why and where. */
static OWN_FRAME void tell_fault(const ThreadExceptionDump *ctx, uint32_t n, u64 thread)
{
    const Place pc = place_of(ctx->pc.x), lr = place_of(ctx->lr.x);
    O2N_ERR("crash %u: thread %lu, %s (kind 0x%x, esr 0x%x) at %s, called from %s; address 0x%lx",
            n + 1, LU(thread), cause_name(ctx->esr >> 26), ctx->error_desc, ctx->esr,
            pc.text, lr.text, LU(ctx->far.x));
}

/* All that can be read of the thread's state. */
static void tell_state(const ThreadExceptionDump *ctx, u64 when)
{
    const uint64_t pc = ctx->pc.x & ~3ul;
    tell_registers(ctx);
    tell_pointed(ctx);
    tell_code(pc);
    tell_callers(ctx);
    tell_objects(ctx);
    if (o2n_gate_readable(pc, 4)) {
        read_again(ctx, pc);
    }
    o2n_zram_log_recent(when);
}

static void tell_parked(void)
{
    const uint64_t others = __atomic_load_n(&g_o2n_crash_parked, __ATOMIC_RELAXED);
    if (others) {
        O2N_ERR("crash: %lu more fault(s) on other threads during this report; those threads wait "
                "for the game's end",
                LU(others));
    }
}

void __libnx_exception_handler(ThreadExceptionDump *ctx)
{
    static uint32_t crashes;
    const u64 when = armGetSystemTick(); /* before the report takes its time */
    const uint32_t n = __atomic_fetch_add(&crashes, 1, __ATOMIC_ACQ_REL);
    u64 thread = 0;
    svcGetThreadId(&thread, CUR_THREAD_HANDLE);
    tell_fault(ctx, n, thread);
    const int reason = tell_heap(ctx) ? O2N_STOP_MEMORY : O2N_STOP_CRASH;
    tell_game_memory();
    if (n == 0) { /* the ones after it follow from it, and would push it out of the log */
        tell_state(ctx, when);
    }
    tell_parked();
    if (o2n_launcher_thread_is(thread)) {
        o2n_on_launcher_crash();
        svcBreak(BreakReason_Panic, 0, 0); /* nobody is left to end the process in order */
    }
    o2n_gate_stop(reason, ctx->error_desc, ctx->pc.x, ctx->far.x, ctx->pc.x);
    svcExitThread(); /* frees the stack for the next one */
}
