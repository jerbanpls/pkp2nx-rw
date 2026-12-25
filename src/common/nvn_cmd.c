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
    c->cur = c->end = c->list.piece = NULL;
}

/* Takes the first block off the chain. The chain lies in the game's memory: NULL at its
   end, and at the first block that is not ours. */
static O2nNvnSpill *unhook_spill(O2nNvnCmd *c)
{
    O2nNvnSpill *block = c->spill;
    if (!trusted(c, block)) return NULL;
    c->spill = block->next;
    block->owner = NULL;
    return block;
}

/* Where control entries go from now on, and whether that is in one of our blocks. */
static void control_at(O2nNvnCmd *c, uint8_t *start, size_t bytes, bool ours)
{
    c->ctl = start;
    c->ctl_end = start + bytes;
    c->spill_ctl = ours;
}

static void return_spills(O2nNvnCmd *c)
{
    leave_spill(c);
    if (!c->spill) return;
    if (c->spill_ctl) control_at(c, NULL, 0, false); /* they were going into one of them */
    O2nNvnSpill *block;
    for (unsigned most = g_o2n_nvn_spill_free ? O2N_NVN_SPILL_MAX : 0;
         most && (block = unhook_spill(c)); --most) {
        forget_position_in(c, block);
        g_o2n_nvn_spill_free(block);
    }
    /* What was not ours is not looked at again. */
    c->spill = NULL;
    c->spill_used = 0;
}

/* --- life of a command buffer ---------------------------------------------- */

/* What a start takes over from the object that lies there, which may be rubbish. */
typedef struct {
    uint64_t game10;
    void *spill;
    uint32_t last_round;
    uint16_t spill_used;
    bool spill_ok;
} Kept;

static Kept kept_from(O2nNvnCmd *c)
{
    Kept kept = {.game10 = c->game10};
    const bool live = c->magic == O2N_NVN_CMD_MAGIC, done = c->magic == O2N_NVN_CMD_DONE;
    if (live || done) {
        const uint64_t wrote = c->round + c->cmd_used;
        kept.last_round = wrote < O2N_NVN_REMEMBER_MAX ? (uint32_t)wrote : O2N_NVN_REMEMBER_MAX;
    }
    /* Without a Finalize the game may still use the old recordings: their blocks stay, and
       there are no new ones. */
    kept.spill_ok = done;
    if (live) {
        leave_spill(c);
        kept.spill = c->spill;
        kept.spill_used = c->spill_used;
    }
    return kept;
}

void o2n_nvn_cmd_init(O2nNvnCmd *c, void *dev)
{
    const Kept kept = kept_from(c);
    /* Volatile, or the compiler calls memset, which uses SIMD registers. */
    volatile uint64_t *const words = (volatile uint64_t *)(void *)c;
    for (size_t i = 0; i < sizeof *c / sizeof *words; ++i) words[i] = 0;
    c->game10 = kept.game10;
    c->dev = dev;
    c->last_round = kept.last_round;
    c->spill = kept.spill;
    c->spill_used = kept.spill_used;
    c->spill_ok = kept.spill_ok;
    c->magic = O2N_NVN_CMD_MAGIC;
}

void o2n_nvn_cmd_fini(O2nNvnCmd *c)
{
    const bool live = c->magic == O2N_NVN_CMD_MAGIC;
    if (live) {
        return_spills(c);
        c->recording = 0;
        c->magic = O2N_NVN_CMD_DONE;
    }
}

void o2n_nvn_cmd_set_callback(O2nNvnCmd *c, O2nNvnMemCb cb) { c->cb = cb; }
void o2n_nvn_cmd_set_callback_data(O2nNvnCmd *c, void *data) { c->cb_data = data; }

/* --- the game's memory callback -------------------------------------------- */

