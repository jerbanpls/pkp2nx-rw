/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Command buffers of the NVN layer. A recording writes records (op, size,
   payload) into the game's command memory, and lists them in its control
   memory as pieces and links; replay walks that list. */

#pragma once

#include <stdbool.h> /* bool */
#include <stddef.h>  /* size_t */
#include <stdint.h>

/* ---- values ---- */

/* first word of an object that is in use, and of a finalized one */
#define O2N_NVN_CMD_MAGIC 0x444D434Fu /* "OCMD" */
#define O2N_NVN_CMD_DONE  0x454E4F44u /* "DONE" */

/* A command buffer's two memories, numbered as the events that the game's
   memory callback gets. */
enum { O2N_NVN_OUT_OF_COMMAND_MEMORY, O2N_NVN_OUT_OF_CONTROL_MEMORY };

/* a control entry: kind in bits 62-63, length in words from bit 44, address
   in words below */
#define O2N_NVN_CTL_PIECE     1u /* records; the next entry follows */
#define O2N_NVN_CTL_LINK      2u /* the list goes on at the address */
#define O2N_NVN_CTL_ADDR_MASK ((1ull << 44) - 1ull)
#define O2N_NVN_CTL_LEN_MASK  ((1ull << 18) - 1ull)
#define O2N_NVN_PIECE_MAX     (((1ull << 18) - 1ull) * 8ull) /* bytes */

/* sizes, in bytes unless said */
#define O2N_NVN_CMD_MIN_DEFAULT  512u         /* the least the callback is asked for */
#define O2N_NVN_REMEMBER_MAX     (256u << 10) /* the most, by the last recording's size */
#define O2N_NVN_REC_MAX          0x10000u     /* a record with its head */
#define O2N_NVN_WALK_AHEAD       256u         /* how far a walk prefetches */
#define O2N_NVN_WALK_MAX_ENTRIES (1u << 20)   /* entries; a longer list is a loop */

/* blocks of our own for when the game gives no memory */
#define O2N_NVN_SPILL_BLOCK 1024u /* bytes of one, its head included */
#define O2N_NVN_SPILL_MAX   4096u /* blocks a command buffer can hold */

/* ---- types ---- */

/* the game's callback when memory runs out */
typedef void (*O2nNvnMemCb)(void *cmd, int event, size_t need, void *data);
/* one record of a replay */
typedef void (*O2nNvnRecFn)(void *ctx, uint32_t op, const void *payload, uint32_t size);

/* The list that is being recorded; all 0 when there is none. */
typedef struct {
    uint64_t *first;           /* its first entry, the handle of the recording */
    uint64_t waiting;          /* an ended piece's entry that is not written yet */
    uint8_t *piece;            /* start of the open piece */
} O2nNvnList;

/* Laid into the game's NvnCommandBuffer object. */
typedef struct {
    uint32_t magic;            /* O2N_NVN_CMD_MAGIC */
    uint8_t recording;         /* between begin and end */
    uint8_t spill_ok;          /* our blocks may be used */
    uint8_t spill_cmd;         /* records are in one now */
    uint8_t spill_ctl;         /* control entries are */
    uint8_t *cur;              /* next record goes here */
    uint64_t game10;           /* the game's word at 0x10, kept */
    uint8_t *end;              /* of the command memory */
    O2nNvnMemCb cb;            /* the game's callback */
    void *cb_data;             /* and its argument */
    void *dev;                 /* the device */
    uint64_t cmd_used;         /* command bytes of this recording */
    uint32_t cmd_size;         /* memory given by the game */
    uint32_t ctl_size;
    uint8_t *ctl;              /* next control entry */
    uint8_t *ctl_end;
    uint64_t ctl_used;         /* control bytes */
    void *spill;               /* our blocks, chained */
    O2nNvnList list;
    int64_t copy_row;          /* strides set for copies */
    int64_t copy_image;
    uint32_t drops;            /* records and entries lost */
    uint16_t cb_depth;         /* callbacks under way */
    uint16_t spill_used;       /* blocks taken */
    uint32_t round;            /* bytes before the last new memory */
    uint32_t last_round;       /* what the last recording needed */
} O2nNvnCmd;

