/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <stdalign.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <switch.h>

#include "o2n/commit.h"
#include "o2n/gate.h"
#include "o2n/giveback.h"
#include "o2n/log.h"
#include "o2n/zram.h"

alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

uint64_t g_o2n_launcher_tid = 0;
uint64_t g_o2n_crash_owner  = 0;
uint64_t g_o2n_crash_parked = 0;

static atomic_uint g_crash_seq = 0;

extern bool o2n_gate_readable(uint64_t addr, uint64_t size);
extern O2nCommit g_o2n_commit;
extern O2nGiveback g_o2n_gb;

__attribute__((weak)) void o2n_on_launcher_crash(void)
{
}

static const char *ec_name(uint32_t ec)
{
    switch (ec) {
    case 0x00:
        return "undefined instruction";
    case 0x0E:
        return "illegal execution state";
    case 0x15:
        return "svc";
    case 0x18:
        return "system register trap";
    case 0x20:
    case 0x21:
        return "instruction abort";
    case 0x22:
        return "pc alignment";
    case 0x24:
    case 0x25:
        return "data abort";
    case 0x26:
        return "sp alignment";
    case 0x2F:
        return "serror";
    case 0x3C:
        return "brk";
    default:
        return "other";
    }
}

static uint64_t reg_val(const ThreadExceptionDump *ctx, unsigned r)
{
    if (r < 29u)
        return ctx->cpu_gprs[r].x;
    if (r == 29u)
        return ctx->fp.x;
    if (r == 30u)
        return ctx->lr.x;
    return ctx->sp.x;
}

static void replay_loads(const ThreadExceptionDump *ctx, uint64_t pc)
{
    uint64_t aligned_pc = pc & ~3ULL;
    if (!o2n_gate_readable(aligned_pc, 4u))
        return;

    uint32_t insns[16];
    int count = 0;
    for (int i = 1; i <= 16; ++i) {
        uint64_t addr = aligned_pc - (uint64_t)i * 4u;
        if (!o2n_gate_readable(addr, 4u))
            break;
        uint32_t w  = *(const volatile uint32_t *)(uintptr_t)addr;
        bool is_int = (w & 0xBFC00000u) == 0xB9400000u;
        bool is_fp  = (w & 0xBFC00000u) == 0xBD400000u;
        bool is_add = (w & 0xFF800000u) == 0x91000000u && (w & 0x1Fu) != 31u;
        bool is_mov = (w & 0xFFE0FFE0u) == 0xAA0003E0u;
        if (!is_int && !is_fp && !is_add && !is_mov)
            break;
        insns[count++] = w;
    }
    if (count == 0)
        return;

    uint64_t vals[32];
    bool known[32];
    bool written[32];
    for (unsigned r = 0; r < 32u; ++r) {
        vals[r]    = reg_val(ctx, r);
        known[r]   = true;
        written[r] = false;
    }

    for (int i = 0; i < count; ++i) {
        uint32_t w  = insns[i];
        bool is_fp  = (w & 0xBFC00000u) == 0xBD400000u;
        uint32_t rd = w & 0x1Fu;
        if (!is_fp && rd < 31u) {
            known[rd]   = false;
            written[rd] = true;
        }
    }

    for (int i = count - 1; i >= 0; --i) {
        uint32_t w = insns[i];
        if ((w & 0xBFC00000u) == 0xBD400000u)
            continue;
        uint32_t rd = w & 0x1Fu;
        uint32_t rn = (w >> 5) & 0x1Fu;

        if ((w & 0xFFE0FFE0u) == 0xAA0003E0u) {
            uint32_t rm = (w >> 16) & 0x1Fu;
            if (rm != 31u && known[rm] && rd < 31u) {
                vals[rd]  = vals[rm];
                known[rd] = true;
            }
        } else if ((w & 0xFF800000u) == 0x91000000u) {
            if (known[rn] && rd < 31u) {
                uint64_t imm = (w >> 10) & 0xFFFu;
                if (w & (1u << 22))
                    imm <<= 12;
                vals[rd]  = vals[rn] + imm;
                known[rd] = true;
            }
        } else if ((w & 0xBFC00000u) == 0xB9400000u) {
            bool is64    = (w & (1u << 30)) != 0;
            uint64_t sz  = is64 ? 8u : 4u;
            uint64_t off = ((w >> 10) & 0xFFFu) * sz;
            if (known[rn]) {
                uint64_t addr = vals[rn] + off;
                if (o2n_gate_readable(addr, sz)) {
                    uint64_t v = is64 ? *(const volatile uint64_t *)(uintptr_t)addr
                                      : *(const volatile uint32_t *)(uintptr_t)addr;
                    O2N_ERR("  read again, %s: x%u = [0x%lx] = 0x%lx now",
                            is64 ? "64-bit" : "32-bit", rd, (unsigned long)addr, (unsigned long)v);
                    if (rd < 31u) {
                        vals[rd]  = v;
                        known[rd] = true;
                    }
                } else {
                    O2N_ERR("  read again, %s: x%u = [0x%lx]: not mapped now",
                            is64 ? "64-bit" : "32-bit", rd, (unsigned long)addr);
                }
            }
        }
    }

    uint32_t at_pc  = *(const volatile uint32_t *)(uintptr_t)aligned_pc;
    uint32_t f_base = 31u;
    if ((at_pc & 0x0A000000u) == 0x08000000u)
        f_base = (at_pc >> 5) & 0x1Fu;

    for (unsigned r = 0; r < 31u; ++r) {
        if (!written[r])
            continue;
        bool is_base    = (f_base != 31u && r == f_base);
        const char *tag = is_base ? " (the fault's base)" : "";
        if (!known[r] && is_base) {
            O2N_ERR("  read again: x%u%s could not be read again", r, tag);
        } else if (known[r]) {
            uint64_t orig = reg_val(ctx, r);
            if (vals[r] != orig)
                O2N_ERR("  read again: x%u%s was 0x%lx at the crash and comes out 0x%lx now: the "
                        "memory CHANGED in between",
                        r, tag, (unsigned long)orig, (unsigned long)vals[r]);
            else if (is_base)
                O2N_ERR("  read again: x%u%s comes out 0x%lx again: no passing value (a write lost "
                        "before the read would look the same)",
                        r, tag, (unsigned long)vals[r]);
        }
    }
}

