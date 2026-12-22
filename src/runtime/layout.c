/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/layout.h"

#include "o2n/util.h"

void o2n_layout_add(O2nArenaLayout *l, const char *name, const O2nNsoHeader *hdr)
{
    if (l->count >= O2N_MAX_MODULES)
        return;

    O2nModuleLayout *slot = &l->mod[l->count];
    uint64_t off          = 0;
    if (l->count > 0) {
        const O2nModuleLayout *prev = &l->mod[l->count - 1];
        off                         = prev->offset + prev->size;
    }

    o2n_strlcpy(slot->name, name, sizeof(slot->name));
    slot->hdr    = *hdr;
    slot->offset = off;
    slot->size   = o2n_nso_image_size(hdr);
    ++l->count;
}

void o2n_layout_finish(O2nArenaLayout *l, uint64_t patch_words)
{
    uint64_t end = 0;
    if (l->count > 0) {
        const O2nModuleLayout *last = &l->mod[l->count - 1];
        end                         = last->offset + last->size;
    }
    l->patch_offset = O2N_ALIGN_UP(end, 0x1000ULL);
    l->patch_size   = O2N_ALIGN_UP(patch_words * 4ULL + 0x4000ULL, 0x1000ULL);
    l->total_size   = l->patch_offset + l->patch_size;
}
