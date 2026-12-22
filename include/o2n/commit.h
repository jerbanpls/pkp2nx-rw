/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_COMMIT_TOP_PCS 64
#define O2N_COMMIT_MIN_SHIFT 12
#define O2N_COMMIT_MAX_SHIFT 21
#define O2N_COMMIT_REPEAT_MAX 8
#define O2N_COMMIT_OOM_WAIT_NS 5000000ull
#define O2N_COMMIT_OOM_TRIES 400u
#define O2N_ZREC_BUSY 0xffffffffu
#define O2N_ZREC_PROBE 0xfffffffeu
#define O2N_COMMIT_RC_LIMIT 0x10801u
#define O2N_COMMIT_RC_NOMEM 0xd001u
#define O2N_COMMIT_RC_ARB_CHANGED 0xfa01u
#define O2N_COMMIT_PAGE 0x1000u

typedef enum {
    O2N_RECLAIM_DONE = 0,
    O2N_RECLAIM_BUSY,
    O2N_RECLAIM_NOT_ZERO,
    O2N_RECLAIM_FAILED
} O2nReclaimResult;

typedef struct {
    uint64_t pc;
    uint64_t count;
    uint64_t lr;
    uint64_t seen;
} O2nCommitPc;
_Static_assert(sizeof(O2nCommitPc) == 32, "O2nCommitPc size");

typedef uint32_t (*O2nCommitMapFn)(uint64_t addr, uint64_t size);

typedef struct {
    uint64_t base;
    uint64_t limit;
    uint64_t *bitmap;
    uint32_t shift;
    uint32_t enabled;
    uint64_t chunks;
    uint64_t faults;
    uint64_t repeats;
    uint32_t fail_rc;
    uint32_t fail_count;
    uint64_t fail_addr;
    uint64_t pc_other;
    uint64_t repeat_far;
    uint32_t repeat_run;
    uint32_t gave_up;
    O2nCommitPc pcs[O2N_COMMIT_TOP_PCS];
    uint32_t oom_want;
    uint32_t oom_gen;
    uint64_t oom_waits;
    uint32_t *zrec;

    O2nCommitPc retired[O2N_COMMIT_TOP_PCS];
    uint64_t retired_other;
    uint64_t other_seen;
    uint64_t cap;
    uint64_t pre;
    uint64_t dropped;
    O2nCommitMapFn map;
    uint64_t *holes;
    uint64_t reclaimed;
    uint32_t oom_empty;
    uint32_t (*zin)(uint64_t addr);
    void (*zdrop)(uint64_t idx);
    uint32_t filling;
} O2nCommit;

_Static_assert(offsetof(O2nCommit, base) == 0x00 &&
               offsetof(O2nCommit, limit) == 0x08 &&
               offsetof(O2nCommit, bitmap) == 0x10 &&
               offsetof(O2nCommit, shift) == 0x18 &&
               offsetof(O2nCommit, enabled) == 0x1c &&
               offsetof(O2nCommit, chunks) == 0x20 &&
               offsetof(O2nCommit, faults) == 0x28 &&
               offsetof(O2nCommit, repeats) == 0x30 &&
               offsetof(O2nCommit, fail_rc) == 0x38 &&
               offsetof(O2nCommit, fail_count) == 0x3c &&
               offsetof(O2nCommit, fail_addr) == 0x40 &&
               offsetof(O2nCommit, pc_other) == 0x48 &&
               offsetof(O2nCommit, repeat_far) == 0x50 &&
               offsetof(O2nCommit, repeat_run) == 0x58 &&
               offsetof(O2nCommit, gave_up) == 0x5c &&
               offsetof(O2nCommit, pcs) == 0x60 &&
               offsetof(O2nCommit, oom_want) == 0x860 &&
               offsetof(O2nCommit, oom_gen) == 0x864 &&
               offsetof(O2nCommit, oom_waits) == 0x868 &&
               offsetof(O2nCommit, zrec) == 0x870,
               "O2nCommit assembly offsets");

