// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/texkeep.h>

uint32_t o2n_tex_keep_add(O2nTexKeep *queue, uint32_t slot)
{
    uint32_t *next = queue->slot + (queue->n % O2N_TEX_KEEP);
    uint32_t retired = *next;
    *next = slot;
    ++queue->n;
    return retired;
}

uint32_t o2n_tex_keep_drop(O2nTexKeep *queue, bool (*drop)(uint32_t, void *), void *arg)
{
    uint32_t removed = 0;
    for (uint32_t *p = queue->slot; p != queue->slot + O2N_TEX_KEEP; ++p) {
        if (!*p || !drop(*p,arg)) continue;
        *p = 0;
        ++removed;
    }
    return removed;
}
