/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define O2N_LZ4_MAX_IN   0x10000u
#define O2N_LZ4_HASH_LOG 12

typedef struct {
    union {
        struct {
            uint32_t h[8];
            uint64_t total;
            uint8_t buf[64];
            size_t fill;
        };
        uint64_t room[16];
    };
} O2nSha256;

long o2n_lz4_decompress(const uint8_t *src, size_t srclen, uint8_t *dst, size_t dstcap);
size_t o2n_lz4_compress(const uint8_t *src, size_t n, uint8_t *dst, size_t cap, uint16_t *tab);
void o2n_sha256_init(O2nSha256 *c);
void o2n_sha256_update(O2nSha256 *c, const void *data, size_t len);
void o2n_sha256_final(O2nSha256 *c, uint8_t out[32]);
void o2n_sha256(const void *data, size_t len, uint8_t out[32]);
