/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What the game prints, and what a probe finds in its registers. hook_asm.s
   comes here on the game's own threads, so there is no C library and no
   floating point, and memory is asked about before it is read. */

#include <switch/arm/counter.h>
#include <switch/kernel/svc.h>
#include <switch/types.h>

#include "o2n/codec.h"
#include "o2n/gamelog.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/log.h"
#include "o2n/romfs_io.h"
#include "o2n/util.h"

#include "word_lock.h"

#define TICKS_PER_MS 19200u
#define PLACE_TEXT 48u         /* "module+0xoffset" and the like */
#define DUMP_ROW 0x20u
#define DUMP_SHOWN 0x40u       /* bytes of a dump written out; of more, a hash */
#define NEAR_DUMP 0x400000ull  /* reads of files that went this close to one are told */
#define PAGE 0x1000u

/* Registers in a row in memory, from x<first> on. */
typedef struct {
    const uint64_t *value;
    uint32_t first, count;
} Regs;

/* One probe. Boot fills in the upper half, the hits change the lower. */
typedef struct {
    O2nPatch place;
    O2nPeekCond cond;
    O2nPeek value;
    bool has_cond;
    bool has_value;  /* log new values in place of registers */

    uint32_t seen_lock; /* word_lock.h: around nseen and seen */
    uint32_t hits;
    uint32_t passed; /* hits for which cond held */
    uint32_t nseen;  /* one more than O2N_PROBE_VALUES: that was told */
    uint64_t seen[O2N_PROBE_VALUES];
} Probe;

static uint32_t g_probes;
static Probe g_probe[O2N_PROBE_SLOTS];

/* Dumps for lines of the game and for probes, by the place they name. */
static uint32_t g_dumps;
static O2nPeek g_dump[O2N_PEEK_MAX];

static uint32_t g_lines;        /* the game has printed */
static uint32_t g_dumped_lines; /* of them with a dump */

/* Slots that the runtime put there for itself: the function may look at the
   register and change it. The first with the slot's number is run. */
static struct {
    uint32_t slot; /* O2N_PROBE_SLOTS: none */
    uint32_t reg;
    void (*const run)(uint64_t *reg);
} g_job[O2N_PROBE_JOBS] = {
    [O2N_PROBE_GATE] = {.slot = O2N_PROBE_SLOTS, .run = o2n_nvn_present_gate},
    [O2N_PROBE_LOAD] = {.slot = O2N_PROBE_SLOTS, .run = o2n_nvn_scene_gpu_time},
    [O2N_PROBE_STEPS] = {.slot = O2N_PROBE_SLOTS, .run = o2n_nvn_frame_steps},
};

/* The count with this one. */
static uint32_t count(uint32_t *counter)
{
    return __atomic_add_fetch(counter, 1u, __ATOMIC_RELAXED);
}

static void place_text(const O2nPatch *place, char out[PLACE_TEXT])
{
    o2n_snprintf(out, PLACE_TEXT, "%s+0x%x", place->module, place->offset);
}

/* ---- Dumps ---- */

/* An O2nPeekRead. The address may be odd, and need not be plain memory. */
static bool load_word(void *ctx, uint64_t addr, uint64_t *out)
{
    (void)ctx;
    uint64_t word = 0;
    if (!o2n_gate_readable(addr, sizeof(word))) {
        return false;
    }
    const volatile uint8_t *byte = (const volatile uint8_t *)(uintptr_t)addr;
    for (uint32_t shift = 0; shift < 64; shift += 8) {
        word |= (uint64_t)*byte++ << shift;
    }
    *out = word;
    return true;
}

static void dump_row(uint64_t addr, uint32_t row, uint32_t end)
{
    char text[16 + DUMP_ROW / 8 * 17]; /* "+0x..:", then " " and 16 digits each */
    int len = o2n_snprintf(text, sizeof(text), "+0x%02x:", row);
    for (uint32_t at = row; at < end; at += 8) {
        uint64_t word;
        const bool there = load_word(NULL, addr + at, &word);
        len += there ? o2n_snprintf(text + len, sizeof(text) - len, " %016lx", (unsigned long)word)
                     : o2n_snprintf(text + len, sizeof(text) - len, " ????????????????");
    }
    O2N_INFO("game:     %s", text);
}

