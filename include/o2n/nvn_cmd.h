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

#define O2N_NVN_CMD_MAGIC 0x434E5632u /* a live command buffer */
#define O2N_NVN_CMD_DONE  0x464E5632u /* a finalized one */

/* events of the game's memory callback */
#define O2N_NVN_OUT_OF_COMMAND_MEMORY 0
#define O2N_NVN_OUT_OF_CONTROL_MEMORY 1

/* a control entry: kind in bits 62-63, length in words from bit 44, address
   in words below */
#define O2N_NVN_CTL_PIECE     1ull /* a run of records */
#define O2N_NVN_CTL_LINK      2ull /* the list goes on elsewhere */
#define O2N_NVN_CTL_ADDR_MASK ((1ull << 44) - 1ull)
#define O2N_NVN_CTL_LEN_MASK  ((1ull << 18) - 1ull)
#define O2N_NVN_PIECE_MAX     (((1ull << 18) - 1ull) * 8ull) /* bytes */

/* sizes, in bytes unless said */
#define O2N_NVN_REC_MAX         0x10000u   /* one record */
#define O2N_NVN_CMD_MIN_DEFAULT 512u       /* least memory asked for */
#define O2N_NVN_REMEMBER_MAX    (1u << 20) /* most that is remembered */
#define O2N_NVN_WALK_AHEAD      256u       /* prefetch distance */
#define O2N_NVN_WALK_MAX_ENTRIES (1u << 22) /* a longer list is a loop */

/* blocks of our own for when the game gives no memory */
#define O2N_NVN_SPILL_BLOCK 1024u
#define O2N_NVN_SPILL_MAX   256u /* blocks */
#define O2N_NVN_SPILL_DATA  (O2N_NVN_SPILL_BLOCK - (uint32_t)sizeof(O2nNvnSpill))

/* ---- types ---- */

/* the game's callback when memory runs out */
typedef void (*O2nNvnMemCb)(void *cmdbuf, int event, size_t min_size, void *data);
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
    void *spill;               /* our blocks, O2nNvnSpill */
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

/* head of a spill block */
typedef struct O2nNvnSpill {
    struct O2nNvnSpill *next;  /* of the same owner */
    O2nNvnCmd *owner;
} O2nNvnSpill;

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

/* ---- shared state ---- */

extern O2nNvnCbStats g_o2n_nvn_cb_stats;

/* settings */
extern bool g_o2n_nvn_cmd_remember;   /* ask for the last size at once */
extern uint32_t g_o2n_nvn_cmd_min;    /* nvn_command_min */
extern bool g_o2n_nvn_cmd_spill;      /* use our blocks */
extern bool g_o2n_nvn_cmd_spill_alt;  /* in turns, to compare */

/* supplied by the caller: blocks, and a clock */
extern void *(*g_o2n_nvn_spill_alloc)(void);
extern void (*g_o2n_nvn_spill_free)(void *p);
extern bool (*g_o2n_nvn_spill_owns)(const void *p);
extern uint64_t (*g_o2n_nvn_cb_clock)(void);

/* ---- recording ---- */

/* life of a command buffer */
void o2n_nvn_cmd_init(O2nNvnCmd *c, void *dev);
void o2n_nvn_cmd_fini(O2nNvnCmd *c);
/* memory: given ahead, or on request */
void o2n_nvn_cmd_add_command(O2nNvnCmd *c, void *mem, size_t size);
void o2n_nvn_cmd_add_control(O2nNvnCmd *c, void *mem, size_t size);
void o2n_nvn_cmd_set_callback(O2nNvnCmd *c, O2nNvnMemCb cb);
void o2n_nvn_cmd_set_callback_data(O2nNvnCmd *c, void *data);
size_t o2n_nvn_cmd_command_free(const O2nNvnCmd *c);
size_t o2n_nvn_cmd_control_free(const O2nNvnCmd *c);
/* a recording; end returns its handle */
void o2n_nvn_cmd_begin(O2nNvnCmd *c);
uint64_t o2n_nvn_cmd_end(O2nNvnCmd *c);
/* room for one record's payload, NULL when there is none */
void *o2n_nvn_cmd_put(O2nNvnCmd *c, uint32_t op, uint32_t payload);
void o2n_nvn_cmd_split(O2nNvnCmd *c); /* close the open piece */
/* add another recording: by reference, or its records */
bool o2n_nvn_cmd_call(O2nNvnCmd *c, uint64_t handle);
bool o2n_nvn_cmd_copy(O2nNvnCmd *c, uint64_t handle, uint32_t head_op);

/* ---- replay ---- */

void o2n_nvn_cmd_walk(uint64_t handle, O2nNvnRecFn fn, void *ctx, O2nNvnWalk *out);
/* the number of pieces, and the list copied into out */
int32_t o2n_nvn_cmd_pieces(uint64_t handle, uint32_t max);
void o2n_nvn_cmd_flatten(uint64_t handle, uint64_t *out, int32_t n);