/* the game reads at 0x10; the size is what the object has room for */
_Static_assert(offsetof(O2nNvnCmd, game10) == 0x10, "O2nNvnCmd game10");
_Static_assert(offsetof(O2nNvnCmd, spill) == 0x60, "O2nNvnCmd spill");
_Static_assert(offsetof(O2nNvnCmd, round) == 0x98, "O2nNvnCmd round");
_Static_assert(sizeof(O2nNvnCmd) <= 0xA0, "O2nNvnCmd size");

/* counts of the memory callback */
typedef struct {
    uint64_t calls[2];         /* by event */
    uint64_t ticks;            /* time in the callback */
    uint64_t ticks_max;        /* the longest call */
    uint64_t recordings;       /* recordings ended */
    uint64_t bytes;            /* their size */
    uint64_t raised;           /* requests made larger */
    uint64_t raised_bytes;
    uint64_t spills;           /* blocks used */
    uint64_t spill_bytes;
    uint64_t spill_fails;      /* no block to be had */
    uint64_t call_fails;       /* calls of a list that failed */
    uint64_t call_zero;        /* calls of an empty handle */
} O2nNvnCbStats;

/* what a walk found */
typedef struct {
    uint32_t records;
    uint32_t pieces;
    uint32_t links;
    int bad;                   /* 0 good, 1 entry, 2 record, 3 loop */
    uint64_t bad_at;           /* the address */
} O2nNvnWalk;

/* The recorder: its settings, set at boot before the game records, what it is
   lent, and what it counts. */
typedef struct {
    bool remember;             /* ask for the last size at once */
    bool spill;                /* use our blocks */
    bool spill_alt;            /* in turns, to compare */
    uint32_t cmd_min;          /* nvn_command_min */
    /* blocks and a clock, NULL: none */
    void *(*block_take)(void);
    void (*block_give)(void *p);
    bool (*block_ours)(const void *p);
    uint64_t (*clock)(void);
    O2nNvnCbStats stats;
} O2nNvnRecorder;

extern O2nNvnRecorder g_o2n_nvn_rec;

/* A replay can read a copy of each piece: the game may map command memory
   uncached. delta: what a payload's address needs to be where its record
   lies. */
typedef struct {
    uint8_t *copy;             /* NULL: read in place */
    size_t size;
    intptr_t *delta;
} O2nNvnReadWindow;

/* a place in a list, which goes from piece to piece */
typedef struct {
    const uint64_t *at;        /* the next entry */
    uint32_t left;             /* entries still to be read */
    uint32_t links;            /* followed so far */
} O2nNvnListIt;

/* ---- recording ---- */

/* life of a command buffer */
void o2n_nvn_cmd_init(O2nNvnCmd *c, void *dev);
void o2n_nvn_cmd_fini(O2nNvnCmd *c);
/* memory: given ahead, or on request */
void o2n_nvn_cmd_add(O2nNvnCmd *c, int which, void *mem, size_t size); /* O2N_NVN_OUT_OF_* */
void o2n_nvn_cmd_set_callback(O2nNvnCmd *c, O2nNvnMemCb cb);
void o2n_nvn_cmd_set_callback_data(O2nNvnCmd *c, void *data);
/* bytes left of it */
size_t o2n_nvn_cmd_command_free(const O2nNvnCmd *c);
size_t o2n_nvn_cmd_control_free(const O2nNvnCmd *c);
/* a recording; end returns its handle */
void o2n_nvn_cmd_begin(O2nNvnCmd *c);
uint64_t o2n_nvn_cmd_end(O2nNvnCmd *c); /* 0: there was no room for the end mark */
/* room for one record's payload, NULL when there is none */
void *o2n_nvn_cmd_put(O2nNvnCmd *c, uint32_t op, size_t payload);
void o2n_nvn_cmd_split(O2nNvnCmd *c); /* the next record begins a piece */
/* add another recording: by reference, or its records */
bool o2n_nvn_cmd_call(O2nNvnCmd *c, uint64_t handle);
/* each run of head_op records begins a piece, as in the original */
bool o2n_nvn_cmd_copy(O2nNvnCmd *c, uint64_t handle, uint32_t head_op);

/* ---- replay ---- */

O2nNvnWalk o2n_nvn_cmd_walk(uint64_t handle, O2nNvnRecFn fn, void *ctx);
/* the number of pieces in the first max entries; below 0: as o2n_nvn_cmd_next */
int32_t o2n_nvn_cmd_pieces(uint64_t handle, uint32_t max);
/* a list on its own in out: the entries of the first n pieces, and an end mark */
void o2n_nvn_cmd_flatten(uint64_t handle, uint64_t *out, int32_t n);

