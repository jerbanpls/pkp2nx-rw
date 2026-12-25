/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The frame-rate overlay NX-FPS reads its figures from a block in memory that the
   homebrew SaltyNX shares with every process. This finds it, if it is there. */

#include <switch.h>

#include "o2n/fpsblock.h"
#include "o2n/log.h"

O2nFpsFeed g_o2n_fps;

/* SaltyNX changes this function of libnx: whether it did tells if it is here. */
static void tell_patched(void)
{
    uint32_t first = *(const volatile uint32_t *)(uintptr_t)&svcSetHeapSize;
    const char *meaning = "unknown";
    if (first == 0x58000044u)
        meaning = "patched by SaltyNX's core: SaltyNX is in this process";
    else if (first == 0xF81F0FE0u)
        meaning = "unpatched: SaltyNX's core did not patch this process";
    O2N_INFO("SaltyNX: libnx svcSetHeapSize starts with 0x%08x (%s)", first, meaning);
}

/* The block in one piece of shared memory, or NULL. */
static uint8_t *look_in(const MemoryInfo *shared)
{
    uint8_t *const mem = (uint8_t *)(uintptr_t)shared->addr;
    const long at = o2n_fps_find(mem, shared->size);
    if (at < 0) {
        return NULL;
    }
    O2N_INFO("SaltyNX: at +0x%lx there is the NX-FPS block; the runtime writes the frame rate "
             "to it", (unsigned long)at);
    return mem + at;
}

uint8_t *o2n_saltynx_find(void)
{
    enum { MOST_BLOCKS = 4096 }; /* a process has far fewer */
    uint8_t *found = NULL;
    unsigned seen = 0;
    MemoryInfo here = {0};
    tell_patched();
    for (int n = 0; n < MOST_BLOCKS; n++) {
        const u64 at = here.addr + here.size;
        u32 page;
        if ((n && at <= here.addr) || R_FAILED(svcQueryMemory(&here, &page, at))) {
            break;
        }
        if ((here.type & 0xFF) != MemType_SharedMem) {
            continue;
        }
        seen++;
        O2N_INFO("SaltyNX: shared memory 0x%lx+0x%lx, permission %u", here.addr, here.size,
                 here.perm);
        if (!found && (here.perm & Perm_Rw) == Perm_Rw) {
            found = look_in(&here);
        }
    }
    if (!found) {
        O2N_INFO("SaltyNX: NX-FPS has put no block into any of %u shared memory mapping(s), so an "
                 "overlay has no frame rate to show",
                 seen);
    }
    return found;
}