/* Up to the first page that cannot be read. */
static void dump_hash(uint64_t addr, uint32_t size)
{
    O2nSha256 sha;
    uint8_t digest[32];
    char text[2 * sizeof(digest) + 1];
    uint32_t done = 0, part;
    o2n_sha256_init(&sha);
    for (; done < size; done += part) {
        part = PAGE - (uint32_t)((addr + done) % PAGE);
        if (part > size - done) {
            part = size - done;
        }
        if (!o2n_gate_readable(addr + done, part)) {
            break;
        }
        o2n_sha256_update(&sha, (const void *)(uintptr_t)(addr + done), part);
    }
    o2n_sha256_final(&sha, digest);
    for (uint32_t i = 0; i < sizeof(digest); i++) {
        o2n_snprintf(text + 2 * i, 3, "%02x", digest[i]);
    }
    O2N_INFO("game:     sha256 of 0x%x readable bytes of 0x%x: %s", done, size, text);
}

static void dump(const O2nPeek *d, const Regs *regs, bool with_reads)
{
    uint64_t addr;
    uint32_t failed;
    const uint32_t reg = d->reg - regs->first; /* huge for one before the first */
    if (reg >= regs->count) {
        O2N_INFO("game:   dump %s: x%u is not known here", d->text, d->reg);
        return;
    }
    if (!o2n_peek_eval(d, regs->value[reg], load_word, NULL, &addr, &failed)) {
        O2N_INFO("game:   dump %s: load %u failed", d->text, failed + 1);
        return;
    }

    MemoryInfo mem;
    u32 page;
    o2n_memset(&mem, 0, sizeof(mem)); /* what is told if the kernel says nothing */
    svcQueryMemory(&mem, &page, addr);
    O2N_INFO("game:   dump %s: 0x%lx (memory state 0x%x, attr 0x%x, perm %u)", d->text,
             (unsigned long)addr, mem.type, mem.attr, mem.perm);

    const uint32_t shown = d->size < DUMP_SHOWN ? d->size : DUMP_SHOWN;
    for (uint32_t row = 0; row < shown; row += DUMP_ROW) {
        dump_row(addr, row, shown - row < DUMP_ROW ? shown : row + DUMP_ROW);
    }
    if (d->size > shown) {
        dump_hash(addr, d->size);
        if (with_reads) {
            o2n_romfs_io_log_recent(addr < NEAR_DUMP ? 0 : addr - NEAR_DUMP, addr + NEAR_DUMP, 24,
                                    8);
        }
    }
}

/* From number i on, the first dump for a place; g_dumps if there is none. A
   dump's text begins with its place and a space (o2n_peek_parse). */
static uint32_t next_dump(uint32_t i, const char *place)
{
    const size_t len = o2n_strlen(place);
    while (i < g_dumps && !(o2n_strncmp(g_dump[i].text, place, len) == 0 &&
                            g_dump[i].text[len] == ' ')) {
        i++;
    }
    return i;
}

static void dump_all(const char *place, const Regs *regs, bool with_reads)
{
    for (uint32_t i = 0; (i = next_dump(i, place)) < g_dumps; i++) {
        dump(&g_dump[i], regs, with_reads);
    }
}

/* ---- The game's log function ---- */

/* A va_list as the AArch64 procedure call standard lays it out. */
typedef struct {
    const void *stack;       /* the next argument there */
    const void *gr_top;      /* end of the saved x registers */
    const void *vr_top;      /* and of the saved q registers */
    int32_t gr_offs, vr_offs; /* bytes left before those ends, negative */
} ArgList;

_Static_assert(sizeof(ArgList) == sizeof(__builtin_va_list), "layout of va_list");

#define ARG_REGS 7u /* x1 to x7 */

uint32_t o2n_game_log_count(void)
{
    return __atomic_load_n(&g_lines, __ATOMIC_RELAXED);
}

void o2n_game_log_set_peeks(const O2nPeek *peeks, uint32_t n)
{
    g_dumps = 0;
    while (g_dumps < n && g_dumps < O2N_PEEK_MAX) {
        g_dump[g_dumps++] = *peeks++;
    }
}

/* The message, without the line ends after it. */
static void format_line(char *out, size_t size, const char *format, const uint64_t *arg_regs,
                        uint64_t sp)
{
    const ArgList list = {
        .stack = (const void *)(uintptr_t)sp,
        .gr_top = arg_regs + ARG_REGS,
        .vr_top = (const void *)(uintptr_t)sp,
        .gr_offs = -(int32_t)(ARG_REGS * sizeof(*arg_regs)),
        .vr_offs = 0, /* the q registers were not saved */
    };
    __builtin_va_list args;
    o2n_memcpy(&args, &list, sizeof(args));
    o2n_vsnprintf(out, size, format, args);
    for (char *end = out + o2n_strlen(out); end > out && (end[-1] == '\n' || end[-1] == '\r');) {
        *--end = '\0';
    }
}