/* 1: the next piece's entry is in *word. 0: the list ends here. -1: it->at is
   no entry. -2: it->at is no address of one, or none is left to be read. */
static inline __attribute__((always_inline)) int
o2n_nvn_cmd_next(O2nNvnListIt *it, uint64_t *word)
{
    while (it->at && !((uintptr_t)it->at & 7u) && it->left) {
        it->left--;
        const uint64_t e = *it->at;
        if (!e) {
            return 0;
        }
        switch (e >> 62) {
        case O2N_NVN_CTL_LINK:
            it->links++;
            it->at = (const uint64_t *)(uintptr_t)((e & O2N_NVN_CTL_ADDR_MASK) << 3);
            break;
        case O2N_NVN_CTL_PIECE:
            it->at++;
            *word = e;
            return 1;
        default:
            return -1;
        }
    }
    return -2;
}

/* The records of one piece. False, with out saying where, at one that is none.
   The handler is called from one place, as it is inlined here and a second
   place doubles the replay's code. Pieces and windows are multiples of 8
   bytes, so no head is cut. */
static inline __attribute__((always_inline)) bool
o2n_nvn_cmd_read_piece(const uint8_t *piece, uint64_t len, O2nNvnRecFn fn, void *ctx,
                       const O2nNvnReadWindow *win, O2nNvnWalk *out)
{
    const bool copies = win && win->copy && win->size >= 8u;
    uint64_t done = 0;
    while (done < len) {
        const uint8_t *const from = piece + done;
        uint64_t have = len - done;
        const uint8_t *at = from;
        if (copies) {
            have = have < win->size ? have : win->size;
            __builtin_memcpy(win->copy, from, have);
            at = win->copy;
        }
        if (win && win->delta) {
            *win->delta = (intptr_t)(from - at);
        }
        uint64_t off = 0;
        while (off < have) {
            __builtin_prefetch(at + off + O2N_NVN_WALK_AHEAD); /* never faults */
            const uint32_t *const head = (const uint32_t *)(const void *)(at + off);
            const uint32_t size = head[1];
            const bool shaped = size >= 8u && !(size & 7u) && size <= O2N_NVN_REC_MAX;
            const uint8_t *payload = at + off + 8u;
            bool alone = false;
            if (__builtin_expect(!shaped || size > have - off, 0)) {
                if (!shaped || size > len - done - off) {
                    out->bad = 2;
                    out->bad_at = (uintptr_t)(from + off);
                    return false;
                }
                if (off) {
                    break; /* the next window begins with it */
                }
                alone = true; /* longer than a window: read where it lies */
                payload = from + 8u;
                if (win && win->delta) {
                    *win->delta = 0;
                }
            }
            out->records++;
            if (fn) {
                fn(ctx, head[0], payload, size - 8u);
            }
            off += size;
            if (alone) {
                break;
            }
        }
        done += off;
    }
    return true;
}

/* The walk as inline code, for the loops that replay. win NULL: in place. */
static inline __attribute__((always_inline)) void
o2n_nvn_cmd_walk_inline(uint64_t handle, O2nNvnRecFn fn, void *ctx, const O2nNvnReadWindow *win,
                        O2nNvnWalk *out)
{
    O2nNvnWalk seen = {0};
    O2nNvnListIt it = {(const uint64_t *)(uintptr_t)handle, O2N_NVN_WALK_MAX_ENTRIES, 0};
    uint64_t word;
    int got;
    while ((got = o2n_nvn_cmd_next(&it, &word)) > 0) {
        seen.pieces++;
        if (!o2n_nvn_cmd_read_piece(
                (const uint8_t *)(uintptr_t)((word & O2N_NVN_CTL_ADDR_MASK) << 3),
                (word >> 44 & O2N_NVN_CTL_LEN_MASK) << 3, fn, ctx, win, &seen)) {
            break;
        }
    }
    const bool gave_up = got == -2 && !it.left && it.at && !((uintptr_t)it.at & 7u);
    if (got == -1 || gave_up) {
        seen.bad = gave_up ? 3 : 1;
        seen.bad_at = (uintptr_t)it.at;
    }
    seen.links = it.links;
    if (win && win->delta) {
        *win->delta = 0;
    }
    if (out) {
        *out = seen;
    }
}
