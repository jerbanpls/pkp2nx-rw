#pragma once

/*
 * Pure helpers of the game clock (src/runtime/s2only.c), kept header-only so a
 * PC test can build them: the decoder that finds how the SDK's user clock
 * reads the console's time, and the offset arithmetic.
 *
 * sdk 3.0.0 StandardUserSystemClock::GetCurrentTime is:
 *   adrp x8, P; ldr x8, [x8, #O]; ldrb w8, [x8, #72]; cbz w8, fail; ...; bl INTERNAL
 * so G = *(u64 *)(P + O); with *(u8 *)(G + 72) == 0 it returns 0x74, else it
 * calls INTERNAL(G, out) and returns 0.
 */

#include <stdbool.h>
#include <stdint.h>

#define O2N_S2_CLOCK_NOT_READY 0x74u

/* Decodes the function at runtime address `pc` whose code words are `code`
   (up to 32 readable). Fills the slot address (P + O) and INTERNAL; false when
   the pattern is not exactly the one above. */
static inline bool o2n_s2_clock_decode(const uint32_t *code, uint64_t pc, uint64_t *slot,
                                       uint64_t *internal)
{
    uint32_t a = code[0], l = code[1], b = code[2], c = code[3];
    if ((a & 0x9f000000u) != 0x90000000u || (l & 0xffc00000u) != 0xf9400000u ||
        (b & 0xffc00000u) != 0x39400000u || (c & 0xff000000u) != 0x34000000u) {
        return false;
    }
    uint32_t reg = a & 31;
    if (((l >> 5) & 31) != reg || (l & 31) != reg || ((b >> 5) & 31) != reg ||
        ((b >> 10) & 0xfff) != 72 || (c & 31) != (b & 31)) {
        return false;
    }
    int64_t imm = (int64_t)((((a >> 5) & 0x7ffffu) << 2) | ((a >> 29) & 3u));
    if (imm & (1 << 20)) {
        imm -= (int64_t)1 << 21;
    }
    *slot = ((pc & ~(uint64_t)0xfff) + (uint64_t)(imm * 4096)) + (uint64_t)((l >> 10) & 0xfff) * 8;
    for (uint32_t i = 4; i < 32; i++) {
        uint32_t w = code[i];
        if ((w & 0xfc000000u) == 0x94000000u) {
            int64_t d = (int64_t)(w & 0x3ffffffu);
            if (d & (1 << 25)) {
                d -= (int64_t)1 << 26;
            }
            *internal = pc + (uint64_t)i * 4 + (uint64_t)(d * 4);
            return true;
        }
    }
    return false;
}

typedef uint32_t (*O2nS2ClockFn)(uint64_t g, int64_t *out);

/* The console's user time: what the original SDK function answers. */
static inline uint32_t o2n_s2_clock_base(uint64_t g, O2nS2ClockFn internal, int64_t *out)
{
    if (!g || !internal || *(const volatile uint8_t *)(uintptr_t)(g + 72) == 0) {
        return O2N_S2_CLOCK_NOT_READY;
    }
    internal(g, out);
    return 0;
}

/* The game's time: the base time plus the offset when the base answered. */
static inline uint32_t o2n_s2_clock_shift(uint32_t rc, int64_t *out, int64_t offset)
{
    if (rc == 0) {
        *out += offset;
    }
    return rc;
}

/*
 * Longer days (owner, 2026-12-20, PKP1.3-pre2): the game clock can run slower
 * than the console's. The game rebuilds its time of day from these clocks every
 * frame and its building timers count "now - start" (plus a day when now is
 * smaller), so the time handed to the game must never go back from one read to
 * the next, or a build would finish at once. This state keeps that promise for
 * any number of reading threads without a lock on the read side:
 *
 *  - `word` is the epoch (high 24 bits) and the highest game time handed out in
 *    that epoch (low 40 bits, 0: none yet). Readers raise it with a CAS.
 *  - slot[epoch & 1] is the clock in force. A writer (rare: a rate change or a
 *    new offset; writers take `writing`) fills the other slot and moves to the
 *    next epoch with a CAS on `word`, so a reader that raised the high mark at
 *    the same moment makes the writer compute again: the new clock starts at
 *    or after every time the old one handed out.
 *  - Normal speed (percent 100 or less): game = console + off, as before, but
 *    never before `floor` (the first second after "slower" is switched off).
 *    Slower (percent above 100): game = anchor_game + (console - anchor_console)
 *    * 100 / percent, never before the epoch's high mark.
 *
 * A reader returns a time only after it checked the epoch did not change while
 * it copied the slot (a writer only ever fills the slot not in force).
 */
