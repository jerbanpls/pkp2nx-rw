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

#define O2N_COMMIT_PAGE 0x1000u
/* the size of a chunk: 4 KiB to 2 MiB */
#define O2N_COMMIT_MIN_SHIFT 12u
#define O2N_COMMIT_MAX_SHIFT 21u
#define O2N_COMMIT_TOP_PCS 64u /* the assembly has the table's size too */
/* A map without memory waits this often, and this long each time. */
#define O2N_COMMIT_OOM_TRIES 400u
#define O2N_COMMIT_OOM_WAIT_NS 5000000ull
/* And all of them together, those that a give-back ended too: other threads may
   take what comes back each time. */
#define O2N_COMMIT_OOM_MOST_NS 6000000000ull

/* results of a failed map after which waiting can help, and one more */
#define O2N_COMMIT_RC_LIMIT 0x10801u      /* the process is at its memory limit */
#define O2N_COMMIT_RC_NOMEM 0xd001u       /* the kernel has no memory, or no room to note it */
#define O2N_COMMIT_RC_ARB_CHANGED 0xfa01u /* a wait on an address: its value was another one */

/* special values of a chunk's compression record */
#define O2N_ZREC_BUSY 0xffffffffu  /* a thread is working on it */
#define O2N_ZREC_PROBE 0xfffffffeu /* hidden from the game, its memory still there */

/* ---- callbacks ---- */

/* maps or unmaps; 0 or a result code */
typedef uint32_t (*O2nCommitMapFn)(uint64_t addr, uint64_t size);
/* below 0: could not be read */
typedef int (*O2nAllZeroFn)(const void *p, size_t n);
/* a part that has memory, to be filled with zeros */
typedef void (*O2nCommitFillFn)(uint64_t addr, uint64_t size);

/* what taking memory back and giving it again needs from the system */
typedef struct {
    bool (*plain)(uint64_t addr, uint64_t size);
    uint32_t (*protect)(uint64_t addr, uint64_t size, bool writable); /* 0 or a result code */
    O2nCommitMapFn unmap;
    O2nAllZeroFn all_zero;
    O2nCommitMapFn map;                  /* memory again; only the give-back asks for it */
} O2nReclaimOps;