/* The walk as inline code, for the loops that replay. */
static inline __attribute__((always_inline)) void
o2n_nvn_cmd_walk_inline(uint64_t handle, O2nNvnRecFn fn, void *ctx, O2nNvnWalk *out) {
    O2nNvnWalk st = {0, 0, 0, 0, 0};
    uint64_t cur = handle;
    uint32_t steps = 0;

    while (cur != 0u && (cur & 7u) == 0u) {
        if (steps++ >= O2N_NVN_WALK_MAX_ENTRIES) {
            st.bad = 3;
            st.bad_at = cur;
            break;
        }
        uint64_t entry = *(const uint64_t *)(uintptr_t)cur;
        if (entry == 0u)
            break;
        uint64_t kind = entry >> 62;
        uint64_t addr = (entry & O2N_NVN_CTL_ADDR_MASK) << 3;
        if (kind == O2N_NVN_CTL_LINK) {
            st.links++;
            cur = addr;
            continue;
        }
        if (kind != O2N_NVN_CTL_PIECE) {
            st.bad = 1;
            st.bad_at = cur;
            break;
        }
        st.pieces++;
        uint64_t len = ((entry >> 44) & O2N_NVN_CTL_LEN_MASK) << 3;
        const uint8_t *p = (const uint8_t *)(uintptr_t)addr;
        uint64_t off = 0;
        while (off < len) {
            __builtin_prefetch(p + off + O2N_NVN_WALK_AHEAD); /* never faults */
            if (len - off < 8u) {
                st.bad = 2;
                st.bad_at = addr + off;
                goto done;
            }
            const uint32_t *hdr = (const uint32_t *)(const void *)(p + off);
            uint32_t op = hdr[0];
            uint32_t size = hdr[1];
            if (size < 8u || (size & 7u) != 0u || size > O2N_NVN_REC_MAX || size > len - off) {
                st.bad = 2;
                st.bad_at = addr + off;
                goto done;
            }
            st.records++;
            if (fn)
                fn(ctx, op, p + off + 8u, size - 8u);
            off += size;
        }
        cur += 8u;
    }

done:
    if (out)
        *out = st;
}

static inline __attribute__((always_inline)) void
o2n_nvn_cmd_walk_win_inline(uint64_t handle, O2nNvnRecFn fn, void *ctx,
                            uint8_t *win, size_t winsize, intptr_t *delta,
                            O2nNvnWalk *out) {
    O2nNvnWalk st = {0, 0, 0, 0, 0};
    uint64_t cur = handle;
    uint32_t steps = 0;

    while (cur != 0u && (cur & 7u) == 0u) {
        if (steps++ >= O2N_NVN_WALK_MAX_ENTRIES) {
            st.bad = 3;
            st.bad_at = cur;
            break;
        }
        uint64_t entry = *(const uint64_t *)(uintptr_t)cur;
        if (entry == 0u)
            break;
        uint64_t kind = entry >> 62;
        uint64_t addr = (entry & O2N_NVN_CTL_ADDR_MASK) << 3;
        if (kind == O2N_NVN_CTL_LINK) {
            st.links++;
            cur = addr;
            continue;
        }
        if (kind != O2N_NVN_CTL_PIECE) {
            st.bad = 1;
            st.bad_at = cur;
            break;
        }
        st.pieces++;
        uint64_t len = ((entry >> 44) & O2N_NVN_CTL_LEN_MASK) << 3;
        const uint8_t *src = (const uint8_t *)(uintptr_t)addr;
        uint64_t pos = 0;
        while (pos < len) {
            size_t chunk = (size_t)(len - pos);
            const uint8_t *base;
            if (win && winsize >= 8u) {
                if (chunk > winsize)
                    chunk = winsize;
                __builtin_memcpy(win, src + pos, chunk);
                base = win;
                if (delta)
                    *delta = (intptr_t)((src + pos) - base);
            } else {
                base = src + pos;
                if (delta)
                    *delta = 0;
            }
            /* The handler is inlined into this loop, so there is exactly one
               call to it: a second one doubles the replay code. Pieces and
               windows are multiples of 8 bytes, so a header is never split. */
            size_t off = 0;
            bool in_place = false;
            while (off < chunk && !in_place) {
                __builtin_prefetch(base + off + O2N_NVN_WALK_AHEAD); /* never faults */
                const uint32_t *hdr = (const uint32_t *)(const void *)(base + off);
                const uint8_t *payload = base + off + 8u;
                uint32_t size = hdr[1];
                bool odd = size < 8u || (size & 7u) != 0u || size > O2N_NVN_REC_MAX;
                if (__builtin_expect(odd || size > chunk - off, 0)) {
                    if (odd || size > len - (pos + off)) {
                        st.bad = 2;
                        st.bad_at = addr + pos + off;
                        goto done;
                    }
                    if (off != 0u)
                        break; /* the next window starts at this record */
                    in_place = true; /* longer than a window: read where it lies */
                    payload = src + pos + 8u;
                    if (delta)
                        *delta = 0;
                }
                st.records++;
                if (fn)
                    fn(ctx, hdr[0], payload, size - 8u);
                off += size;
            }
            pos += off;
        }
        cur += 8u;
    }

done:
    if (delta)
        *delta = 0;
    if (out)
        *out = st;
}