#define O2N_S2_RATE_SHIFT 40
#define O2N_S2_RATE_MASK ((((uint64_t)1) << O2N_S2_RATE_SHIFT) - 1)
#define O2N_S2_RATE_MAX 1000u /* a day at most ten times longer */

typedef struct O2nS2ClockSlot {
    int64_t off;            /* normal speed: game = console + off */
    int64_t floor;          /* normal speed: never before this (0: no floor) */
    int64_t anchor_console; /* slower: the console's time at the anchor */
    int64_t anchor_game;    /* slower: the game's time at the anchor */
    uint32_t percent;       /* 100 or less: normal speed; more: the day lasts percent / 100 times longer */
} O2nS2ClockSlot;

typedef struct O2nS2Clock {
    uint64_t word;          /* epoch << 40 | highest game time handed out in the epoch */
    uint32_t writing;       /* writers' lock (readers never take it) */
    O2nS2ClockSlot slot[2]; /* slot[epoch & 1] is in force; all zero: normal speed, offset 0 */
} O2nS2Clock;

static inline void o2n_s2_slot_load(const O2nS2ClockSlot *s, O2nS2ClockSlot *out)
{
    out->off = __atomic_load_n(&s->off, __ATOMIC_RELAXED);
    out->floor = __atomic_load_n(&s->floor, __ATOMIC_RELAXED);
    out->anchor_console = __atomic_load_n(&s->anchor_console, __ATOMIC_RELAXED);
    out->anchor_game = __atomic_load_n(&s->anchor_game, __ATOMIC_RELAXED);
    out->percent = __atomic_load_n(&s->percent, __ATOMIC_RELAXED);
}

static inline void o2n_s2_slot_store(O2nS2ClockSlot *s, const O2nS2ClockSlot *v)
{
    __atomic_store_n(&s->off, v->off, __ATOMIC_RELAXED);
    __atomic_store_n(&s->floor, v->floor, __ATOMIC_RELAXED);
    __atomic_store_n(&s->anchor_console, v->anchor_console, __ATOMIC_RELAXED);
    __atomic_store_n(&s->anchor_game, v->anchor_game, __ATOMIC_RELAXED);
    __atomic_store_n(&s->percent, v->percent, __ATOMIC_RELAXED);
}

/* The game's time by one slot at console time t, before the high mark: plain
   arithmetic (a console time before the anchor counts as the anchor). */
static inline int64_t o2n_s2_slot_time(const O2nS2ClockSlot *s, int64_t t)
{
    if (s->percent <= 100) {
        int64_t v = t + s->off;
        return v < s->floor ? s->floor : v;
    }
    int64_t d = t - s->anchor_console;
    if (d < 0) {
        d = 0;
    }
    return s->anchor_game + d * 100 / (int64_t)s->percent;
}

/* With the high mark `high` of its epoch: slower never goes before it. */
static inline int64_t o2n_s2_slot_time_high(const O2nS2ClockSlot *s, int64_t t, int64_t high)
{
    int64_t v = o2n_s2_slot_time(s, t);
    return s->percent > 100 && v < high ? high : v;
}

/* The game's time at console time t (any thread). `mark`: raise the high mark
   (the game reads it); false only peeks (the mods' offset question). */
