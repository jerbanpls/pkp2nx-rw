/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The memory that the game should keep to on a console with more than 4 GB. */

#include "o2n/budget.h"

#include "commit_priv.h"
#include "o2n/log.h"

#define MIB(bytes) ((unsigned long)((bytes) >> 20))

static bool g_larger;
static uint64_t g_most;       /* relaxed atomic: a refusal lowers it */
static bool g_refused;        /* relaxed atomic: there was one */
static uint32_t g_told_small; /* the first smaller texture is in the log */

static uint64_t used_now(void)
{
    return o2n_mem_info(InfoType_UsedMemorySize);
}

O2nBudget o2n_budget_now(void)
{
    return (O2nBudget){.most = __atomic_load_n(&g_most, __ATOMIC_RELAXED),
                       .larger = g_larger,
                       .refused = __atomic_load_n(&g_refused, __ATOMIC_RELAXED)};
}

void o2n_budget_start(bool extra)
{
    const uint64_t total = o2n_mem_info(InfoType_TotalMemorySize);
    const O2nBudget b = o2n_budget_of(total, extra);
    g_larger = b.larger;
    __atomic_store_n(&g_most, b.most, __ATOMIC_RELAXED);
    if (b.larger && b.most) {
        O2N_INFO("memory budget: this console has more than 4 GB (%lu MiB for the game). The game "
                 "keeps to about %lu MiB, as on a normal one (extra_memory off)",
                 MIB(total), MIB(b.most));
    } else if (b.larger) {
        O2N_INFO("memory budget: this console has more than 4 GB (%lu MiB for the game), and the "
                 "game may use it (extra_memory on)",
                 MIB(total));
    } else if (extra) {
        O2N_INFO("memory budget: extra_memory does nothing here, this console has %lu MiB for "
                 "the game",
                 MIB(total));
    }
}

void o2n_budget_refused(void)
{
    if (!g_larger) {
        return;
    }
    const uint64_t used = used_now();
    O2nBudget was = o2n_budget_now(), now;
    do {
        now = o2n_budget_after_refusal(was, used);
    } while (now.most != was.most &&
             !__atomic_compare_exchange_n(&g_most, &was.most, now.most, false, __ATOMIC_RELAXED,
                                          __ATOMIC_RELAXED));
    const bool first = !__atomic_exchange_n(&g_refused, true, __ATOMIC_RELAXED);
    if (first || now.most != was.most) {
        O2N_ERR("memory budget: the graphics driver refused a block with %lu MiB in use; from now "
                "on the game keeps to about %lu MiB",
                MIB(used), MIB(now.most));
    }
}

uint32_t o2n_budget_texture_side(uint32_t chosen)
{
    const uint64_t most = o2n_budget_now().most;
    if (!most) {
        return chosen;
    }
    const uint64_t used = used_now();
    const uint32_t side = o2n_budget_side(most, used, chosen);
    if (side != chosen && !__atomic_exchange_n(&g_told_small, 1, __ATOMIC_RELAXED)) {
        O2N_INFO("memory budget: %lu of %lu MiB in use; while it is that close, new textures are "
                 "drawn at most %u pixels on a side",
                 MIB(used), MIB(most), side);
    }
    return side;
}
