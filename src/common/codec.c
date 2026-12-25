// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/*
 * LZ4 raw blocks and SHA-256 (include/o2n/codec.h).
 *
 * LZ4 block layout (from the public format description): a block is a run of
 * sequences. Each starts with a token byte: the high nibble is the literal
 * count, the low nibble the match length minus 4. A nibble of 15 continues in
 * the following bytes, each added on, until a byte below 255. Then come the
 * literals, then a 2-byte little-endian back offset and the match length
 * bytes. The last sequence has literals only.
 *
 * SHA-256 follows FIPS 180-4. On the console the state is libnx's
 * Sha256Context, which uses the processor's instructions, laid into O2nSha256.room.
 *
 * No library calls in the portable paths: the copies are written out here,
 * since callers include threads that must not reach newlib.
 */
#include "o2n/codec.h"

#ifdef __SWITCH__
#include <switch/crypto/sha256.h>
#endif

/* ---- small helpers ---- */

static inline uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline void copy_fwd(uint8_t *d, const uint8_t *s, size_t n)
{
    /* Forward byte copy; the compiler widens it where the ranges allow. */
    while (n >= 8) {
        uint64_t w;
        __builtin_memcpy(&w, s, 8);
        __builtin_memcpy(d, &w, 8);
        d += 8;
        s += 8;
        n -= 8;
    }
    while (n--) *d++ = *s++;
}

/* ---- LZ4 decode ---- */

/* Reads a length continuation (bytes of 255 add on; the first byte below 255
   ends it) onto *len. False when the input ends first. */
static int read_more(const uint8_t *src, size_t srclen, size_t *ip, size_t *len)
{
    for (;;) {
        if (*ip >= srclen) return 0;
        uint8_t b = src[(*ip)++];
        *len += b;
        if (b != 255) return 1;
    }
}

/* 16 bytes at once. Callers make sure both ends have the room. */
static inline void copy16(uint8_t *d, const uint8_t *s)
{
    uint64_t a, b;
    __builtin_memcpy(&a, s, 8);
    __builtin_memcpy(&b, s + 8, 8);
    __builtin_memcpy(d, &a, 8);
    __builtin_memcpy(d + 8, &b, 8);
}

/* Copies a match of len bytes from off bytes back. The output has room for
   len bytes; spare says how many more bytes after them may be written over
   (they are written again later or lie past the result). */
static inline void copy_match(uint8_t *d, size_t off, size_t len, size_t spare)
{
    const uint8_t *s = d - off;
    if (off >= 16 && spare >= 16) {
        /* Each 16-byte read ends before the bytes it writes begin. */
        for (size_t k = 0; k < len; k += 16) copy16(d + k, s + k);
        return;
    }
    if (off >= 8) {
        copy_fwd(d, s, len);
        return;
    }
    /* A short repeat: lay down the first copies byte by byte until the
       pattern is at least 8 bytes long, then copy from a whole number of
       periods back, which is far enough for 8-byte steps. */
    size_t step = off * ((8 + off - 1) / off);
    size_t first = step < len ? step : len;
    for (size_t i = 0; i < first; i++) d[i] = s[i];
    if (len > first) copy_fwd(d + first, d + first - step, len - first);
}

long o2n_lz4_decompress(const uint8_t *src, size_t srclen, uint8_t *dst, size_t dstcap)
{
    size_t ip = 0, op = 0;

    while (ip < srclen) {
        uint8_t token = src[ip++];

        size_t lit = token >> 4;
        if (lit == 15 && !read_more(src, srclen, &ip, &lit)) return -1;
        if (lit > srclen - ip || lit > dstcap - op) return -1;
        if (lit <= 16 && srclen - ip >= 16 && dstcap - op >= 16) {
            copy16(dst + op, src + ip); /* short literal run: one wide copy */
        } else {
            copy_fwd(dst + op, src + ip, lit);
        }
        ip += lit;
        op += lit;

        if (ip == srclen) break; /* the last sequence: literals only */

        if (srclen - ip < 2) return -1;
        size_t off = (size_t)src[ip] | (size_t)src[ip + 1] << 8;
        ip += 2;
        if (off == 0 || off > op) return -1;

        size_t len = token & 15;
        if (len == 15 && !read_more(src, srclen, &ip, &len)) return -1;
        len += 4;
        if (len > dstcap - op) return -1;

        size_t spare = dstcap - op - len;
        size_t room = (len + 15) & ~(size_t)15;
        copy_match(dst + op, off, len, spare >= room - len ? 16 : 0);
        op += len;
    }
    return (long)op;
}

/* ---- LZ4 encode ---- */

