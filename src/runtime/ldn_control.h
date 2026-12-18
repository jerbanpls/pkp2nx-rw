#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { LDN_UNKNOWN, LDN_MATCH, LDN_MISMATCH } LdnControl;
static inline LdnControl ldn_control(bool ok, uint64_t bytes, uint64_t required,
                                     const uint64_t ids[8], uint64_t want)
{
    if (!ok || bytes < required || !want) return LDN_UNKNOWN;
    for (int i = 0; i < 8; ++i)
        if (ids[i] == want) return LDN_MATCH;
    return LDN_MISMATCH;
}

typedef enum { LDN_NONE, LDN_REFRESH, LDN_REBUILD } LdnRepair;
static inline LdnRepair ldn_repair(LdnControl cache, LdnControl installed)
{
    if (installed == LDN_MISMATCH) return LDN_REBUILD;
    return installed == LDN_MATCH && cache == LDN_MISMATCH ? LDN_REFRESH : LDN_NONE;
}
