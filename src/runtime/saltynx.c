/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <switch.h>

#include "o2n/fpsblock.h"
#include "o2n/log.h"

static void *g_fps_block = NULL;
static O2nFpsState g_fps_state;

void o2n_saltynx_find(void)
{
    uint32_t first = *(const volatile uint32_t *)(uintptr_t)&svcSetHeapSize;
    const char *meaning = "unknown";
    if (first == 0x58000044u)
        meaning = "patched by SaltyNX's core: SaltyNX is in this process";
    else if (first == 0xF81F0FE0u)
        meaning = "unpatched: SaltyNX's core did not patch this process";
    O2N_INFO("SaltyNX: libnx svcSetHeapSize starts with 0x%08x (%s)", first, meaning);

    uint64_t addr    = 0;
    unsigned shared  = 0;
    for (unsigned i = 0; i < 4096u; ++i) {
        MemoryInfo mi = {0};
        u32 pi        = 0;
        if (R_FAILED(svcQueryMemory(&mi, &pi, addr)))
            break;

        if ((mi.type & 0xFFu) == MemType_SharedMem) {
            ++shared;
            O2N_INFO("SaltyNX: shared memory 0x%lx+0x%lx, permission %u", (unsigned long)mi.addr,
                     (unsigned long)mi.size, (unsigned)mi.perm);
            const bool wanted = !g_fps_block && (mi.perm & Perm_Rw) == Perm_Rw;
            const int64_t off =
                wanted ? o2n_fps_find((const void *)(uintptr_t)mi.addr, mi.size) : -1;
            if (off >= 0) {
                O2N_INFO("SaltyNX: at +0x%lx there is the NX-FPS block; the runtime writes the frame rate to it",
                         (unsigned long)off);
                g_fps_block = (void *)(uintptr_t)((uint64_t)off + mi.addr);
            }
        }

        uint64_t next = mi.addr + mi.size;
        if (next <= addr)
            break;
        addr = next;
    }

    if (!g_fps_block) {
        O2N_INFO("SaltyNX: NX-FPS has put no block into any of %u shared memory mapping(s), so an "
                 "overlay has no frame rate to show",
                 shared);
    }
}

void o2n_saltynx_present(void)
{
    if (!g_fps_block)
        return;
    o2n_fps_frame(g_fps_block, &g_fps_state, armGetSystemTick(), armGetSystemTickFreq());
}

void o2n_saltynx_bind(int has_color, uint32_t depth_w, uint32_t depth_h)
{
    if (!g_fps_block)
        return;
    o2n_fps_bind(&g_fps_state, has_color, depth_w, depth_h);
}

void o2n_saltynx_viewport(float x, float y, float w, float h)
{
    if (!g_fps_block)
        return;
    o2n_fps_viewport(&g_fps_state, x, y, w, h);
}

void o2n_saltynx_scissor(int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (!g_fps_block)
        return;
    o2n_fps_scissor(&g_fps_state, x, y, w, h);
}
