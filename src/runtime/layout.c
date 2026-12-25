/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/layout.h"

#include "o2n/util.h"

#define PAGE      0x1000ULL
#define HOOK_ROOM 0x4000ULL

/* While modules are added, total_size is where the next one goes. */
bool o2n_layout_add(O2nArenaLayout *lay, const char *name, const O2nNsoHeader *hdr)
{
    if (lay->count == O2N_MAX_MODULES) {
        return false;
    }
    O2nModuleLayout *const ml = lay->mod + lay->count++;
    ml->hdr = *hdr;
    o2n_strlcpy(ml->name, name, sizeof(ml->name));
    ml->offset = lay->total_size;
    ml->size = o2n_nso_image_size(hdr);
    lay->total_size += ml->size;
    return true;
}

/* The rewriter's words, and as much again as the hooks and the alignment of
   their parts can take. */
void o2n_layout_finish(O2nArenaLayout *lay, uint64_t patch_words)
{
    const uint64_t bytes = patch_words * sizeof(uint32_t) + HOOK_ROOM;
    lay->patch_offset = O2N_ALIGN_UP(lay->total_size, PAGE);
    lay->patch_size = O2N_ALIGN_UP(bytes, PAGE);
    lay->total_size = lay->patch_offset + lay->patch_size;
}
