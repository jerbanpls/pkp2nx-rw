// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Command buffer recording. This runs on game threads for every draw, so it
// calls neither libc nor SIMD code. The record and list formats, and what the
// counters mean to the game, are in o2n/nvn_cmd.h.
#include <o2n/nvn_cmd.h>
#include <o2n/util.h>

O2nNvnCbStats g_o2n_nvn_cb_stats;
bool g_o2n_nvn_cmd_remember, g_o2n_nvn_cmd_spill, g_o2n_nvn_cmd_spill_alt;
uint32_t g_o2n_nvn_cmd_min = O2N_NVN_CMD_MIN_DEFAULT;
void *(*g_o2n_nvn_spill_alloc)(void);
void (*g_o2n_nvn_spill_free)(void *);
bool (*g_o2n_nvn_spill_owns)(const void *);
uint64_t (*g_o2n_nvn_cb_clock)(void);

enum { WORD = 8, CONTROL_MIN = 256 };

static void count(uint64_t *total, uint64_t n)
{
    __atomic_fetch_add(total, n, __ATOMIC_RELAXED);
}

static uint32_t clamp32(uint64_t n) { return n < UINT32_MAX ? (uint32_t)n : UINT32_MAX; }

static uint64_t entry(uint64_t kind, const void *p, uint64_t bytes)
{
    return kind << 62 | (bytes / WORD) << 44 | (uintptr_t)p / WORD;
}

static const uint64_t *follow(uint64_t link)
{
    return (const uint64_t *)(uintptr_t)((link & O2N_NVN_CTL_ADDR_MASK) * WORD);
}

size_t o2n_nvn_cmd_command_free(const O2nNvnCmd *c)
{
    return c->cur && c->end > c->cur ? (size_t)(c->end - c->cur) : 0;
}

size_t o2n_nvn_cmd_control_free(const O2nNvnCmd *c)
{
    return c->ctl && c->ctl_end > c->ctl ? (size_t)(c->ctl_end - c->ctl) : 0;
}

/* The whole words inside a block the game gave. */
static uint8_t *whole_words(void *mem, size_t size, size_t *usable)
{
    size_t skip = -(uintptr_t)mem % WORD;
    *usable = size > skip ? (size - skip) / WORD * WORD : 0;
    return (uint8_t *)mem + skip;
}

/* --- spill blocks ---------------------------------------------------------- */

static void leave_spill(O2nNvnCmd *c)
{
    if (!c->spill_cmd) return;
    c->spill_cmd = 0;
    if (c->cur && c->end)
        count(&g_o2n_nvn_cb_stats.spill_bytes, O2N_NVN_SPILL_DATA - (uint64_t)(c->end - c->cur));
}

static uint8_t *take_spill(O2nNvnCmd *c)
{
    if (!c->spill_ok || !__atomic_load_n(&g_o2n_nvn_cmd_spill, __ATOMIC_RELAXED)) return NULL;
    O2nNvnSpill *block = NULL;
    if (g_o2n_nvn_spill_alloc && c->spill_used < O2N_NVN_SPILL_MAX) block = g_o2n_nvn_spill_alloc();
    if (!block) {
        count(&g_o2n_nvn_cb_stats.spill_fails, 1);
        return NULL;
    }
    block->next = c->spill;
    block->owner = c;
    c->spill = block;
    ++c->spill_used;
    count(&g_o2n_nvn_cb_stats.spills, 1);
    return (uint8_t *)(block + 1);
}

/* The list head sits in the game's memory: a block is believed only when it
   is aligned, ours, and names this command buffer. */
static bool trusted(const O2nNvnCmd *c, const O2nNvnSpill *b)
{
    if (!b || (uintptr_t)b % 16) return false;
    if (g_o2n_nvn_spill_owns && !g_o2n_nvn_spill_owns(b)) return false;
    return b->owner == c;
}

/* The write position does not stay inside a block that is given back. */
static void forget_position_in(O2nNvnCmd *c, O2nNvnSpill *block)
{
    const uint8_t *from = (const uint8_t *)(block + 1), *to = from + O2N_NVN_SPILL_DATA;
    if (c->cur < from || c->cur > to) return;
    c->cur = c->end = c->piece = NULL;
}

