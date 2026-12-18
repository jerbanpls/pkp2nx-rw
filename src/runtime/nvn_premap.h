/* Speculative pre-mapping of small NVN pools (gpu_pool_premap = on).
 *
 * The rules (small cached pools only, at most 8 live, a 2 ms budget per
 * frame) are from P4rfa1t/Ounce2NX commit 7a5d1d2 ("Pre-map small NVN pools
 * and trace large pool lifetimes", MIT, Copyright (c) 2026 Ounce2NX
 * contributors). The large pool tracing of that commit is not ported. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/nvn_abi.h"

/* Pools at most this big are pre-mapped. */
#define O2N_NVN_PREMAP_CAP (512u << 10)
#define O2N_NVN_PREMAP_COUNT 8u
#define O2N_NVN_PREMAP_NS 2000000ull
/* A premap nobody used after this many frames is dropped. */
#define O2N_NVN_PREMAP_FRAMES 4u
#define O2N_NVN_PREMAP_FLAGS (NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED)

typedef struct {
    uint64_t ns;
    uint32_t frame, attempts;
} O2nNvnPremapBudget;

static inline bool o2n_nvn_premap_candidate(uint32_t flags, uint64_t base, uint64_t size,
                                            uint64_t cap)
{
    return flags == O2N_NVN_PREMAP_FLAGS && base && size && size <= cap &&
           !((base | size) & 0xfffull);
}

/* Whether another premap may be tried this frame; counts the attempt. */
static inline bool o2n_nvn_premap_begin(O2nNvnPremapBudget *budget, uint32_t frame,
                                        uint32_t outstanding, bool pressure)
{
    if (budget->frame != frame) {
        *budget = (O2nNvnPremapBudget){.frame = frame};
    }
    if (pressure || outstanding >= O2N_NVN_PREMAP_COUNT ||
        budget->attempts >= O2N_NVN_PREMAP_COUNT || budget->ns >= O2N_NVN_PREMAP_NS) {
        return false;
    }
    budget->attempts++;
    return true;
}
