/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/*
 * NVN as the game calls it, on the game's own threads.
 *
 * Those threads have no libnx thread state. So there are no libnx and no
 * newlib calls here, and memory is copied and set with o2n_mem*. Everything
 * that needs libnx or deko3d is done by the service thread (nvn_dk.c), which
 * o2n_gfx_run asks and post() hands work to. Of deko3d only the image layout
 * and descriptor functions are called, which call nothing else; the
 * Makefile's check of game thread symbols makes sure of it.
 *
 * NVN passes floats, so this file is compiled with floating point and must
 * not run inside the SVC gate.
 *
 * An NVN function that is not in the table at the end stops the game with
 * its name in the log when it is called (gfx.c). A command that can be
 * recorded but not replayed is an OP_UNSUPPORTED: the replay counts those and
 * logs the first.
 */

#include <deko3d.h>
#include <stdbool.h>
#include <switch/arm/counter.h>
#include <switch/kernel/svc.h>
#include <switch/result.h>
#include <stdint.h>

#include "nvn_priv.h"
#include "nvn_premap.h"
#include "o2n/budget.h"
#include "o2n/blocklinear.h"
#include "o2n/codec.h"
#include "o2n/commit.h"
#include "o2n/config.h"
#include "o2n/donespans.h"
#include "o2n/gfx.h"
#include "o2n/fpsblock.h"
#include "o2n/log.h"
#include "o2n/nvn_cmd.h"
#include "o2n/nvn_fmt.h"
#include "o2n/nvn_state.h"
#include "o2n/nvn_vmap.h"
#include "o2n/gate.h"
#include "o2n/levelshift.h"
#include "o2n/livesize.h"
#include "o2n/pgate.h"
#include "o2n/rpace.h"
#include "o2n/util.h"

/* Counts that both sides share: what the memory pools hold, for the log, and
   how many runs of virtual pools are mapped (nvn_vpool.c counts,
   nvnMemoryPoolFinalize reads). */
NvnCensus g_nvn_census[NVN_CENSUS_POOLS];
uint32_t g_nvn_vp_runs;
/* Every object the runtime keeps for the game's NVN, by slot. */
NvnState g_nvn;

/* A full barrier for the data of all CPU cores. */
static inline void all_cores_see(void)
{
    __asm__ volatile("dsb ish" ::: "memory");
}

/* Clean and invalidate the CPU's lines over [addr, addr + size). Written out
   here because game threads make no libnx calls (armDCacheFlush). */
static void dcache_flush(const void *addr, uint64_t size)
{
    enum { LINE = 64 };
    const uintptr_t start = (uintptr_t)addr, stop = start + size;
    all_cores_see(); /* what other cores wrote there goes out, too */
    for (uintptr_t line = start & ~(uintptr_t)(LINE - 1); line < stop; line += LINE) {
        __asm__ volatile("dc civac, %0" ::"r"(line) : "memory");
    }
    all_cores_see(); /* the GPU is told only after the lines are in memory */
}

/* Lines that are written once per place in the code, from any thread. */
#define LOG_ONCE(level, ...)                                                                       \
    do {                                                                                           \
        static bool said_;                                                                         \
        if (!__atomic_exchange_n(&said_, true, __ATOMIC_RELAXED)) {                                \
            level(__VA_ARGS__);                                                                    \
        }                                                                                          \
    } while (0)
#define ONCE(...) LOG_ONCE(O2N_ERR, __VA_ARGS__)       /* something is wrong or missing */
#define NOTE_ONCE(...) LOG_ONCE(O2N_INFO, __VA_ARGS__) /* handled, but good to know */
/* What an NVN function does first: the log shows how far a game came. */
#define FIRST_CALL() LOG_ONCE(O2N_INFO, "NVN: first call of %s", __func__) /* its name here is NVN's */
/* For those where the name alone does not say it. */
#define FIRST(what) LOG_ONCE(O2N_INFO, "NVN: first call of " what)
/* The same for the first `most` times. */
#define LOG_SOME(most, level, ...)                                                                 \
    do {                                                                                           \
        static uint32_t lines_;                                                                    \
        if (__atomic_fetch_add(&lines_, 1, __ATOMIC_RELAXED) < (most)) {                           \
            level(__VA_ARGS__);                                                                    \
        }                                                                                          \
    } while (0)

/* Whether event n of a kind gets a line: the first ones all do, then those at
   the powers of two. */
static bool log_due(uint64_t n, uint64_t first)
{
    return n <= first || (n & (n - 1)) == 0;
}

/* The game's thread, by its TLS address: one register read, no kernel call. */
static uint64_t tls_self(void)
{
    uint64_t tls;
    __asm__("mrs %0, tpidrro_el0" : "=r"(tls));
    return tls;
}

#include "nvn/formats.c"
#include "nvn/post.c"
#include "nvn/addresses.c"
#include "nvn/watch.c"
#include "nvn/tiled.c"
#include "nvn/tiled_hidden.c"
#include "nvn/device.c"
#include "nvn/pools.c"
#include "nvn/texels.c"
#include "nvn/descriptors.c"
#include "nvn/shader_keys.c"
#include "nvn/programs.c"
#include "nvn/gate_steps.c"
#include "nvn/frame_trace.c"
#include "nvn/present.c"
#include "nvn/records.c"
#include "nvn/state.c"
#include "nvn/copies.c"
#include "nvn/rest.c"
#include "nvn/table.c"
