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