#define MIN_MATCH 4
#define END_LITERALS 5 /* the last 5 bytes are always literals */
#define MATCH_LIMIT 12 /* no match may start in the last 12 bytes */

static inline uint32_t hash4(uint32_t v)
{
    return (v * 2654435761u) >> (32 - O2N_LZ4_HASH_LOG);
}

/* Bytes needed to write a length of n beyond a full nibble (n >= 15). */
static inline size_t more_bytes(size_t n)
{
    return n >= 15 ? (n - 15) / 255 + 1 : 0;
}

static inline size_t put_more(uint8_t *o, size_t n)
{
    size_t k = 0;
    n -= 15;
    while (n >= 255) {
        o[k++] = 255;
        n -= 255;
    }
    o[k++] = (uint8_t)n;
    return k;
}

/* Writes one sequence: lit literals from s, then (when mlen) a match of mlen
   bytes at back offset off. Returns the new output size, or 0 if it does not
   fit in cap. */
static size_t put_seq(uint8_t *dst, size_t out, size_t cap, const uint8_t *s, size_t lit,
                      size_t off, size_t mlen)
{
    size_t need = 1 + more_bytes(lit) + lit;
    if (mlen) need += 2 + more_bytes(mlen - MIN_MATCH);
    if (need > cap - out) return 0;

    uint8_t *tok = dst + out++;
    uint8_t t = (uint8_t)((lit < 15 ? lit : 15) << 4);
    if (lit >= 15) out += put_more(dst + out, lit);
    copy_fwd(dst + out, s, lit);
    out += lit;
    if (mlen) {
        size_t m = mlen - MIN_MATCH;
        t |= (uint8_t)(m < 15 ? m : 15);
        dst[out++] = (uint8_t)off;
        dst[out++] = (uint8_t)(off >> 8);
        if (m >= 15) out += put_more(dst + out, m);
    }
    *tok = t;
    return out;
}

/* How far a match at pos of the bytes at from goes on, to stop at most. Its first
   MIN_MATCH bytes are known to be equal. */
static size_t bytes_on(const uint8_t *src, size_t from, size_t pos, size_t stop)
{
    size_t len = MIN_MATCH;
    for (; pos + len + 8 <= stop; len += 8) {
        uint64_t x, y;
        __builtin_memcpy(&x, src + from + len, 8);
        __builtin_memcpy(&y, src + pos + len, 8);
        if (x != y) break;
    }
    while (pos + len < stop && src[from + len] == src[pos + len]) len++;
    return len;
}

/* How many of the literals that wait since anchor are part of the match too. */
static size_t bytes_back(const uint8_t *src, size_t from, size_t pos, size_t anchor)
{
    size_t len = 0;
    while (pos - len > anchor && from > len && src[pos - len - 1] == src[from - len - 1]) len++;
    return len;
}

size_t o2n_lz4_compress(const uint8_t *src, size_t n, uint8_t *dst, size_t cap, uint16_t *tab)
{
    if (n > O2N_LZ4_MAX_IN || cap == 0) return 0;

    size_t out = 0, anchor = 0;

    if (n > MATCH_LIMIT) {
        for (size_t i = 0; i < (1u << O2N_LZ4_HASH_LOG); i++) tab[i] = 0;

        size_t last_start = n - MATCH_LIMIT; /* a match may start at or before this */
        size_t i = 1;                        /* position 0 is the table's empty value */
        while (i <= last_start) {
            uint32_t v = rd32(src + i);
            uint32_t h = hash4(v);
            size_t cand = tab[h];
            tab[h] = (uint16_t)i;

            if (cand < i && rd32(src + cand) == v) {
                const size_t back = bytes_back(src, cand, i, anchor);
                const size_t len = back + bytes_on(src, cand, i, n - END_LITERALS);
                i -= back;
                cand -= back;
                out = put_seq(dst, out, cap, src + anchor, i - anchor, i - cand, len);
                if (!out) return 0;
                i += len;
                anchor = i;
                /* Remember a position inside the match for the next search. */
                if (i - 2 <= last_start) tab[hash4(rd32(src + i - 2))] = (uint16_t)(i - 2);
                continue;
            }
            /* Step faster through data that keeps failing to match. */
            i += 1 + ((i - anchor) >> 6);
        }
    }

    out = put_seq(dst, out, cap, src + anchor, n - anchor, 0, 0);
    return out;
}

/* ---- SHA-256 ---- */

#ifdef __SWITCH__

_Static_assert(sizeof(Sha256Context) <= sizeof(((O2nSha256 *)0)->room),
               "libnx's SHA-256 context must fit in O2nSha256.room");
