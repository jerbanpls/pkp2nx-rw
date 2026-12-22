/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    LDN_UNKNOWN = 0,
    LDN_MATCH = 1,
    LDN_MISMATCH = 2
} LdnControl;

typedef enum {
    LDN_NONE = 0,
    LDN_REFRESH = 1
} LdnRepair;

static inline LdnControl ldn_control(bool ok, uint64_t bytes, uint64_t required,
                                     const uint64_t ids[8], uint64_t want) {
    if (!ok || bytes < required || !want) return LDN_UNKNOWN;
    for (int i = 0; i < 8; i++) {
        if (ids[i] == want) return LDN_MATCH;
    }
    return LDN_MISMATCH;
}

static inline uint64_t ldn_pick(LdnControl cache, const uint64_t cache_ids[8], uint64_t want) {
    if (cache == LDN_MATCH) return want;
    if (cache != LDN_MISMATCH) return 0ull;
    for (int i = 0; i < 8; i++) {
        if (cache_ids[i] && cache_ids[i] != ~0ull) return cache_ids[i];
    }
    return 0ull;
}

static inline LdnRepair ldn_repair(LdnControl cache, LdnControl installed) {
    return (installed == LDN_MATCH && cache == LDN_MISMATCH) ? LDN_REFRESH : LDN_NONE;
}
