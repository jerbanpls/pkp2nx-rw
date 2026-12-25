/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What the two movie players (movie*.c for movie::Decoder, vdec*.c for
   nn::codec) do in the same way. Each has threads of the game that do the
   bookkeeping and one worker that runs libvpx. All of this may run on a game
   thread: system calls at most, no C library. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <switch/arm/counter.h>
#include <switch/kernel/svc.h>
#include <switch/result.h>
#include <switch/types.h>

#include "o2n/spin.h"

/* Time since the console was started, in ns. */
static inline uint64_t vpx_now(void) {
    return armTicksToNs(armGetSystemTick());
}

/* --- waking a thread --------------------------------------------------------- */

/* A thread looks at the count, looks for work, and sleeps while the count is
   still the same: a ring in between is not missed. */
typedef struct {
    uint32_t rings;
} VpxBell;

static inline void vpx_ring(VpxBell *b) {
    __atomic_add_fetch(&b->rings, 1u, __ATOMIC_RELEASE);
    svcSignalToAddress(&b->rings, SignalType_Signal, 0, -1);
}

static inline uint32_t vpx_heard(const VpxBell *b) {
    return __atomic_load_n(&b->rings, __ATOMIC_ACQUIRE);
}

static inline void vpx_sleep(VpxBell *b, uint32_t heard) {
    svcWaitForAddress(&b->rings, ArbitrationType_WaitIfEqual, (s32)heard, -1);
}

/* A player's worker, as its other threads see it. */
typedef struct {
    VpxBell work;
    bool up; /* it was started; without it nothing would ever be decoded */
} VpxWorker;

static inline bool vpx_worker_runs(const VpxWorker *w) {
    return __atomic_load_n(&w->up, __ATOMIC_ACQUIRE);
}

/* --- asking the worker for something ------------------------------------------ */

/* One request of a decoder at a time: `turn` is held from before what belongs to
   it is written until its answer was read. The worker makes `want` 0 again. */
typedef struct {
    O2nSpin turn;
    uint32_t want;
} VpxAsk;

static inline void vpx_ask(VpxAsk *a, uint32_t want, VpxWorker *of) {
    __atomic_store_n(&a->want, want, __ATOMIC_RELEASE);
    vpx_ring(&of->work);
}

/* What is asked for; 0: nothing, or it is done. */
static inline uint32_t vpx_asked(const VpxAsk *a) {
    return __atomic_load_n(&a->want, __ATOMIC_ACQUIRE);
}

/* Waits a second at most. False if that went by, or if it was done already. */
static inline bool vpx_ask_wait(VpxAsk *a, uint32_t want) {
    return R_SUCCEEDED(
        svcWaitForAddress(&a->want, ArbitrationType_WaitIfEqual, (s32)want, 1000000000));
}

static inline void vpx_ask_done(VpxAsk *a) {
    __atomic_store_n(&a->want, 0u, __ATOMIC_RELEASE);
    svcSignalToAddress(&a->want, SignalType_Signal, 0, -1);
}

/* --- memory and colours of pictures -------------------------------------------- */

typedef struct {
    uint8_t *at; /* NULL: none, and cap is 0 */
    uint32_t cap;
} VpxRoom;

typedef struct {
    bool bt709; /* else BT.601 */
    bool full;  /* 0 to 255, not 16 to 235 */
} VpxColours;

/* --- for the log ---------------------------------------------------------------- */

/* Things each decoder says once. A player's own begin at VPX_TOLD_OWN. */
enum { VPX_TOLD_DECODE, VPX_TOLD_LAYOUT, VPX_TOLD_SIZE, VPX_TOLD_NO_MEMORY, VPX_TOLD_OWN };

/* True the first time for each `what`. */
static inline bool vpx_first(uint32_t *told, unsigned what) {
    const uint32_t bit = 1u << what;
    return !(__atomic_fetch_or(told, bit, __ATOMIC_RELAXED) & bit);
}

/* The packets a decoder decoded, and the time that took. */
typedef struct {
    uint64_t packets, ns, longest;
    uint64_t to_nv12; /* ns to turn the pictures into NV12 */
} VpxTally;

static inline void vpx_tally(VpxTally *t, uint64_t ns) {
    t->packets++;
    t->ns += ns;
    t->longest = t->longest < ns ? ns : t->longest;
}

/* A mean time in ms with two decimals, for VPX_MS. */
#define VPX_MS "%lu.%02lu"
typedef struct {
    unsigned long ms, part;
} VpxMs;

static inline VpxMs vpx_mean(uint64_t ns, uint64_t count) {
    const uint64_t hundredths = (count ? ns / count : ns) / 10000u;
    return (VpxMs){(unsigned long)(hundredths / 100u), (unsigned long)(hundredths % 100u)};
}
