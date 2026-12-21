#include <assert.h>
#include "ldn_control.h"
#include "nvn_premap.h"

int main(void)
{
    uint64_t ids[8] = {1, 2, 0, 0, 0, 0, 0, 8};
    assert(ldn_control(true, 64, 64, ids, 1) == LDN_MATCH);
    assert(ldn_control(true, 64, 64, ids, 8) == LDN_MATCH);
    assert(ldn_control(true, 64, 64, ids, 9) == LDN_MISMATCH);
    assert(ldn_control(true, 64, 64, ids, 0) == LDN_UNKNOWN);
    assert(ldn_control(false, 64, 64, ids, 1) == LDN_UNKNOWN);
    assert(ldn_control(true, 63, 64, ids, 1) == LDN_UNKNOWN);
    assert(ldn_repair(LDN_MATCH, LDN_MATCH) == LDN_NONE);
    assert(ldn_repair(LDN_MISMATCH, LDN_MATCH) == LDN_REFRESH);
    assert(ldn_repair(LDN_MISMATCH, LDN_MISMATCH) == LDN_NONE);
    assert(ldn_repair(LDN_MATCH, LDN_MISMATCH) == LDN_NONE);
    /* A title packed by hacBrewPack: the title ID in all 8 slots. */
    const uint64_t tid = 0x0100000000001000ull, game = 0x0400000000002000ull;
    const uint64_t packed[8] = {tid, tid, tid, tid, tid, tid, tid, tid};
    assert(ldn_control(true, 64, 64, packed, game) == LDN_MISMATCH);
    assert(ldn_pick(LDN_MISMATCH, packed, game) == tid);
    const uint64_t listed[8] = {game, tid};
    assert(ldn_pick(ldn_control(true, 64, 64, listed, game), listed, game) == game);
    const uint64_t empty[8] = {0, ~0ull};
    assert(ldn_pick(LDN_MISMATCH, empty, game) == 0);
    assert(ldn_pick(LDN_UNKNOWN, packed, game) == 0);
    assert(ldn_repair(LDN_MISMATCH, LDN_UNKNOWN) == LDN_NONE);
    assert(ldn_repair(LDN_UNKNOWN, LDN_MATCH) == LDN_NONE);
    assert(o2n_nvn_premap_candidate(0x24, 65536, 131072, O2N_NVN_PREMAP_CAP));
    assert(!o2n_nvn_premap_candidate(0x24, 65537, 131072, O2N_NVN_PREMAP_CAP));
    O2nNvnPremapBudget b = {0};
    assert(o2n_nvn_premap_begin(&b, 1, 0, false));
    b.ns = O2N_NVN_PREMAP_NS;
    assert(!o2n_nvn_premap_begin(&b, 1, 0, false));
    assert(o2n_nvn_premap_begin(&b, 2, 0, false));
    assert(!o2n_nvn_premap_begin(&b, 2, 0, true));
}
