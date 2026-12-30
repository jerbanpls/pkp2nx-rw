/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#ifndef O2N_BUDGET_H
#define O2N_BUDGET_H

#include <stdbool.h>
#include <stdint.h>

/* How much memory to use on a console that was fitted with more than 4 GB. A
   player's logs of such a console show the graphics driver refusing blocks once
   it has just under 4 GiB of them (4046 MiB in two runs), with 2.3 GiB free,
   and the game ended by it. No console that we test has that much. So there the
   game keeps to about what a 4 GB console has: from then on new textures are
   made smaller and idle memory is given back, but nothing is refused. With
   extra_memory it keeps to less than those 4 GiB for all that is in use, so
   that its graphics blocks cannot come near them. Should a block be refused all
   the same, the limit goes well below that: at the very amount in use the next
   one would be refused again. On a 4 GB console all of this is off. */

#define O2N_BUDGET_NORMAL (3285ull << 20)  /* what a 4 GB console gives a game, at the most */
#define O2N_BUDGET_EXTRA (3840ull << 20)   /* and a larger one, with extra_memory */
#define O2N_BUDGET_LARGER (3584ull << 20)  /* more than this: it is a larger one */
#define O2N_BUDGET_NEAR (256ull << 20)     /* so little left: textures get smaller */
#define O2N_BUDGET_GENTLE (384ull << 20)   /* least that is told while there is more, */
#define O2N_BUDGET_TIGHT (128ull << 20)    /* and once the driver has refused a block */
#define O2N_BUDGET_SPARE (512ull << 20)    /* so far below a refusal the limit goes */
#define O2N_BUDGET_TEXTURE 512u            /* their longest side then */

typedef struct {
    uint64_t most; /* what the game should use, 0: whatever there is */
    bool larger, refused;
} O2nBudget;

static inline O2nBudget o2n_budget_of(uint64_t total, bool extra)
{
    const bool larger = total > O2N_BUDGET_LARGER;
    return (O2nBudget){.most = !larger ? 0 : extra ? O2N_BUDGET_EXTRA : O2N_BUDGET_NORMAL,
                       .larger = larger};
}

/* The driver refused a block with `used` bytes in use. Never less than a 4 GB
   console has: a block can be refused early for another reason. */
static inline O2nBudget o2n_budget_after_refusal(O2nBudget b, uint64_t used)
{
    if (!b.larger) {
        return b;
    }
    const uint64_t below = used > O2N_BUDGET_SPARE ? used - O2N_BUDGET_SPARE : 0;
    const uint64_t most = below > O2N_BUDGET_NORMAL ? below : O2N_BUDGET_NORMAL;
    b.most = !b.most || most < b.most ? most : b.most;
    b.refused = true;
    return b;
}

/* What counts as left, of `left` bytes that there really are: never so little
   that the reclaim works as if memory were out (o2n/rpace.h). */
static inline uint64_t o2n_budget_left(O2nBudget b, uint64_t used, uint64_t left)
{
    if (!b.most) {
        return left;
    }
    const uint64_t rest = used < b.most ? b.most - used : 0;
    const uint64_t least = b.refused ? O2N_BUDGET_TIGHT : O2N_BUDGET_GENTLE;
    const uint64_t told = rest > least ? rest : least;
    return told < left ? told : left;
}

/* The longest side of a texture made now (0: any), of the one that the player chose. */
static inline uint32_t o2n_budget_side(uint64_t most, uint64_t used, uint32_t chosen)
{
    const bool near = most && used + O2N_BUDGET_NEAR > most;
    return near && (!chosen || chosen > O2N_BUDGET_TEXTURE) ? O2N_BUDGET_TEXTURE : chosen;
}

/* The game's own, set before it runs (budget.c). Any thread. */
void      o2n_budget_start(bool extra);
O2nBudget o2n_budget_now(void);
void      o2n_budget_refused(void);
uint32_t  o2n_budget_texture_side(uint32_t chosen);

#endif