typedef int (*O2nAllZeroFn)(const void *p, size_t n);
typedef void (*O2nCommitFillFn)(void *ctx, uint64_t addr, uint64_t size);
typedef void (*O2nCommitRunFn)(void *ctx, uint64_t addr, uint64_t size);
typedef bool (*O2nCommitChunkFn)(void *ctx, uint64_t addr);

typedef struct {
    bool (*plain)(uint64_t addr, uint64_t size);
    uint32_t (*protect)(uint64_t addr, uint64_t size, bool writable);
    O2nCommitMapFn unmap;
    O2nAllZeroFn all_zero;
} O2nReclaimOps;

extern O2nCommit g_o2n_commit;
extern uint8_t g_o2n_oom_wake;
extern uint64_t g_o2n_oom_woken;

static inline bool o2n_commit_rc_waits(uint32_t rc) {
    return rc == O2N_COMMIT_RC_LIMIT || rc == O2N_COMMIT_RC_NOMEM;
}

size_t o2n_commit_bitmap_words(uint64_t cap, uint32_t shift);
bool o2n_commit_init(O2nCommit *c, uint64_t base, uint64_t cap, uint32_t shift,
                     uint64_t *bitmap, O2nCommitMapFn map);
bool o2n_commit_inside(const O2nCommit *c, uint64_t addr);
bool o2n_commit_mapped(const O2nCommit *c, uint64_t addr);
uint32_t o2n_commit_range(O2nCommit *c, uint64_t addr, uint64_t size);
uint32_t o2n_commit_try_range(O2nCommit *c, uint64_t addr, uint64_t size,
                              uint64_t *failed);
void o2n_commit_note_fail(O2nCommit *c, uint64_t chunk, uint32_t rc);
bool o2n_commit_oom_wait(O2nCommit *c);
void o2n_commit_oom_freed(O2nCommit *c);
void o2n_commit_set_oom_wake(bool on);
bool o2n_commit_oom_wake(void);
uint64_t o2n_commit_unmapped(const O2nCommit *c, uint64_t addr, uint64_t size);
uint64_t o2n_commit_mapped_bytes(const O2nCommit *c, uint64_t addr, uint64_t size);
int o2n_safe_all_zero(const void *p, size_t n);
int o2n_safe_copy(void *dst, const void *src, size_t n);
int32_t o2n_commit_zero_pages(const O2nCommit *c, uint64_t addr, uint32_t page,
                              O2nAllZeroFn all_zero);
uint64_t o2n_commit_zero_fill(const O2nCommit *c, uint64_t addr, uint64_t size,
                              O2nCommitFillFn fill, void *ctx);
uint32_t o2n_commit_drop(O2nCommit *c, uint64_t addr, O2nCommitMapFn unmap);
void o2n_commit_set_holes(O2nCommit *c, uint64_t *holes);
bool o2n_commit_has_holes(const O2nCommit *c, uint64_t addr);
int32_t o2n_commit_zero_runs(const O2nCommit *c, uint64_t addr, uint32_t min_pages,
                             O2nAllZeroFn all_zero, O2nCommitRunFn cb, void *ctx);
uint64_t o2n_commit_scan(const O2nCommit *c, uint64_t *cursor,
                         O2nCommitChunkFn fn, void *ctx);
O2nReclaimResult o2n_commit_reclaim(O2nCommit *c, uint64_t addr, uint64_t size,
                                    const O2nReclaimOps *ops);
bool o2n_commit_mark(O2nCommit *c, uint64_t idx);
uint64_t o2n_commit_bytes(const O2nCommit *c);
uint32_t o2n_commit_release(O2nCommit *c, O2nCommitMapFn unmap);
uint32_t o2n_commit_top_pcs(const O2nCommit *c, O2nCommitPc *out, uint32_t n,
                            uint64_t *other);
uint32_t o2n_commit_window_pcs(O2nCommit *c, O2nCommitPc *out, uint32_t n,
                               uint64_t *other);
