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
    /* Which pools: cached by both, whole pages, not too large. */
    assert(o2n_premap_fits(0x24, 0x10000, 0x20000));
    assert(o2n_premap_fits(0x24, 0x10000, O2N_PREMAP_POOL_MAX));
    assert(!o2n_premap_fits(0x24, 0x10000, O2N_PREMAP_POOL_MAX + 0x1000));
    assert(!o2n_premap_fits(0x24, 0x10001, 0x20000));
    assert(!o2n_premap_fits(0x24, 0, 0x20000));
    assert(!o2n_premap_fits(0x24, 0x10000, 0));
    assert(!o2n_premap_fits(0x25, 0x10000, 0x20000));
    /* What a frame may spend; the next one starts anew. */
    O2nPremapSpent s = {0};
    assert(o2n_premap_left(&s, 1));
    s.ns = O2N_PREMAP_FRAME_NS;
    assert(!o2n_premap_left(&s, 1));
    assert(o2n_premap_left(&s, 2) && s.ns == 0);
    s.tries = O2N_PREMAP_BLOCKS;
    assert(!o2n_premap_left(&s, 2));
}
