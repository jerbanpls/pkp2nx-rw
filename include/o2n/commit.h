/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Memory for the lazy heap, given chunk by chunk as it is first used. A bitmap
   records which chunks are mapped; the fault handler (in assembly) and the
   system call gate both fill it, so the start of O2nCommit is fixed. */

#pragma once

#include <stdbool.h> /* bool */
#include <stddef.h>  /* size_t, offsetof */
#include <stdint.h>

/* ---- limits ---- */

#define O2N_COMMIT_PAGE        0x1000u
#define O2N_COMMIT_MIN_SHIFT   12           /* 4 KiB chunks */
#define O2N_COMMIT_MAX_SHIFT   21           /* 2 MiB chunks */
#define O2N_COMMIT_TOP_PCS     64           /* faulting places counted */
#define O2N_COMMIT_REPEAT_MAX  8            /* faults on one place in a row */
#define O2N_COMMIT_OOM_TRIES   400u         /* waits for memory, */
#define O2N_COMMIT_OOM_WAIT_NS 5000000ull   /* each this long */

/* results of a failed map after which waiting can help, and one more */
#define O2N_COMMIT_RC_LIMIT       0x10801u  /* resource limit */
#define O2N_COMMIT_RC_NOMEM       0xd001u   /* out of memory */
#define O2N_COMMIT_RC_ARB_CHANGED 0xfa01u   /* address value changed */

/* special values of a chunk's compression record */
#define O2N_ZREC_BUSY  0xffffffffu          /* being compressed */
#define O2N_ZREC_PROBE 0xfffffffeu          /* on probation, needs no memory */

/* ---- callbacks ---- */

/* maps or unmaps; 0 or a result code */
typedef uint32_t (*O2nCommitMapFn)(uint64_t addr, uint64_t size);
/* below 0: could not be read */
typedef int (*O2nAllZeroFn)(const void *p, size_t n);
/* a range to fill with zeros, and a run of zero pages */
typedef void (*O2nCommitFillFn)(void *ctx, uint64_t addr, uint64_t size);
typedef void (*O2nCommitRunFn)(void *ctx, uint64_t addr, uint64_t size);
/* one mapped chunk of a scan */
typedef bool (*O2nCommitChunkFn)(void *ctx, uint64_t addr);

/* what reclaiming needs from the system */
typedef struct {
    bool (*plain)(uint64_t addr, uint64_t size);
    uint32_t (*protect)(uint64_t addr, uint64_t size, bool writable);
    O2nCommitMapFn unmap;
    O2nAllZeroFn all_zero;
} O2nReclaimOps;

typedef enum {
    O2N_RECLAIM_DONE,      /* memory returned */
    O2N_RECLAIM_BUSY,      /* in use, try later */
    O2N_RECLAIM_NOT_ZERO,  /* holds data */
    O2N_RECLAIM_FAILED     /* a call failed */
} O2nReclaimResult;

/* ---- state ---- */

/* How often one instruction faulted. */
typedef struct {
    uint64_t pc;           /* the instruction */
    uint64_t count;        /* faults */
    uint64_t lr;           /* its caller */
    uint64_t seen;         /* count at the last report */
} O2nCommitPc;
_Static_assert(sizeof(O2nCommitPc) == 32, "O2nCommitPc size");

typedef struct {
    /* up to zrec: also read and written by the fault handler */
    uint64_t base;              /* of the heap */
    uint64_t limit;             /* its current size */
    uint64_t *bitmap;           /* a bit per mapped chunk */
    uint32_t shift;             /* log2 of the chunk size */
    uint32_t enabled;
    uint64_t chunks;            /* mapped now */
    uint64_t faults;
    uint64_t repeats;           /* faults on mapped chunks */
    uint32_t fail_rc;           /* first failed map: result */
    uint32_t fail_count;        /* failed maps */
    uint64_t fail_addr;         /* and address */
    uint64_t pc_other;          /* faults beyond the table */
    uint64_t repeat_far;        /* address of the last repeat */
    uint32_t repeat_run;        /* repeats of it in a row */
    uint32_t gave_up;
    O2nCommitPc pcs[O2N_COMMIT_TOP_PCS];
    uint32_t oom_want;          /* threads waiting for memory */
    uint32_t oom_gen;           /* grows when memory is freed */
    uint64_t oom_waits;
    uint32_t *zrec;             /* compression records, or NULL */

    /* from here on: C only */
    O2nCommitPc retired[O2N_COMMIT_TOP_PCS]; /* counts already reported */
    uint64_t retired_other;
    uint64_t other_seen;
    uint64_t cap;               /* largest limit */
    uint64_t pre;               /* chunks mapped ahead of a fault */
    uint64_t dropped;           /* chunks unmapped on request */
    O2nCommitMapFn map;
    uint64_t *holes;            /* chunks that lost pages */
    uint64_t reclaimed;         /* chunks taken back */
    uint32_t oom_empty;
    uint32_t (*zin)(uint64_t addr);  /* decompress a chunk */
    void (*zdrop)(uint64_t idx);     /* forget its record */
    uint32_t filling;           /* refills under way */
} O2nCommit;

