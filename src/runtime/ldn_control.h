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

/* The ID written in where the game leaves the default one. ldn accepts only
   an ID the console's cached control data lists, so: the game's own when the
   cache lists it, else the cache's first. hacBrewPack, run with --titleid,
   writes the title ID into all 8 slots over the packer's list, so every
   installed title lists its title ID, the same on every console with this
   title, and two consoles still name the same network. 0: cache unread or
   empty, the default stays. */
static inline uint64_t ldn_pick(LdnControl cache, const uint64_t cache_ids[8], uint64_t want)
{
    if (cache == LDN_MATCH) return want;
    if (cache != LDN_MISMATCH) return 0;
    for (int i = 0; i < 8; ++i)
        if (cache_ids[i] && cache_ids[i] != ~0ull) return cache_ids[i];
    return 0;
}

/* LDN_REFRESH: the installed title lists the game's ID but the console's
   cache still holds an older list. A title that lists another ID is not a
   fault (ldn_pick). */
typedef enum { LDN_NONE, LDN_REFRESH } LdnRepair;
static inline LdnRepair ldn_repair(LdnControl cache, LdnControl installed)
{
    return installed == LDN_MATCH && cache == LDN_MISMATCH ? LDN_REFRESH : LDN_NONE;
}