static void return_spills(O2nNvnCmd *c)
{
    leave_spill(c);
    O2nNvnSpill *head = c->spill;
    if (!head) return;
    /* Control memory taken from a block goes with the blocks. */
    if (c->spill_ctl) {
        c->spill_ctl = 0;
        c->ctl_end = c->ctl = NULL;
    }
    /* The list lies in the game's memory: bounded, and ended at the first block not ours. */
    for (unsigned given = 0; given != O2N_NVN_SPILL_MAX; ++given) {
        if (!g_o2n_nvn_spill_free || !trusted(c, head)) break;
        O2nNvnSpill *const rest = head->next;
        forget_position_in(c, head);
        head->owner = NULL;
        g_o2n_nvn_spill_free(head);
        head = rest;
    }
    c->spill_used = 0;
    c->spill = NULL;
}

/* --- life of a command buffer ---------------------------------------------- */

void o2n_nvn_cmd_init(O2nNvnCmd *c, void *dev)
{
    bool done = c->magic == O2N_NVN_CMD_DONE, live = c->magic == O2N_NVN_CMD_MAGIC;
    uint64_t wrote = done || live ? (uint64_t)c->round + c->cmd_used : 0;
    uint64_t game = c->game10;
    /* Without a Finalize the game may still use the old recordings. */
    void *spill = NULL;
    uint16_t spills = 0;
    if (live) {
        leave_spill(c);
        spill = c->spill;
        spills = c->spill_used;
    }
    /* Volatile, or the compiler calls memset, which uses SIMD registers. */
    volatile uint32_t *word = (volatile uint32_t *)(void *)c;
    for (size_t i = 0; i < sizeof *c / sizeof *word; ++i) word[i] = 0;
    c->magic = O2N_NVN_CMD_MAGIC;
    c->dev = dev;
    c->game10 = game;
    c->spill = spill;
    c->spill_used = spills;
    c->spill_ok = done;
    c->last_round = wrote < O2N_NVN_REMEMBER_MAX ? (uint32_t)wrote : O2N_NVN_REMEMBER_MAX;
}

void o2n_nvn_cmd_fini(O2nNvnCmd *c)
{
    if (c->magic != O2N_NVN_CMD_MAGIC) return;
    return_spills(c);
    c->recording = 0;
    c->magic = O2N_NVN_CMD_DONE;
}

void o2n_nvn_cmd_set_callback(O2nNvnCmd *c, O2nNvnMemCb cb) { c->cb = cb; }
void o2n_nvn_cmd_set_callback_data(O2nNvnCmd *c, void *data) { c->cb_data = data; }

/* --- the game's memory callback -------------------------------------------- */

