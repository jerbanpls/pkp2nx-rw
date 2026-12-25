/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* Shared by the stall report (stall.c), the profiles of long frames and of
   play (stall_prof.c) and the relief of starved threads (stall_relief.c). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <switch.h>

#include "o2n/gate.h"

#define LU(x) ((unsigned long)(x))
#define NS_PER_MS 1000000ull

static inline uint64_t ticks_ms(u64 ticks)
{
    return armTicksToNs(ticks) / NS_PER_MS;
}

/* The number of an svc instruction, -1 for any other. */
static inline int svc_number(uint32_t word)
{
    return (word & 0xFFE0001Fu) == 0xD4000001u ? (int)(word >> 5 & 0xFFFF) : -1;
}

/* A thread there is parked: SleepThread, WaitSynchronization, ArbitrateLock,
   WaitProcessWideKeyAtomic, WaitForAddress, ReplyAndReceive. An IPC (file
   reads too) and the memory calls count as work. */
static inline bool svc_parks(int number)
{
    return number == 0x0B || number == 0x18 || number == 0x1A || number == 0x1C ||
           number == 0x34 || number == 0x43;
}

static inline uint64_t load64(uint64_t addr)
{
    return *(const volatile uint64_t *)(uintptr_t)addr;
}

/* The instruction at pc, 0 if it cannot be read. */
static inline uint32_t instruction_at(uint64_t pc)
{
    return !(pc & 3) && o2n_gate_readable(pc, 4) ? *(const volatile uint32_t *)(uintptr_t)pc : 0;
}

/* CPU time the thread has run on all cores, in ticks; unknown if the kernel
   does not say (a closed handle). */
static inline uint64_t thread_cpu(Handle h, uint64_t unknown)
{
    u64 cpu;
    return R_SUCCEEDED(svcGetInfo(&cpu, InfoType_ThreadTickCount, h, UINT64_MAX)) ? cpu : unknown;
}

static inline void thread_let_go(Handle h)
{
    svcSetThreadActivity(h, ThreadActivity_Runnable);
}

/* Pauses the thread and reads its registers. After 0 it stands still until
   thread_let_go; after a failure it runs, if it is still there. */
static inline Result thread_hold(Handle h, ThreadContext *regs)
{
    const Result paused = svcSetThreadActivity(h, ThreadActivity_Paused);
    if (R_FAILED(paused)) {
        return paused;
    }
    const Result read = svcGetThreadContext3(regs, h);
    if (R_FAILED(read)) {
        thread_let_go(h);
    }
    return read;
}

/* The return addresses of the frame chain from fp, at most `most`. */
uint32_t stall_frames(uint64_t fp, uint64_t *ret, uint32_t most);

/* stall_prof.c; the frame counts are the runtime's own, `base` the one at
   game entry. */
void prof_long_frame(uint32_t frame, uint32_t base, uint64_t ms);
void prof_new_frame(uint32_t frame);
void prof_look_again(void);
void prof_maybe_report(uint32_t frame, uint32_t base);
void prof_final(uint32_t base);
void prof_play(uint32_t frame, uint32_t base);
bool prof_wants_samples(void);
#define PROF_EVERY_NS (5ull * NS_PER_MS)
#define PROF_FROM_MS 100u /* a frame this long is sampled */

/* stall_relief.c */
extern bool g_stall_armed;       /* read by the relief's thread */
extern uint32_t g_stall_base;    /* frames presented at game entry */
void relief_final(void);