static inline int64_t o2n_s2_rate_read(O2nS2Clock *c, int64_t t, bool mark)
{
    for (;;) {
        uint64_t w = __atomic_load_n(&c->word, __ATOMIC_ACQUIRE);
        uint64_t e = w >> O2N_S2_RATE_SHIFT;
        O2nS2ClockSlot s;
        o2n_s2_slot_load(&c->slot[e & 1], &s);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        int64_t high = (int64_t)(w & O2N_S2_RATE_MASK);
        int64_t v = o2n_s2_slot_time_high(&s, t, high);
        if (mark && v > high && (uint64_t)v <= O2N_S2_RATE_MASK) {
            uint64_t nw = (e << O2N_S2_RATE_SHIFT) | (uint64_t)v;
            if (!__atomic_compare_exchange_n(&c->word, &w, nw, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                continue;
            }
        } else if ((__atomic_load_n(&c->word, __ATOMIC_ACQUIRE) >> O2N_S2_RATE_SHIFT) != e) {
            continue;
        }
        return v;
    }
}

static inline void o2n_s2_rate_lock(O2nS2Clock *c)
{
    while (__atomic_exchange_n(&c->writing, 1u, __ATOMIC_ACQUIRE)) {
#if defined(__aarch64__)
        __asm__ volatile("yield" ::: "memory");
#endif
    }
}

static inline void o2n_s2_rate_unlock(O2nS2Clock *c)
{
    __atomic_store_n(&c->writing, 0u, __ATOMIC_RELEASE);
}

/* The slot in force (a writer, under the lock, or a peek). */
static inline uint32_t o2n_s2_rate_percent(O2nS2Clock *c)
{
    uint64_t e = __atomic_load_n(&c->word, __ATOMIC_ACQUIRE) >> O2N_S2_RATE_SHIFT;
    uint32_t p = __atomic_load_n(&c->slot[e & 1].percent, __ATOMIC_RELAXED);
    return p <= 100 ? 100 : p;
}

/* A new speed at console time t, keeping the game's time: the new clock starts
   at the time in force (never before what the game was handed), so switching
   slower on or off, or another factor, makes no jump at all. percent 100 (or
   less): normal speed again, with offset = that time - t (the difference the
   slower days built up stays). Returns the game time at the switch. */
static inline int64_t o2n_s2_rate_set(O2nS2Clock *c, int64_t t, uint32_t percent)
{
    if (percent > O2N_S2_RATE_MAX) {
        percent = O2N_S2_RATE_MAX;
    }
    o2n_s2_rate_lock(c);
    int64_t v;
    for (;;) {
        uint64_t w = __atomic_load_n(&c->word, __ATOMIC_ACQUIRE);
        uint64_t e = w >> O2N_S2_RATE_SHIFT;
        O2nS2ClockSlot cur, next;
        o2n_s2_slot_load(&c->slot[e & 1], &cur);
        int64_t high = (int64_t)(w & O2N_S2_RATE_MASK);
        v = o2n_s2_slot_time_high(&cur, t, high);
        if (v < high) {
            v = high; /* normal speed handed out more (a console time read before t): start there */
        }
        next.off = v - t;
        next.floor = v;
        next.anchor_console = t;
        next.anchor_game = v;
        next.percent = percent > 100 ? percent : 0;
        o2n_s2_slot_store(&c->slot[(e + 1) & 1], &next);
        uint64_t nw = ((e + 1) << O2N_S2_RATE_SHIFT) | ((uint64_t)v & O2N_S2_RATE_MASK);
        if (v < 0) {
            nw = (e + 1) << O2N_S2_RATE_SHIFT;
        }
        if (__atomic_compare_exchange_n(&c->word, &w, nw, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            break;
        }
        /* A reader handed out a later time meanwhile: again from there. */
    }
    o2n_s2_rate_unlock(c);
    return v;
}

/* A new offset (time travel): game = console + seconds from now on, at the
   speed in force. This is a deliberate jump (the Time tab may go back; the
   game then saves and reloads), so the high mark starts again. `have_t`:
   the console's time t is known; without it a slower clock cannot be anchored
   and the speed goes back to normal (the mods set it again). */
static inline void o2n_s2_rate_offset(O2nS2Clock *c, int64_t seconds, bool have_t, int64_t t)
{
    o2n_s2_rate_lock(c);
    uint64_t w = __atomic_load_n(&c->word, __ATOMIC_ACQUIRE);
    uint64_t e = w >> O2N_S2_RATE_SHIFT;
    O2nS2ClockSlot next;
    next.off = seconds;
    next.floor = 0;
    next.anchor_console = have_t ? t : 0;
    next.anchor_game = have_t ? t + seconds : 0;
    next.percent = have_t ? __atomic_load_n(&c->slot[e & 1].percent, __ATOMIC_RELAXED) : 0;
    if (next.percent <= 100) {
        next.percent = 0;
    }
    o2n_s2_slot_store(&c->slot[(e + 1) & 1], &next);
    /* Only writers change the epoch and this one holds the lock: readers may
       raise the old high mark meanwhile, which the new epoch drops. */
    for (;;) {
        uint64_t nw = (((w >> O2N_S2_RATE_SHIFT) + 1) << O2N_S2_RATE_SHIFT);
        if (__atomic_compare_exchange_n(&c->word, &w, nw, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            break;
        }
    }
    o2n_s2_rate_unlock(c);
}

/* The offset in force: the game's time minus the console's at t (a peek). */
static inline int64_t o2n_s2_rate_offset_now(O2nS2Clock *c, bool have_t, int64_t t)
{
    if (!have_t || o2n_s2_rate_percent(c) <= 100) {
        uint64_t e = __atomic_load_n(&c->word, __ATOMIC_ACQUIRE) >> O2N_S2_RATE_SHIFT;
        return __atomic_load_n(&c->slot[e & 1].off, __ATOMIC_RELAXED);
    }
    return o2n_s2_rate_read(c, t, false) - t;
}