typedef enum {
    O2N_RECLAIM_DONE,      /* the memory went back */
    O2N_RECLAIM_BUSY,      /* not looked at: in use, or not plain memory */
    O2N_RECLAIM_NOT_ZERO,  /* something is in it */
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
_Static_assert(sizeof(O2nCommitPc) == 32 && offsetof(O2nCommitPc, count) == 8 &&
               offsetof(O2nCommitPc, lr) == 16, "O2nCommitPc assembly offsets");

/* What a lazy heap is made of. */
typedef struct {
    uint64_t base, cap;        /* its range, cap the largest size */
    uint32_t shift;            /* log2 of the chunk size */
    uint64_t *bitmap;          /* a bit per chunk, all 0 (bitmap_words) */
    O2nCommitMapFn map, unmap; /* give a chunk memory, take it away */
} O2nCommitPlan;

typedef struct {
    /* up to filling: also read and written by the fault handler */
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
    O2nCommitPc pcs[O2N_COMMIT_TOP_PCS];     /* who faulted */
    uint32_t oom_want;          /* threads waiting for memory */
    uint32_t oom_gen;           /* grows when memory is freed */
    uint64_t oom_waits;
    uint32_t *zrec;             /* compression records, or NULL */
    uint64_t *holes;            /* chunks that lost pages, or NULL */
    uint64_t filling;           /* refills under way */

    /* from here on: C only */
    O2nCommitPc retired[O2N_COMMIT_TOP_PCS]; /* those that fault no more */
    uint64_t retired_other;
    uint64_t other_seen;
    uint64_t cap;               /* largest limit */
    uint64_t pre;               /* chunks mapped ahead of a fault */
    uint64_t dropped;           /* chunks unmapped on request */
    O2nCommitMapFn map, unmap;
    uint64_t reclaimed;         /* chunks taken back */
    uint32_t oom_empty;         /* passes for a failed map that found nothing */
    uint32_t (*zin)(uint64_t addr);  /* decompress a chunk */
    void (*zdrop)(uint64_t idx);     /* forget its record */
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
O2N_COMMIT_AT(holes, 0x878);
O2N_COMMIT_AT(filling, 0x880);
#undef O2N_COMMIT_AT

extern O2nCommit g_o2n_commit;   /* the game's heap (commit_boot.c) */
extern bool g_o2n_oom_wake;      /* setting memory_wait_wake: waits end when memory comes back */
extern uint64_t g_o2n_oom_woken; /* waits that did */
extern uint64_t g_o2n_oom_late;  /* maps given up after O2N_COMMIT_OOM_MOST_NS */

static inline bool o2n_commit_rc_waits(uint32_t rc) {
    return rc == O2N_COMMIT_RC_LIMIT || rc == O2N_COMMIT_RC_NOMEM;
}

/* ---- set up and release ---- */

/* bitmap_words says how large the bitmap must be */
size_t o2n_commit_bitmap_words(uint64_t cap, uint32_t shift);
/* false for a plan that cannot be; else a heap that is off, with limit 0 */
bool o2n_commit_init(O2nCommit *c, const O2nCommitPlan *plan);
/* a second bitmap: chunks that lost pages */
void o2n_commit_set_holes(O2nCommit *c, uint64_t *holes);
/* unmaps everything; the first failure's result */
uint32_t o2n_commit_release(O2nCommit *c);

/* ---- mapping ---- */

/* How a range got its memory: rc 0, or the result of the first chunk without. */
typedef struct {
    uint64_t chunk;
    uint32_t rc;
} O2nCommitTry;

/* Back a range with memory; range also notes a failure for the reports. */
O2nCommitTry o2n_commit_try_range(O2nCommit *c, uint64_t addr, uint64_t size);
uint32_t o2n_commit_range(O2nCommit *c, uint64_t addr, uint64_t size);
void o2n_commit_note_fail(O2nCommit *c, O2nCommitTry failed);
/* the same for chunk idx, which is mapped but lost pages; `map` does it */
uint32_t o2n_commit_refill(O2nCommit *c, uint64_t idx, O2nCommitMapFn map);
/* count a chunk that was just mapped; false if it was counted */
bool o2n_commit_mark(O2nCommit *c, uint64_t idx);
/* unmap the chunk at addr */
uint32_t o2n_commit_drop(O2nCommit *c, uint64_t addr);
/* give one back if it holds only zeros */
O2nReclaimResult o2n_commit_reclaim(O2nCommit *c, uint64_t addr, uint64_t size,
                                    const O2nReclaimOps *ops);

/* ---- waiting for memory ---- */

/* both on g_o2n_commit, the one heap that threads wait for */
bool o2n_commit_oom_wait(void);
/* A map's waits, all 0 at first. False: it has waited long enough, and gives up. */
typedef struct {
    uint64_t from;              /* the first one's tick */
    uint32_t tries;
} O2nOomPatience;
bool o2n_commit_oom_again(O2nOomPatience *p);
void o2n_commit_oom_freed(void);

/* ---- questions ---- */

bool o2n_commit_inside(const O2nCommit *c, uint64_t addr); /* below the current size */
bool o2n_commit_mapped(const O2nCommit *c, uint64_t addr);
/* false: the chunk lost pages that a read would bring back */
bool o2n_commit_whole(const O2nCommit *c, uint64_t addr);
/* bytes of a range that need memory, and that have it */
uint64_t o2n_commit_unmapped(const O2nCommit *c, uint64_t addr, uint64_t size);
uint64_t o2n_commit_mapped_bytes(const O2nCommit *c, uint64_t addr, uint64_t size);
uint64_t o2n_commit_bytes(const O2nCommit *c); /* of all mapped chunks */

/* ---- zero memory ---- */

/* reads and copies that survive a fault */
int o2n_safe_all_zero(const void *p, size_t n);          /* an O2nAllZeroFn; multiples of 8 */
int o2n_safe_copy(void *dst, const void *src, size_t n); /* 0, or below; n: a multiple of 16 */
/* zero pages in the chunk at addr, -1 if unknown */
int32_t o2n_commit_zero_pages(const O2nCommit *c, uint64_t addr, uint32_t page,
                              O2nAllZeroFn all_zero);
/* what runs of zero pages are looked for, and who is told of one */
typedef struct {
    uint32_t min_pages;         /* shorter runs are not told */
    O2nAllZeroFn all_zero;
    void (*found)(void *ctx, uint64_t addr, uint64_t size);
    void *ctx;
} O2nZeroSearch;
/* all zero pages of the chunk at addr, -1: it has no memory */
int32_t o2n_commit_zero_runs(const O2nCommit *c, uint64_t addr, const O2nZeroSearch *search);
/* zeroes the parts of a range that have memory */
uint64_t o2n_commit_zero_fill(const O2nCommit *c, uint64_t addr, uint64_t size,
                              O2nCommitFillFn fill);

/* A walk over the mapped chunks, each once: from *cursor to the end and round to
   there. *cursor is always where a later walk goes on. */
typedef struct {
    const O2nCommit *heap;
    uint64_t *cursor;
    uint64_t chunks;            /* of the heap when the walk began */
    uint64_t at, left;          /* the next chunk number, and how many to look at */
} O2nCommitWalk;
O2nCommitWalk o2n_commit_walk(const O2nCommit *c, uint64_t *cursor);
/* the next one's address; false at the end */
bool o2n_commit_walk_next(O2nCommitWalk *w, uint64_t *addr);

/* ---- reports ---- */

/* Places that faulted, most faults first. The caller gives at and room. */
typedef struct {
    O2nCommitPc *at;
    uint32_t room, n;
    uint64_t other;             /* faults at places that no table has */
} O2nCommitPcList;
/* since the start, or since the last call */
void o2n_commit_top_pcs(const O2nCommit *c, O2nCommitPcList *top);
void o2n_commit_window_pcs(O2nCommit *c, O2nCommitPcList *top);