/* Calls the game, and measures how long it takes if there is a clock. */
static void call_game(O2nNvnCmd *c, int event, size_t need)
{
    O2nNvnCbStats *const stats = &g_o2n_nvn_cb_stats;
    uint64_t (*const now)(void) = g_o2n_nvn_cb_clock;
    count(&stats->calls[event & 1], 1);
    const uint64_t start = now ? now() : 0;
    ++c->cb_depth;
    c->cb(c, event, need, c->cb_data);
    --c->cb_depth;
    const uint64_t took = now ? now() - start : 0;
    if (!took) return;
    count(&stats->ticks, took);
    uint64_t most = __atomic_load_n(&stats->ticks_max, __ATOMIC_RELAXED);
    while (most < took && !__atomic_compare_exchange_n(&stats->ticks_max, &most, took, true,
                                                       __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
}

static void ask_control(O2nNvnCmd *c, size_t need)
{
    if (c->cb) call_game(c, O2N_NVN_OUT_OF_CONTROL_MEMORY, need > CONTROL_MIN ? need : CONTROL_MIN);
}

static void ask_command(O2nNvnCmd *c, size_t need)
{
    if (!c->cb) return;
    if (need < g_o2n_nvn_cmd_min) need = g_o2n_nvn_cmd_min;
    /* The size of the last recording is a guess for the first request of this one only. */
    const uint32_t guess = c->last_round;
    c->last_round = 0;
    if (guess > need && g_o2n_nvn_cmd_remember) {
        need = guess;
        count(&g_o2n_nvn_cb_stats.raised, 1);
        count(&g_o2n_nvn_cb_stats.raised_bytes, need);
    }
    call_game(c, O2N_NVN_OUT_OF_COMMAND_MEMORY, need);
}

/* --- control memory -------------------------------------------------------- */

static void link_to(O2nNvnCmd *c, const void *next)
{
    if (!c->recording || !c->list.first || o2n_nvn_cmd_control_free(c) < WORD) return;
    *(uint64_t *)(void *)c->ctl = entry(O2N_NVN_CTL_LINK, next, 0);
    c->ctl += WORD;
}

static bool control_room(O2nNvnCmd *c, size_t need)
{
    if (o2n_nvn_cmd_control_free(c) >= need) return true;
    uint8_t *data = take_spill(c);
    if (data) {
        link_to(c, data);
        control_at(c, data, O2N_NVN_SPILL_DATA, true);
    } else {
        ask_control(c, need);
    }
    return o2n_nvn_cmd_control_free(c) >= need;
}

/* A piece keeps a word free behind it, for the link or the end of the list. */
static bool append(O2nNvnCmd *c, uint64_t word)
{
    if (!control_room(c, word ? 2 * WORD : WORD)) return false;
    uint64_t *const place = (uint64_t *)(void *)c->ctl;
    if (!c->list.first) c->list.first = place;
    *place = word;
    c->ctl += WORD;
    if (!c->spill_ctl) c->ctl_used += WORD;
    return true;
}

static void append_piece(O2nNvnCmd *c, uint64_t word)
{
    if (word && !append(c, word)) ++c->drops;
}

/* The entry of a piece from first up to the write position; 0 for none or an empty one. */
static uint64_t piece_entry(const O2nNvnCmd *c, const uint8_t *first)
{
    return first && first != c->cur ? entry(O2N_NVN_CTL_PIECE, first, (uint64_t)(c->cur - first)) : 0;
}

/* Writing an entry may call the game, which may come back in here: what is written is
   taken out of the object first. */
static void write_waiting(O2nNvnCmd *c)
{
    O2nNvnList *const list = &c->list;
    const uint64_t word = list->waiting;
    list->waiting = 0;
    append_piece(c, word);
}

static void write_piece(O2nNvnCmd *c)
{
    const uint8_t *const first = c->list.piece;
    c->list.piece = NULL;
    append_piece(c, piece_entry(c, first));
}

void o2n_nvn_cmd_split(O2nNvnCmd *c)
{
    if (!c->recording) return;
    write_waiting(c);
    write_piece(c);
}

void o2n_nvn_cmd_add_control(O2nNvnCmd *c, void *mem, size_t size)
{
    size_t usable;
    uint8_t *start = whole_words(mem, size, &usable);
    if (usable) link_to(c, start);
    control_at(c, start, usable, false);
    c->ctl_size = clamp32(size);
    c->ctl_used = 0;
}

/* --- command memory -------------------------------------------------------- */

/* The records so far are in memory that the object leaves now. */
static void close_round(O2nNvnCmd *c)
{
    count(&g_o2n_nvn_cb_stats.bytes, c->cmd_used);
    c->round = clamp32(c->round + c->cmd_used);
    c->cmd_used = 0;
}

void o2n_nvn_cmd_add_command(O2nNvnCmd *c, void *mem, size_t size)
{
    /* Often called from the memory callback, before the game adds control
       memory: the piece waits instead of asking for that from here. */
    const uint64_t ended = c->recording ? piece_entry(c, c->list.piece) : 0;
    if (ended) c->list.waiting = ended;
    if (c->recording) c->list.piece = NULL;
    if (c->cmd_used) close_round(c);
    leave_spill(c);
    size_t usable;
    c->cur = whole_words(mem, size, &usable);
    c->end = c->cur + usable;
    c->cmd_size = clamp32(size);
}

static bool command_room(O2nNvnCmd *c, size_t bytes)
{
    write_piece(c);
    uint8_t *data = bytes <= O2N_NVN_SPILL_DATA ? take_spill(c) : NULL;
    if (data) {
        leave_spill(c);
        c->cur = data;
        c->end = data + O2N_NVN_SPILL_DATA;
        c->spill_cmd = 1;
        return true;
    }
    ask_command(c, bytes);
    write_waiting(c);
    return o2n_nvn_cmd_command_free(c) >= bytes;
}

/* --- recording ------------------------------------------------------------- */

static void set_recording(O2nNvnCmd *c, bool on)
{
    c->list = (O2nNvnList){0};
    c->recording = on;
}

void o2n_nvn_cmd_begin(O2nNvnCmd *c)
{
    set_recording(c, true);
}

uint64_t o2n_nvn_cmd_end(O2nNvnCmd *c)
{
    if (!c->recording) return 0;
    o2n_nvn_cmd_split(c);
    /* Off before the end mark: to make room for that the game may be asked, and it must not
       find an open recording. */
    c->recording = 0;
    count(&g_o2n_nvn_cb_stats.recordings, 1);
    const bool ended = append(c, 0);
    const uint64_t handle = ended ? (uintptr_t)c->list.first : 0;
    set_recording(c, false);
    return handle;
}

/* Whether the open piece would get longer than its entry can say. */
static bool too_long_with(const O2nNvnCmd *c, size_t bytes)
{
    return c->list.piece && (size_t)(c->cur - c->list.piece) + bytes > O2N_NVN_PIECE_MAX;
}

/* The cases of o2n_nvn_cmd_put that are not everyday: something waits, the memory is full, or the
   piece is. False: there is no room. */
static __attribute__((noinline, cold)) bool prepare(O2nNvnCmd *c, size_t bytes)
{
    if (!c->recording || bytes > O2N_NVN_REC_MAX) return false;
    if (c->list.waiting) write_waiting(c);
    if (o2n_nvn_cmd_command_free(c) < bytes && !command_room(c, bytes)) return false;
    if (too_long_with(c, bytes)) write_piece(c);
    return true;
}

void *o2n_nvn_cmd_put(O2nNvnCmd *c, uint32_t op, uint32_t payload)
{
    const size_t bytes = O2N_ALIGN_UP((size_t)payload + WORD, WORD);
    const bool everyday = c->recording && bytes <= O2N_NVN_REC_MAX && !c->list.waiting &&
                          o2n_nvn_cmd_command_free(c) >= bytes && !too_long_with(c, bytes);
    if (__builtin_expect(!everyday, 0) && !prepare(c, bytes)) {
        ++c->drops;
        return NULL;
    }
    uint32_t *const record = (uint32_t *)(void *)c->cur;
    if (!c->list.piece) c->list.piece = c->cur;
    c->cur += bytes;
    c->cmd_used += c->spill_cmd ? 0 : bytes;
    record[0] = op;
    record[1] = (uint32_t)bytes;
    return record + 2;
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