static void ask_game(O2nNvnCmd *c, int event, size_t need)
{
    O2nNvnCbStats *stats = &g_o2n_nvn_cb_stats;
    if (!c->cb) return;
    bool command = event == O2N_NVN_OUT_OF_COMMAND_MEMORY;
    size_t least = command ? g_o2n_nvn_cmd_min : CONTROL_MIN;
    if (need < least) need = least;
    if (command) {
        if (g_o2n_nvn_cmd_remember && need < c->last_round) {
            need = c->last_round;
            count(&stats->raised, 1);
            count(&stats->raised_bytes, need);
        }
        c->last_round = 0;
    }
    count(&stats->calls[event & 1], 1);
    uint64_t (*clock)(void) = g_o2n_nvn_cb_clock;
    uint64_t start = clock ? clock() : 0;
    ++c->cb_depth;
    c->cb(c, event, need, c->cb_data);
    --c->cb_depth;
    if (!clock) return;
    uint64_t took = clock() - start;
    count(&stats->ticks, took);
    uint64_t most = __atomic_load_n(&stats->ticks_max, __ATOMIC_RELAXED);
    while (most < took && !__atomic_compare_exchange_n(&stats->ticks_max, &most, took, true,
                                                       __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
}

/* --- control memory -------------------------------------------------------- */

static void link_to(O2nNvnCmd *c, const void *next)
{
    if (!c->recording || !c->handle || o2n_nvn_cmd_control_free(c) < WORD) return;
    *(uint64_t *)(void *)c->ctl = entry(O2N_NVN_CTL_LINK, next, 0);
    c->ctl += WORD;
}

static bool control_room(O2nNvnCmd *c, size_t need)
{
    if (o2n_nvn_cmd_control_free(c) >= need) return true;
    uint8_t *data = take_spill(c);
    if (data) {
        link_to(c, data);
        c->ctl = data;
        c->ctl_end = data + O2N_NVN_SPILL_DATA;
        c->spill_ctl = 1;
    } else {
        ask_game(c, O2N_NVN_OUT_OF_CONTROL_MEMORY, need);
    }
    return o2n_nvn_cmd_control_free(c) >= need;
}

/* A piece keeps a word free behind it, for the link or the end of the list. */
static bool append(O2nNvnCmd *c, uint64_t word)
{
    if (!control_room(c, word ? 2 * WORD : WORD)) return false;
    if (!c->handle) c->handle = (uint64_t *)(void *)c->ctl;
    *(uint64_t *)(void *)c->ctl = word;
    c->ctl += WORD;
    if (!c->spill_ctl) c->ctl_used += WORD;
    return true;
}

static void append_piece(O2nNvnCmd *c, uint64_t word)
{
    if (word && !append(c, word)) ++c->drops;
}

/* Ends the open piece and returns its list entry, 0 for an empty one. */
static uint64_t finish_piece(O2nNvnCmd *c)
{
    const uint8_t *first = c->piece;
    c->piece = NULL;
    return first && c->cur != first ? entry(O2N_NVN_CTL_PIECE, first, (uint64_t)(c->cur - first)) : 0;
}

static void write_pending(O2nNvnCmd *c)
{
    uint64_t word = c->pending;
    c->pending = 0;
    append_piece(c, word);
}

void o2n_nvn_cmd_split(O2nNvnCmd *c)
{
    if (!c->recording) return;
    write_pending(c);
    append_piece(c, finish_piece(c));
}

void o2n_nvn_cmd_add_control(O2nNvnCmd *c, void *mem, size_t size)
{
    size_t usable;
    uint8_t *start = whole_words(mem, size, &usable);
    if (usable) link_to(c, start);
    c->ctl = start;
    c->ctl_end = start + usable;
    c->ctl_size = clamp32(size);
    c->ctl_used = 0;
    c->spill_ctl = 0;
}

/* --- command memory -------------------------------------------------------- */

void o2n_nvn_cmd_add_command(O2nNvnCmd *c, void *mem, size_t size)
{
    /* Often called from the memory callback, before the game adds control
       memory: the piece waits instead of asking for that from here. */
    if (c->recording) {
        uint64_t word = finish_piece(c);
        if (word) c->pending = word;
    }
    if (c->cmd_used) {
        count(&g_o2n_nvn_cb_stats.bytes, c->cmd_used);
        c->round = clamp32((uint64_t)c->round + c->cmd_used);
    }
    leave_spill(c);
    size_t usable;
    c->cur = whole_words(mem, size, &usable);
    c->end = c->cur + usable;
    c->cmd_size = clamp32(size);
    c->cmd_used = 0;
}

static bool command_room(O2nNvnCmd *c, size_t bytes)
{
    append_piece(c, finish_piece(c));
    uint8_t *data = bytes <= O2N_NVN_SPILL_DATA ? take_spill(c) : NULL;
    if (data) {
        leave_spill(c);
        c->cur = data;
        c->end = data + O2N_NVN_SPILL_DATA;
        c->spill_cmd = 1;
        return true;
    }
    ask_game(c, O2N_NVN_OUT_OF_COMMAND_MEMORY, bytes);
    write_pending(c);
    return o2n_nvn_cmd_command_free(c) >= bytes;
}

/* --- recording ------------------------------------------------------------- */

void o2n_nvn_cmd_begin(O2nNvnCmd *c)
{
    c->recording = 1;
    c->handle = NULL;
    c->piece = NULL;
    c->pending = 0;
}

uint64_t o2n_nvn_cmd_end(O2nNvnCmd *c)
{
    if (!c->recording) return 0;
    o2n_nvn_cmd_split(c);
    c->recording = 0;
    count(&g_o2n_nvn_cb_stats.recordings, 1);
    uint64_t handle = append(c, 0) ? (uintptr_t)c->handle : 0;
    c->handle = NULL;
    return handle;
}

void *o2n_nvn_cmd_put(O2nNvnCmd *c, uint32_t op, uint32_t payload)
{
    size_t bytes = ((size_t)payload + 2 * WORD - 1) / WORD * WORD;
    if (__builtin_expect(!c->recording || bytes > O2N_NVN_REC_MAX, 0)) goto dropped;
    if (__builtin_expect(c->pending != 0, 0)) write_pending(c);
    if (__builtin_expect(o2n_nvn_cmd_command_free(c) < bytes, 0) && !command_room(c, bytes)) goto dropped;
    if (__builtin_expect(c->piece && (size_t)(c->cur - c->piece) + bytes > O2N_NVN_PIECE_MAX, 0))
        append_piece(c, finish_piece(c));
    if (!c->piece) c->piece = c->cur;
    uint32_t *header = (uint32_t *)(void *)c->cur;
    header[0] = op;
    header[1] = (uint32_t)bytes;
    c->cur += bytes;
    if (!c->spill_cmd) c->cmd_used += bytes;
    return header + 2;
dropped:
    ++c->drops;
    return NULL;
}

/* --- finished lists -------------------------------------------------------- */

void o2n_nvn_cmd_walk(uint64_t handle, O2nNvnRecFn fn, void *ctx, O2nNvnWalk *out)
{
    o2n_nvn_cmd_walk_inline(handle, fn, ctx, out);
}

/* Steps to the next piece: 1 with it in *word, 0 at the end, -1 for an entry
   that is none, -2 when *budget entries were read. */
static int next_piece(const uint64_t **at, uint32_t *budget, uint64_t *word)
{
    while (*at && !((uintptr_t)*at % WORD) && *budget) {
        --*budget;
        uint64_t e = **at;
        if (!e) return 0;
        if (e >> 62 == O2N_NVN_CTL_LINK) {
            *at = follow(e);
            continue;
        }
        if (e >> 62 != O2N_NVN_CTL_PIECE) return -1;
        ++*at;
        *word = e;
        return 1;
    }
    return -2;
}

int32_t o2n_nvn_cmd_pieces(uint64_t handle, uint32_t max)
{
    if (!handle) return 0;
    const uint64_t *at = (const uint64_t *)(uintptr_t)handle;
    uint64_t word;
    int32_t pieces = 0;
    int more;
    while ((more = next_piece(&at, &max, &word)) > 0) ++pieces;
    return more ? more : pieces;
}

void o2n_nvn_cmd_flatten(uint64_t handle, uint64_t *out, int32_t n)
{
    const uint64_t *at = (const uint64_t *)(uintptr_t)handle;
    uint32_t budget = O2N_NVN_WALK_MAX_ENTRIES;
    uint64_t word;
    for (; n > 0 && next_piece(&at, &budget, &word) > 0; --n) *out++ = word;
    *out = 0;
}

static bool counted(bool ok, uint64_t handle)
{
    if (!ok) {
        count(&g_o2n_nvn_cb_stats.call_fails, 1);
        if (!handle) count(&g_o2n_nvn_cb_stats.call_zero, 1);
    }
    return ok;
}

bool o2n_nvn_cmd_call(O2nNvnCmd *c, uint64_t handle)
{
    int more = -1;
    if (c->recording && handle && !(handle % WORD)) {
        o2n_nvn_cmd_split(c);
        const uint64_t *at = (const uint64_t *)(uintptr_t)handle;
        uint32_t budget = O2N_NVN_WALK_MAX_ENTRIES;
        uint64_t word;
        while ((more = next_piece(&at, &budget, &word)) > 0) {
            if (!append(c, word)) {
                ++c->drops;
                break;
            }
        }
    }
    return counted(more == 0, handle);
}

typedef struct {
    O2nNvnCmd *to;
    uint32_t head, last;
    bool ok;
} Copy;

static void copy_record(void *ctx, uint32_t op, const void *payload, uint32_t size)
{
    Copy *copy = ctx;
    if (op == copy->head && copy->last != op) o2n_nvn_cmd_split(copy->to);
    copy->last = op;
    void *dst = o2n_nvn_cmd_put(copy->to, op, size);
    if (dst) o2n_memcpy(dst, payload, size);
    else copy->ok = false;
}

bool o2n_nvn_cmd_copy(O2nNvnCmd *c, uint64_t handle, uint32_t head_op)
{
    bool ok = false;
    if (c->recording && handle && !(handle % WORD)) {
        Copy copy = {.to = c, .head = head_op, .last = ~head_op, .ok = true};
        O2nNvnWalk walk;
        o2n_nvn_cmd_walk(handle, copy_record, &copy, &walk);
        ok = copy.ok && !walk.bad;
    }
    return counted(ok, handle);
}
