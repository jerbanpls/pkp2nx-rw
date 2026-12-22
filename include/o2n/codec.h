/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* SHA-256 and LZ4 blocks, both without the C library's heap. */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* ---- SHA-256 ---- */

/* A hash in progress. room gives it a fixed size that also fits the
   processor's own SHA state (src/common/codec.c). */
typedef struct {
    union {
        struct {
            uint32_t h[8];  /* chaining value */
            uint64_t total; /* bytes taken so far */
            uint8_t buf[64]; /* the block being filled */
            size_t fill;     /* bytes in it */
        };
        uint64_t room[16];
    };
} O2nSha256;

/* All at once ... */
void o2n_sha256(const void *bytes, size_t count, uint8_t digest[32]);
/* ... or in pieces: init, any number of updates, final. */
void o2n_sha256_init(O2nSha256 *state);
void o2n_sha256_update(O2nSha256 *state, const void *bytes, size_t count);
void o2n_sha256_final(O2nSha256 *state, uint8_t digest[32]);

/* ---- LZ4 blocks ---- */

#define O2N_LZ4_MAX_IN   0x10000u /* most input bytes of one compress call */
#define O2N_LZ4_HASH_LOG 12       /* log2 of the entries in its work table */

/* The unpacked size, or a negative number if the block is damaged or dst too small. */
long o2n_lz4_decompress(const uint8_t *src, size_t srclen, uint8_t *dst, size_t dstcap);
/* The packed size, or 0 if it does not fit in cap; tab has 1 << O2N_LZ4_HASH_LOG entries. */
size_t o2n_lz4_compress(const uint8_t *src, size_t n, uint8_t *dst, size_t cap, uint16_t *tab);
