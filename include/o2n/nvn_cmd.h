/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_NVN_CMD_MAGIC 0x434E5632u
#define O2N_NVN_CMD_DONE 0x464E5632u
#define O2N_NVN_OUT_OF_COMMAND_MEMORY 0
#define O2N_NVN_OUT_OF_CONTROL_MEMORY 1
#define O2N_NVN_CTL_PIECE 1ull
#define O2N_NVN_CTL_LINK 2ull
#define O2N_NVN_PIECE_MAX (((1ull << 18) - 1ull) * 8ull)
#define O2N_NVN_REC_MAX 0x10000u
#define O2N_NVN_SPILL_BLOCK 1024u
#define O2N_NVN_SPILL_DATA (O2N_NVN_SPILL_BLOCK - (uint32_t)sizeof(O2nNvnSpill))
#define O2N_NVN_SPILL_MAX 256u
#define O2N_NVN_REMEMBER_MAX (1u << 20)
#define O2N_NVN_CMD_MIN_DEFAULT 512u
#define O2N_NVN_WALK_AHEAD 256u
#define O2N_NVN_CTL_ADDR_MASK ((1ull << 44) - 1ull)
#define O2N_NVN_CTL_LEN_MASK ((1ull << 18) - 1ull)
#define O2N_NVN_WALK_MAX_ENTRIES (1u << 22)

typedef void (*O2nNvnMemCb)(void *cmdbuf, int event, size_t min_size, void *data);

typedef struct {
    uint32_t magic;
    uint8_t recording;
    uint8_t spill_ok;
    uint8_t spill_cmd;
    uint8_t spill_ctl;
    uint8_t *cur;
    uint64_t game10;
    uint8_t *end;
    uint8_t *piece;
    O2nNvnMemCb cb;
    void *cb_data;
    void *dev;
    uint64_t cmd_used;
    uint32_t cmd_size;
    uint32_t ctl_size;
    uint8_t *ctl;
    uint8_t *ctl_end;
    uint64_t ctl_used;
    void *spill;
    uint64_t *handle;
    uint64_t pending;
    int64_t copy_row;
    int64_t copy_image;
    uint32_t drops;
    uint16_t cb_depth;
    uint16_t spill_used;
    uint32_t round;
    uint32_t last_round;
} O2nNvnCmd;

_Static_assert(offsetof(O2nNvnCmd, game10) == 0x10 &&
               offsetof(O2nNvnCmd, spill) == 0x68 &&
               offsetof(O2nNvnCmd, round) == 0x98 &&
               sizeof(O2nNvnCmd) <= 0xA0,
               "O2nNvnCmd layout");

typedef struct O2nNvnSpill {
    struct O2nNvnSpill *next;
    O2nNvnCmd *owner;
} O2nNvnSpill;

typedef struct {
    uint64_t calls[2];
    uint64_t ticks;
    uint64_t ticks_max;
    uint64_t recordings;
    uint64_t bytes;
    uint64_t raised;
    uint64_t raised_bytes;
    uint64_t spills;
    uint64_t spill_bytes;
    uint64_t spill_fails;
    uint64_t call_fails;
    uint64_t call_zero;
} O2nNvnCbStats;

typedef void (*O2nNvnRecFn)(void *ctx, uint32_t op, const void *payload, uint32_t size);

typedef struct {
    uint32_t records;
    uint32_t pieces;
    uint32_t links;
    int bad;
    uint64_t bad_at;
} O2nNvnWalk;

extern O2nNvnCbStats g_o2n_nvn_cb_stats;
extern bool g_o2n_nvn_cmd_remember;
extern uint32_t g_o2n_nvn_cmd_min;
extern bool g_o2n_nvn_cmd_spill;
extern bool g_o2n_nvn_cmd_spill_alt;
extern void *(*g_o2n_nvn_spill_alloc)(void);
extern void (*g_o2n_nvn_spill_free)(void *p);
extern bool (*g_o2n_nvn_spill_owns)(const void *p);
extern uint64_t (*g_o2n_nvn_cb_clock)(void);

void o2n_nvn_cmd_init(O2nNvnCmd *c, void *dev);
void o2n_nvn_cmd_fini(O2nNvnCmd *c);
void o2n_nvn_cmd_set_callback(O2nNvnCmd *c, O2nNvnMemCb cb);
void o2n_nvn_cmd_set_callback_data(O2nNvnCmd *c, void *data);
void o2n_nvn_cmd_add_command(O2nNvnCmd *c, void *mem, size_t size);
void o2n_nvn_cmd_add_control(O2nNvnCmd *c, void *mem, size_t size);
void o2n_nvn_cmd_begin(O2nNvnCmd *c);
uint64_t o2n_nvn_cmd_end(O2nNvnCmd *c);
void *o2n_nvn_cmd_put(O2nNvnCmd *c, uint32_t op, uint32_t payload);
bool o2n_nvn_cmd_call(O2nNvnCmd *c, uint64_t handle);
bool o2n_nvn_cmd_copy(O2nNvnCmd *c, uint64_t handle, uint32_t head_op);
void o2n_nvn_cmd_split(O2nNvnCmd *c);
size_t o2n_nvn_cmd_command_free(const O2nNvnCmd *c);
size_t o2n_nvn_cmd_control_free(const O2nNvnCmd *c);
void o2n_nvn_cmd_walk(uint64_t handle, O2nNvnRecFn fn, void *ctx, O2nNvnWalk *out);
int32_t o2n_nvn_cmd_pieces(uint64_t handle, uint32_t max);
void o2n_nvn_cmd_flatten(uint64_t handle, uint64_t *out, int32_t n);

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