/* From hook_asm.s: arg_regs has x1 to x7, saved_regs x19 to x28. */
void o2n_game_log_frame(const char *format, const uint64_t *arg_regs, const uint64_t *saved_regs,
                        uint64_t lr, uint64_t sp)
{
    char from[PLACE_TEXT], text[400];
    const uint32_t earlier = __atomic_fetch_add(&g_lines, 1u, __ATOMIC_RELAXED);
    if (earlier >= O2N_GAME_LOG_LINES) {
        if (earlier == O2N_GAME_LOG_LINES) {
            O2N_INFO("game: that was message %u; later ones are not logged", O2N_GAME_LOG_LINES);
        }
        return;
    }

    o2n_gate_describe(lr, from, sizeof(from));
    if (!format || !o2n_gate_readable((uintptr_t)format, 1)) {
        O2N_INFO("game: (unreadable format %p) (from %s)", (const void *)format, from);
        return;
    }
    format_line(text, sizeof(text), format, arg_regs, sp);
    O2N_INFO("game: %s (from %s)", text, from);

    if (next_dump(0, from) < g_dumps) {
        const Regs known = {saved_regs, 19, 10};
        const uint32_t nth = count(&g_dumped_lines);
        if (nth <= O2N_GAME_LOG_PEEKED) {
            dump_all(from, &known, nth <= 2);
        }
    }
}

/* ---- Probes: what to watch ---- */

static bool is_at(const O2nPeek *peek, const O2nPatch *place)
{
    return peek->offset == place->offset && o2n_strcmp(peek->module, place->module) == 0;
}

/* The last of the conditions for a place counts, as with the values below. */
static const O2nPeekCond *cond_at(const O2nPatch *place, const O2nPeekCond *conds, uint32_t n)
{
    const O2nPeekCond *found = NULL;
    for (uint32_t i = 0; i < n && i < O2N_PROBE_MAX; i++) {
        if (is_at(&conds[i].at, place)) {
            found = &conds[i];
        }
    }
    return found;
}

/* The game does not run yet, but the count comes last all the same: whoever sees
   it sees the records it counts. */
void o2n_probe_set(const O2nPatch *places, uint32_t n, const O2nPeekCond *conds, uint32_t nconds)
{
    uint32_t used = 0;
    while (used < n && used < O2N_PROBE_SLOTS) {
        Probe *const p = &g_probe[used];
        const O2nPeekCond *const cond = cond_at(&places[used], conds, nconds);
        p->place = places[used];
        p->has_cond = cond != NULL;
        if (cond) {
            p->cond = *cond;
        }
        used++;
    }
    __atomic_store_n(&g_probes, used, __ATOMIC_RELEASE);
}

void o2n_probe_set_values(const O2nPeek *values, uint32_t n)
{
    const uint32_t probes = __atomic_load_n(&g_probes, __ATOMIC_ACQUIRE);
    for (uint32_t i = 0; i < n && i < O2N_PROBE_MAX; i++) {
        for (Probe *p = g_probe; p < g_probe + probes; p++) {
            if (is_at(&values[i], &p->place)) {
                p->value = values[i];
                __atomic_store_n(&p->has_value, true, __ATOMIC_RELEASE);
            }
        }
    }
}

void o2n_probe_set_job(O2nProbeJob job, uint32_t slot, uint32_t reg)
{
    /* hook_asm.s puts back x0 to x15; another register number means x0. */
    g_job[job].reg = reg < 16 ? reg : 0;
    __atomic_store_n(&g_job[job].slot, slot, __ATOMIC_RELEASE);
}

/* ---- Probes: hits ---- */

static const char *note_of(const Probe *p)
{
    return p->place.note[0] ? p->place.note : "no note";
}

/* Which one a value is among the different ones, from 1 on; 0 if it is known.
   The one after O2N_PROBE_VALUES stands for all further ones. */
static uint32_t new_value(Probe *p, uint64_t value)
{
    uint32_t nth = 0;
    word_lock_take(&p->seen_lock);
    if (p->nseen <= O2N_PROBE_VALUES) {
        uint32_t i = 0;
        while (i < p->nseen && p->seen[i] != value) {
            i++;
        }
        if (i == p->nseen) {
            nth = ++p->nseen;
            if (i < O2N_PROBE_VALUES) {
                p->seen[i] = value;
            }
        }
    }
    word_lock_drop(&p->seen_lock);
    return nth;
}