/* the offsets the assembly uses */
#define O2N_COMMIT_AT(field, offset) \
    _Static_assert(offsetof(O2nCommit, field) == (offset), "O2nCommit." #field)
O2N_COMMIT_AT(base, 0x00);
O2N_COMMIT_AT(limit, 0x08);
O2N_COMMIT_AT(bitmap, 0x10);
O2N_COMMIT_AT(shift, 0x18);
O2N_COMMIT_AT(enabled, 0x1c);
O2N_COMMIT_AT(chunks, 0x20);
O2N_COMMIT_AT(faults, 0x28);
O2N_COMMIT_AT(repeats, 0x30);
O2N_COMMIT_AT(fail_rc, 0x38);
O2N_COMMIT_AT(fail_count, 0x3c);
O2N_COMMIT_AT(fail_addr, 0x40);
O2N_COMMIT_AT(pc_other, 0x48);
O2N_COMMIT_AT(repeat_far, 0x50);
O2N_COMMIT_AT(repeat_run, 0x58);
O2N_COMMIT_AT(gave_up, 0x5c);
O2N_COMMIT_AT(pcs, 0x60);
O2N_COMMIT_AT(oom_want, 0x860);
O2N_COMMIT_AT(oom_gen, 0x864);
O2N_COMMIT_AT(oom_waits, 0x868);
O2N_COMMIT_AT(zrec, 0x870);
#undef O2N_COMMIT_AT

extern O2nCommit g_o2n_commit;
extern uint8_t g_o2n_oom_wake;   /* set_oom_wake() */
extern uint64_t g_o2n_oom_woken; /* waits ended by a wake */

static inline bool o2n_commit_rc_waits(uint32_t rc) {
    return rc == O2N_COMMIT_RC_LIMIT || rc == O2N_COMMIT_RC_NOMEM;
}

/* ---- set up and release ---- */

/* bitmap_words says how large the bitmap must be */
size_t o2n_commit_bitmap_words(uint64_t cap, uint32_t shift);
bool o2n_commit_init(O2nCommit *c, uint64_t base, uint64_t cap, uint32_t shift,
                     uint64_t *bitmap, O2nCommitMapFn map);
/* a second bitmap: chunks that lost pages */
void o2n_commit_set_holes(O2nCommit *c, uint64_t *holes);
/* unmaps everything */
uint32_t o2n_commit_release(O2nCommit *c, O2nCommitMapFn unmap);

/* ---- mapping ---- */

/* Back a range with memory. try_range says where it failed, range notes it. */
uint32_t o2n_commit_try_range(O2nCommit *c, uint64_t addr, uint64_t size,
                              uint64_t *failed);
uint32_t o2n_commit_range(O2nCommit *c, uint64_t addr, uint64_t size);
void o2n_commit_note_fail(O2nCommit *c, uint64_t chunk, uint32_t rc);
/* count a chunk that was just mapped; false if it was counted */
bool o2n_commit_mark(O2nCommit *c, uint64_t idx);
/* unmap the chunk at addr */
uint32_t o2n_commit_drop(O2nCommit *c, uint64_t addr, O2nCommitMapFn unmap);
/* give one back if it holds only zeros */
O2nReclaimResult o2n_commit_reclaim(O2nCommit *c, uint64_t addr, uint64_t size,
                                    const O2nReclaimOps *ops);

/* ---- waiting for memory ---- */

bool o2n_commit_oom_wait(O2nCommit *c);
void o2n_commit_oom_freed(O2nCommit *c);
/* wake the waiters instead of letting them poll */
void o2n_commit_set_oom_wake(bool on);
bool o2n_commit_oom_wake(void);

/* ---- questions ---- */

bool o2n_commit_inside(const O2nCommit *c, uint64_t addr);
bool o2n_commit_mapped(const O2nCommit *c, uint64_t addr);
bool o2n_commit_has_holes(const O2nCommit *c, uint64_t addr);
/* bytes of a range that need memory, and that have it */
uint64_t o2n_commit_unmapped(const O2nCommit *c, uint64_t addr, uint64_t size);
uint64_t o2n_commit_mapped_bytes(const O2nCommit *c, uint64_t addr, uint64_t size);
uint64_t o2n_commit_bytes(const O2nCommit *c); /* of the whole heap */

/* ---- zero memory ---- */

/* reads and copies that survive a fault */
int o2n_safe_all_zero(const void *p, size_t n);
int o2n_safe_copy(void *dst, const void *src, size_t n);
/* zero pages in the chunk at addr, -1 if unknown */
int32_t o2n_commit_zero_pages(const O2nCommit *c, uint64_t addr, uint32_t page,
                              O2nAllZeroFn all_zero);
/* runs of at least min_pages zero pages in it */
int32_t o2n_commit_zero_runs(const O2nCommit *c, uint64_t addr, uint32_t min_pages,
                             O2nAllZeroFn all_zero, O2nCommitRunFn cb, void *ctx);
/* zeroes the parts of a range that have memory */
uint64_t o2n_commit_zero_fill(const O2nCommit *c, uint64_t addr, uint64_t size,
                              O2nCommitFillFn fill, void *ctx);
/* walks mapped chunks from *cursor */
uint64_t o2n_commit_scan(const O2nCommit *c, uint64_t *cursor,
                         O2nCommitChunkFn fn, void *ctx);

/* ---- reports ---- */

/* The places that faulted most: since the start, or since the last call. */
uint32_t o2n_commit_top_pcs(const O2nCommit *c, O2nCommitPc *out, uint32_t n,
                            uint64_t *other);
uint32_t o2n_commit_window_pcs(O2nCommit *c, O2nCommitPc *out, uint32_t n,
                               uint64_t *other);