_Static_assert(_Alignof(Sha256Context) <= _Alignof(O2nSha256), "and be aligned there");

/* The processor's own SHA instructions, through libnx. */
static Sha256Context *hardware(O2nSha256 *state)
{
    return (Sha256Context *)state->room;
}

void o2n_sha256_init(O2nSha256 *state)
{
    sha256ContextCreate(hardware(state));
}

void o2n_sha256_update(O2nSha256 *state, const void *bytes, size_t count)
{
    /* libnx does not promise to take nothing from NULL. */
    if (count) sha256ContextUpdate(hardware(state), bytes, count);
}

void o2n_sha256_final(O2nSha256 *state, uint8_t digest[32])
{
    sha256ContextGetHash(hardware(state), digest);
}

void o2n_sha256(const void *bytes, size_t count, uint8_t digest[32])
{
    sha256CalculateHash(digest, bytes, count);
}

#else

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static inline uint32_t ror(uint32_t x, int r)
{
    return (x >> r) | (x << (32 - r));
}

/* One 64-byte block into the state. The schedule is kept in a ring of 16 words, and the eight
   working variables stay where they are while their names go round. */
static void compress_block(uint32_t state[8], const uint8_t *block)
{
    uint32_t sched[16], work[8];
    for (unsigned i = 0; i < 8; i++)
        work[i] = state[i];
    for (unsigned t = 0; t < 64; t++) {
        uint32_t *word = &sched[t & 15];
        if (t < 16) {
            const uint8_t *in = block + 4 * t;
            *word = (uint32_t)in[0] << 24 | (uint32_t)in[1] << 16 | (uint32_t)in[2] << 8 | in[3];
        } else {
            const uint32_t far = sched[(t + 1) & 15], near = sched[(t + 14) & 15];
            *word += (ror(far, 7) ^ ror(far, 18) ^ (far >> 3)) + sched[(t + 9) & 15] +
                     (ror(near, 17) ^ ror(near, 19) ^ (near >> 10));
        }
#define VAR(n) work[((n) - t) & 7]
        const uint32_t a = VAR(0), b = VAR(1), c = VAR(2);
        const uint32_t e = VAR(4), f = VAR(5), g = VAR(6);
        const uint32_t chosen = g ^ (e & (f ^ g));
        const uint32_t majority = (a & (b | c)) | (b & c);
        const uint32_t mixed = VAR(7) + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + chosen + K[t] + *word;
        VAR(3) += mixed;
        VAR(7) = mixed + (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + majority;
#undef VAR
    }
    for (unsigned i = 0; i < 8; i++)
        state[i] += work[i];
}

enum { BLOCK = 64, LENGTH_AT = BLOCK - 8 /* of the padding: the length in bits */ };

void o2n_sha256_init(O2nSha256 *state)
{
    static const uint32_t start[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    for (unsigned i = 0; i < 8; i++) state->h[i] = start[i];
    state->total = 0;
}

void o2n_sha256_update(O2nSha256 *state, const void *bytes, size_t count)
{
    const uint8_t *in = bytes;
    /* What does not fill a block waits in buf; total says how much that is. */
    size_t waiting = state->total % BLOCK;
    state->total += count;
    while (count) {
        size_t step = BLOCK - waiting;
        if (step > count) {
            copy_fwd(state->buf + waiting, in, count);
            return;
        }
        if (waiting) copy_fwd(state->buf + waiting, in, step);
        compress_block(state->h, waiting ? state->buf : in);
        waiting = 0;
        in += step;
        count -= step;
    }
}

void o2n_sha256_final(O2nSha256 *state, uint8_t digest[32])
{
    /* A one bit, zeros up to the last eight bytes of a block, and there the length. */
    uint8_t tail[BLOCK + 8] = {0x80};
    const uint64_t bits = state->total * 8;
    const size_t waiting = state->total % BLOCK;
    const size_t zeros = (waiting < LENGTH_AT ? LENGTH_AT : BLOCK + LENGTH_AT) - waiting;
    for (unsigned i = 0; i < 8; i++) tail[zeros + i] = (uint8_t)(bits >> (56 - 8 * i));
    o2n_sha256_update(state, tail, zeros + 8);
    for (unsigned i = 0; i < 32; i++) digest[i] = (uint8_t)(state->h[i / 4] >> (24 - i % 4 * 8));
}

void o2n_sha256(const void *bytes, size_t count, uint8_t digest[32])
{
    O2nSha256 state;
    o2n_sha256_init(&state);
    o2n_sha256_update(&state, bytes, count);
    o2n_sha256_final(&state, digest);
}

#endif