void __libnx_exception_handler(ThreadExceptionDump *ctx)
{
    uint64_t t_crash = armGetSystemTick();
    uint32_t seq     = atomic_fetch_add_explicit(&g_crash_seq, 1u, memory_order_acq_rel);
    u64 tid          = 0;
    svcGetThreadId(&tid, CUR_THREAD_HANDLE);

    char pc_s[48], lr_s[48];
    o2n_gate_describe(ctx->pc.x, pc_s, sizeof(pc_s));
    o2n_gate_describe(ctx->lr.x, lr_s, sizeof(lr_s));

    uint32_t ec = ctx->esr >> 26;
    O2N_ERR("crash #%u on thread %lu: %s (desc 0x%x, esr 0x%x) at %s, lr %s, far 0x%lx", seq,
            (unsigned long)tid, ec_name(ec), ctx->error_desc, ctx->esr, pc_s, lr_s,
            (unsigned long)ctx->far.x);

    bool out_of_memory = false;
    if (ec == 0x24u && (ctx->esr & 0x3Cu) == 0x04u && o2n_commit_inside(&g_o2n_commit, ctx->far.x)) {
        if (g_o2n_commit.fail_count) {
            out_of_memory = true;
            O2N_ERR("lazy memory: no memory for the chunk at 0x%lx (map result 0x%x) with %lu MiB "
                    "mapped: the game ran out of memory here",
                    (unsigned long)g_o2n_commit.fail_addr, g_o2n_commit.fail_rc,
                    (unsigned long)(o2n_commit_bytes(&g_o2n_commit) >> 20));
        } else if (g_o2n_commit.gave_up) {
            O2N_ERR("lazy memory: the chunk is marked mapped but the access kept faulting");
        }
    }

    uint64_t maps = atomic_load_explicit(&g_o2n_gate_phys.maps, memory_order_relaxed);
    if (maps != 0) {
        uint64_t mapped = atomic_load_explicit(&g_o2n_gate_phys.mapped, memory_order_relaxed);
        uint64_t peak   = atomic_load_explicit(&g_o2n_gate_phys.peak, memory_order_relaxed);
        uint64_t fails  = atomic_load_explicit(&g_o2n_gate_phys.failed, memory_order_relaxed);
        uint64_t pend   = atomic_load_explicit(&g_o2n_gate_phys.pending, memory_order_relaxed);
        O2N_ERR("game memory: %lu MiB mapped by the game itself (%lu MiB of it given back by the "
                "runtime; peak %lu MiB), %lu failed map(s)%s",
                (unsigned long)(mapped >> 20), (unsigned long)(g_o2n_gb.out >> 20),
                (unsigned long)(peak >> 20), (unsigned long)fails,
                pend ? ", the last one too: no map has succeeded since" : "");
    }

    if (seq == 0) {
        for (int i = 0; i < 28; i += 4) {
            O2N_ERR("  x%-2d %016lx %016lx %016lx %016lx", i, (unsigned long)ctx->cpu_gprs[i].x,
                    (unsigned long)ctx->cpu_gprs[i + 1].x, (unsigned long)ctx->cpu_gprs[i + 2].x,
                    (unsigned long)ctx->cpu_gprs[i + 3].x);
        }
        O2N_ERR("  x28 %016lx fp %016lx lr %016lx sp %016lx pstate %x",
                (unsigned long)ctx->cpu_gprs[28].x, (unsigned long)ctx->fp.x,
                (unsigned long)ctx->lr.x, (unsigned long)ctx->sp.x, ctx->pstate);

        static const char *const kNames[31] = {
            "x0",  "x1",  "x2",  "x3",  "x4",  "x5",  "x6",  "x7",  "x8",  "x9",  "x10",
            "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x19", "x20", "x21",
            "x22", "x23", "x24", "x25", "x26", "x27", "x28", "fp",  "sp",
        };
        for (unsigned i = 0; i < 31u; ++i) {
            uint64_t v = (i == 30u) ? ctx->sp.x : reg_val(ctx, i);
            if (v >= 0x10000u && !(v & 7u) && o2n_gate_readable(v, 48u)) {
                const uint64_t *w = (const uint64_t *)(uintptr_t)v;
                char d[6][40];
                for (int k = 0; k < 6; ++k)
                    o2n_gate_describe(w[k], d[k], sizeof(d[k]));
                O2N_ERR("  [%s] %s %s %s %s %s %s", kNames[i], d[0], d[1], d[2], d[3], d[4], d[5]);
            }
        }

        uint64_t cpc = (ctx->pc.x & ~3ULL) - 8u;
        if (o2n_gate_readable(cpc, 20u)) {
            const uint32_t *w = (const uint32_t *)(uintptr_t)cpc;
            O2N_ERR("  code at pc-8: %08x %08x [%08x] %08x %08x", w[0], w[1], w[2], w[3], w[4]);
        }

        uint64_t fp = ctx->fp.x;
        for (int depth = 0; depth < 24; ++depth) {
            if (!fp || (fp & 15u) || !o2n_gate_readable(fp, 16u))
                break;
            const uint64_t *f = (const uint64_t *)(uintptr_t)fp;
            char ret_s[48];
            o2n_gate_describe(f[1], ret_s, sizeof(ret_s));
            O2N_ERR("  #%-2d %s", depth, ret_s);
            if (f[0] <= fp)
                break;
            fp = f[0];
        }

        for (unsigned r = 0; r < 29u; ++r) {
            uint64_t v = ctx->cpu_gprs[r].x;
            if (!(v & 7u) && o2n_commit_inside(&g_o2n_commit, v) && o2n_gate_readable(v, 128u)) {
                const uint64_t *w = (const uint64_t *)(uintptr_t)v;
                for (int row = 0; row < 4; ++row) {
                    O2N_ERR("  [x%d+0x%02x] %016lx %016lx %016lx %016lx", (int)r, row * 0x20,
                            (unsigned long)w[row * 4], (unsigned long)w[row * 4 + 1],
                            (unsigned long)w[row * 4 + 2], (unsigned long)w[row * 4 + 3]);
                }
            }
        }

        replay_loads(ctx, ctx->pc.x);
        o2n_zram_log_recent(t_crash);
    }

    uint64_t parked = atomic_load_explicit(&g_o2n_crash_parked, memory_order_relaxed);
    if (parked != 0)
        O2N_ERR("crash: %lu other thread fault(s) while this one was reported, held until the "
                "game stops",
                (unsigned long)parked);

    if (tid == g_o2n_launcher_tid) {
        o2n_on_launcher_crash();
        svcBreak(BreakReason_Panic, 0, 0);
    }

    o2n_gate_stop(out_of_memory ? O2N_STOP_MEMORY : O2N_STOP_CRASH, ctx->error_desc, ctx->pc.x,
                  ctx->far.x, ctx->pc.x);
    svcExitThread();
}
