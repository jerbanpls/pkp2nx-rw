/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define O2N_S2_CLOCK_NOT_READY 0x74u
#define O2N_S2_RATE_SHIFT 40
#define O2N_S2_RATE_MASK ((((uint64_t)1) << O2N_S2_RATE_SHIFT) - 1)
#define O2N_S2_RATE_MAX 1000u

typedef uint32_t (*O2nS2ClockFn)(uint64_t g, int64_t *out);

typedef struct O2nS2ClockSlot {
    int64_t off;
    int64_t floor;
    int64_t anchor_console;
    int64_t anchor_game;
    uint32_t percent;
} O2nS2ClockSlot;

typedef struct O2nS2Clock {
    uint64_t word;
    uint32_t writing;
    O2nS2ClockSlot slot[2];
} O2nS2Clock;

static inline bool o2n_s2_clock_decode(const uint32_t *code, uint64_t pc,
                                       uint64_t *slot, uint64_t *internal) {
    uint32_t w0 = code[0];
    uint32_t w1 = code[1];
    uint32_t w2 = code[2];
    uint32_t w3 = code[3];
    if ((w0 & 0x9F000000u) != 0x90000000u) return false;
    uint32_t reg = w0 & 31u;
    if ((w1 & 0xFFC00000u) != 0xF9400000u) return false;
    if ((w1 & 31u) != reg || ((w1 >> 5) & 31u) != reg) return false;
    if ((w2 & 0xFFC00000u) != 0x39400000u) return false;
    if (((w2 >> 5) & 31u) != reg || ((w2 >> 10) & 0xFFFu) != 72u) return false;
    uint32_t wf = w2 & 31u;
    if ((w3 & 0xFF000000u) != 0x34000000u || (w3 & 31u) != wf) return false;

    int64_t immlo = (int64_t)((w0 >> 29) & 3u);
    int64_t immhi = (int64_t)((w0 >> 5) & 0x7FFFFu);
    int64_t pages = (immhi << 2) | immlo;
    if (pages & (1LL << 20)) pages -= (1LL << 21);
    uint64_t off = (uint64_t)((w1 >> 10) & 0xFFFu) * 8u;
    *slot = (pc & ~0xFFFull) + (uint64_t)(pages << 12) + off;

    for (uint32_t i = 4u; i < 32u; i++) {
        uint32_t ins = code[i];
        if ((ins & 0xFC000000u) == 0x94000000u) {
            int64_t d = (int64_t)(ins & 0x03FFFFFFu);
            if (d & (1LL << 25)) d -= (1LL << 26);
            *internal = pc + (uint64_t)i * 4u + (uint64_t)(d * 4);
            return true;
        }
    }
    return false;
}

static inline uint32_t o2n_s2_clock_base(uint64_t g, O2nS2ClockFn internal, int64_t *out) {
    if (!g || !internal || *(const volatile uint8_t *)(uintptr_t)(g + 72u) == 0u)
        return O2N_S2_CLOCK_NOT_READY;
    internal(g, out);
    return 0u;
}

static inline uint32_t o2n_s2_clock_shift(uint32_t rc, int64_t *out, int64_t offset) {
    if (rc == 0u) *out += offset;
    return rc;
}

static inline void o2n_s2_slot_load(const O2nS2ClockSlot *s, O2nS2ClockSlot *out) {
    out->off = __atomic_load_n(&s->off, __ATOMIC_RELAXED);
    out->floor = __atomic_load_n(&s->floor, __ATOMIC_RELAXED);
    out->anchor_console = __atomic_load_n(&s->anchor_console, __ATOMIC_RELAXED);
    out->anchor_game = __atomic_load_n(&s->anchor_game, __ATOMIC_RELAXED);
    out->percent = __atomic_load_n(&s->percent, __ATOMIC_RELAXED);
}

static inline void o2n_s2_slot_store(O2nS2ClockSlot *s, const O2nS2ClockSlot *v) {
    __atomic_store_n(&s->off, v->off, __ATOMIC_RELAXED);
    __atomic_store_n(&s->floor, v->floor, __ATOMIC_RELAXED);
    __atomic_store_n(&s->anchor_console, v->anchor_console, __ATOMIC_RELAXED);
    __atomic_store_n(&s->anchor_game, v->anchor_game, __ATOMIC_RELAXED);
    __atomic_store_n(&s->percent, v->percent, __ATOMIC_RELAXED);
}

static inline int64_t o2n_s2_slot_time(const O2nS2ClockSlot *s, int64_t t) {
    if (s->percent <= 100u) {
        int64_t v = t + s->off;
        return (v < s->floor) ? s->floor : v;
    }
    int64_t d = t - s->anchor_console;
    if (d < 0) d = 0;
    return s->anchor_game + (d * 100) / (int64_t)s->percent;
}

static inline int64_t o2n_s2_slot_time_high(const O2nS2ClockSlot *s, int64_t t, int64_t high) {
    int64_t v = o2n_s2_slot_time(s, t);
    if (s->percent > 100u && v < high) return high;
    return v;
}