static void log_value(Probe *p, const uint64_t *regs, uint32_t hit)
{
    char place[PLACE_TEXT], what[PLACE_TEXT], lr[PLACE_TEXT];
    uint64_t value;
    uint32_t failed;
    const bool ok =
        o2n_peek_eval(&p->value, regs[p->value.reg], load_word, NULL, &value, &failed);
    const uint32_t nth = new_value(p, ok ? value : UINT64_MAX);
    if (!nth) {
        return;
    }
    place_text(&p->place, place);
    if (nth > O2N_PROBE_VALUES) {
        O2N_INFO("probe %s (%s): more than %u values; later new ones are not logged", place,
                 note_of(p), O2N_PROBE_VALUES);
        return;
    }
    if (ok) {
        o2n_gate_describe(value, what, sizeof(what));
    } else {
        o2n_snprintf(what, sizeof(what), "unreadable (load %u)", failed + 1);
    }
    o2n_gate_describe(regs[30], lr, sizeof(lr));
    O2N_INFO("probe %s (%s): value %u: %s = %s, hit %u, uptime %lu ms, lr %s", place, note_of(p),
             nth, p->value.text, what, hit, (unsigned long)(armGetSystemTick() / TICKS_PER_MS), lr);
}

static void log_registers(const Probe *p, const uint64_t *regs, uint32_t hit, bool first)
{
    char place[PLACE_TEXT], lr[PLACE_TEXT];
    const unsigned long *r = (const unsigned long *)regs; /* for %lx */
    const Regs all = {regs, 0, 32};
    place_text(&p->place, place);
    o2n_gate_describe(regs[30], lr, sizeof(lr));
    O2N_INFO("probe %s (%s): hit %u%s%s, lr %s", place, note_of(p), hit,
             p->has_cond ? ", where " : "", p->has_cond ? p->cond.text : "", lr);
    for (uint32_t x = 0; x < 28; x += 4) {
        O2N_INFO("probe   x%u.. %016lx %016lx %016lx %016lx", x, r[x], r[x + 1], r[x + 2],
                 r[x + 3]);
    }
    O2N_INFO("probe   x28 %016lx x29 %016lx x30 %016lx sp %016lx", r[28], r[29], r[30], r[31]);
    dump_all(place, &all, first);
}

/* From hook_asm.s: regs has x0 to x30 and the stack pointer. */
void o2n_probe_frame(uint32_t slot, uint64_t *regs)
{
    if (slot >= __atomic_load_n(&g_probes, __ATOMIC_ACQUIRE)) {
        return;
    }
    for (uint32_t j = 0; j < O2N_PROBE_JOBS; j++) {
        if (slot == __atomic_load_n(&g_job[j].slot, __ATOMIC_ACQUIRE)) {
            g_job[j].run(regs + g_job[j].reg);
            return;
        }
    }

    Probe *p = &g_probe[slot];
    const uint32_t hit = count(&p->hits);
    if (p->has_cond) {
        bool holds;
        if (!o2n_peek_cond_eval(&p->cond, regs[p->cond.at.reg], load_word, NULL, &holds) ||
            !holds) {
            return;
        }
    }
    const bool by_value = __atomic_load_n(&p->has_value, __ATOMIC_ACQUIRE);
    const uint32_t passed = count(&p->passed);
    if (by_value) {
        log_value(p, regs, hit);
    } else if (passed <= O2N_PROBE_SHOWN) {
        log_registers(p, regs, hit, passed == 1);
    }
}

/* ---- For the reports ---- */

uint32_t o2n_probe_hits(uint32_t *out, uint32_t max)
{
    const uint32_t probes = __atomic_load_n(&g_probes, __ATOMIC_ACQUIRE);
    uint32_t n = 0;
    for (; n < probes && n < max; n++) {
        out[n] = __atomic_load_n(&g_probe[n].passed, __ATOMIC_RELAXED);
    }
    return n;
}

void o2n_probe_name(uint32_t slot, char *out, size_t size)
{
    const O2nPatch *place = &g_probe[slot].place;
    if (slot >= O2N_PROBE_SLOTS) {
        o2n_snprintf(out, size, "probe %u", slot);
    } else if (place->note[0]) {
        o2n_snprintf(out, size, "%s", place->note);
    } else {
        o2n_snprintf(out, size, "%s+0x%x", place->module, place->offset);
    }
}
