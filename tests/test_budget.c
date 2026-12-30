// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/budget.h>
#include <o2n/rpace.h>
#include <stdio.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)
#define M(n) ((uint64_t)(n) << 20)

int main(void)
{
    // A normal console (3189 or 3285 MiB): nothing changes, with the setting or without.
    for (int extra = 0; extra < 2; extra++)
        for (int i = 0; i < 2; i++) {
            O2nBudget b = o2n_budget_of(M(i ? 3189 : 3285), extra);
            CHECK(!b.larger && !b.most);
            b = o2n_budget_after_refusal(b, M(3000));
            CHECK(!b.most);
            CHECK(o2n_budget_left(b, M(3180), M(9)) == M(9));
            CHECK(o2n_budget_side(b.most, M(3180), 0) == 0);
            CHECK(o2n_budget_side(b.most, M(3180), 2048) == 2048);
        }

    // The console of the player's log: 6964 MiB, refusals from about 4037 MiB in use on.
    O2nBudget off = o2n_budget_of(M(6964), false), on = o2n_budget_of(M(6964), true);
    CHECK(off.larger && off.most == M(3285));
    CHECK(on.larger && on.most == M(3840));
    CHECK(o2n_budget_side(off.most, M(2700), 0) == 0);
    CHECK(o2n_budget_side(off.most, M(2700), 2048) == 2048);
    // With 440 to 470 MiB left, as a normal console mostly has, the player's choice stays.
    CHECK(o2n_budget_side(off.most, M(2845), 0) == 0);
    CHECK(o2n_budget_side(off.most, M(2845), 1024) == 1024);
    CHECK(o2n_budget_side(off.most, M(3030), 0) == 512);
    CHECK(o2n_budget_side(off.most, M(3030), 1024) == 512);
    CHECK(o2n_budget_side(off.most, M(3030), 256) == 256); // the player's smaller one stays
    CHECK(o2n_budget_side(off.most, M(4500), 2048) == 512);
    CHECK(o2n_budget_side(on.most, M(3500), 0) == 0);
    CHECK(o2n_budget_side(on.most, M(3600), 0) == 512); // well before the driver refuses

    // Never told that memory is out while there is some; never more than there is.
    CHECK(o2n_budget_left(off, M(1000), M(5964)) == M(2285));
    CHECK(o2n_budget_left(off, M(3200), M(3764)) == O2N_BUDGET_GENTLE);
    CHECK(o2n_budget_left(off, M(5000), M(1964)) == O2N_BUDGET_GENTLE);
    CHECK(o2n_budget_left(off, M(6900), M(64)) == M(64));

    // A refusal sets the limit, only downwards, and well below what was refused.
    on = o2n_budget_after_refusal(on, M(4037));
    CHECK(on.most == M(3525));
    CHECK(o2n_budget_side(on.most, M(4037), 0) == 512);
    CHECK(o2n_budget_after_refusal(on, M(4200)).most == M(3525));
    CHECK(o2n_budget_after_refusal(on, M(3900)).most == M(3388));
    off = o2n_budget_after_refusal(off, M(4037));
    CHECK(off.most == M(3285));

    // From then on the reclaim is told of less than it takes as enough, but never of none.
    CHECK(!o2n_rpace(o2n_budget_left(on, M(4037), M(2927)), 0, M(64)).light);
    CHECK(o2n_rpace(o2n_budget_left(on, M(4037), M(2927)), 0, M(64)).short_laps);
    CHECK(!o2n_rpace(o2n_budget_left(on, M(4037), M(2927)), 0, M(64)).ignore_hold);
    CHECK(o2n_budget_left(off, M(5000), M(1964)) == O2N_BUDGET_TIGHT);
    CHECK(o2n_budget_left(on, M(3000), M(3964)) == M(525));
    CHECK(o2n_budget_left(on, M(6900), M(64)) == M(64));

    // A block refused early, for whatever reason, leaves what a normal console has.
    O2nBudget early = o2n_budget_after_refusal(o2n_budget_of(M(6964), true), M(1500));
    CHECK(early.most == M(3285));
    CHECK(o2n_budget_left(early, M(1500), M(5464)) == M(1785));
    CHECK(o2n_budget_side(early.most, M(1500), 2048) == 2048);
    CHECK(o2n_budget_after_refusal(o2n_budget_of(M(6964), true), M(100)).most == M(3285));

    if (failures)
        return 1;
    puts("budget: ok");
    return 0;
}