static inline int64_t o2n_s2_rate_read(O2nS2Clock *c, int64_t t, bool mark) {
    for (;;) {
        uint64_t w = __atomic_load_n(&c->word, __ATOMIC_ACQUIRE);
        uint64_t e = w >> O2N_S2_RATE_SHIFT;
        int64_t high = (int64_t)(w & O2N_S2_RATE_MASK);
        O2nS2ClockSlot s;
        o2n_s2_slot_load(&c->slot[e & 1u], &s);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        int64_t v = o2n_s2_slot_time_high(&s, t, high);
        if (mark && v > high && (uint64_t)v <= O2N_S2_RATE_MASK) {
            uint64_t nw = (e << O2N_S2_RATE_SHIFT) | (uint64_t)v;
            if (__atomic_compare_exchange_n(&c->word, &w, nw, false,
                                            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
                return v;
            continue;
        }
        if ((__atomic_load_n(&c->word, __ATOMIC_ACQUIRE) >> O2N_S2_RATE_SHIFT) == e)
            return v;
    }
}

static inline void o2n_s2_rate_lock(O2nS2Clock *c) {
    while (__atomic_test_and_set(&c->writing, __ATOMIC_ACQUIRE)) {
#if defined(__aarch64__)
        __asm__ volatile("yield");
#endif
    }
}

static inline void o2n_s2_rate_unlock(O2nS2Clock *c) {
    __atomic_store_n(&c->writing, 0u, __ATOMIC_RELEASE);
}

static inline uint32_t o2n_s2_rate_percent(O2nS2Clock *c) {
    uint64_t e = __atomic_load_n(&c->word, __ATOMIC_ACQUIRE) >> O2N_S2_RATE_SHIFT;
    uint32_t p = __atomic_load_n(&c->slot[e & 1u].percent, __ATOMIC_RELAXED);
    return (p <= 100u) ? 100u : p;
}

static inline int64_t o2n_s2_rate_set(O2nS2Clock *c, int64_t t, uint32_t percent) {
    if (percent > O2N_S2_RATE_MAX) percent = O2N_S2_RATE_MAX;
    o2n_s2_rate_lock(c);
    int64_t v = 0;
    for (;;) {
        uint64_t w = __atomic_load_n(&c->word, __ATOMIC_ACQUIRE);
        uint64_t e = w >> O2N_S2_RATE_SHIFT;
        int64_t high = (int64_t)(w & O2N_S2_RATE_MASK);
        O2nS2ClockSlot cur;
        o2n_s2_slot_load(&c->slot[e & 1u], &cur);
        v = o2n_s2_slot_time_high(&cur, t, high);
        if (v < high) v = high;
        uint64_t ne = e + 1u;
        O2nS2ClockSlot next = {
            .off = v - t,
            .floor = v,
            .anchor_console = t,
            .anchor_game = v,
            .percent = (percent > 100u) ? percent : 0u
        };
        o2n_s2_slot_store(&c->slot[ne & 1u], &next);
        uint64_t nw = (ne << O2N_S2_RATE_SHIFT) | (v < 0 ? 0ull : ((uint64_t)v & O2N_S2_RATE_MASK));
        if (__atomic_compare_exchange_n(&c->word, &w, nw, false,
                                        __ATOMIC_RELEASE, __ATOMIC_ACQUIRE))
            break;
    }
    o2n_s2_rate_unlock(c);
    return v;
}

static inline void o2n_s2_rate_offset(O2nS2Clock *c, int64_t seconds, bool have_t, int64_t t) {
    o2n_s2_rate_lock(c);
    uint64_t w = __atomic_load_n(&c->word, __ATOMIC_ACQUIRE);
    uint64_t e = w >> O2N_S2_RATE_SHIFT;
    uint32_t cur_p = __atomic_load_n(&c->slot[e & 1u].percent, __ATOMIC_RELAXED);
    uint64_t ne = e + 1u;
    O2nS2ClockSlot next = {
        .off = seconds,
        .floor = 0,
        .anchor_console = have_t ? t : 0,
        .anchor_game = have_t ? (t + seconds) : 0,
        .percent = (have_t && cur_p > 100u) ? cur_p : 0u
    };
    o2n_s2_slot_store(&c->slot[ne & 1u], &next);
    uint64_t nw = ne << O2N_S2_RATE_SHIFT;
    while (!__atomic_compare_exchange_n(&c->word, &w, nw, false,
                                        __ATOMIC_RELEASE, __ATOMIC_ACQUIRE)) {
        e = w >> O2N_S2_RATE_SHIFT;
        ne = e + 1u;
        o2n_s2_slot_store(&c->slot[ne & 1u], &next);
        nw = ne << O2N_S2_RATE_SHIFT;
    }
    o2n_s2_rate_unlock(c);
}

static inline int64_t o2n_s2_rate_offset_now(O2nS2Clock *c, bool have_t, int64_t t) {
    if (!have_t || o2n_s2_rate_percent(c) <= 100u) {
        uint64_t e = __atomic_load_n(&c->word, __ATOMIC_ACQUIRE) >> O2N_S2_RATE_SHIFT;
        return __atomic_load_n(&c->slot[e & 1u].off, __ATOMIC_RELAXED);
    }
    return o2n_s2_rate_read(c, t, false) - t;
}
