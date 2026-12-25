// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/budget.h>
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
            CHECK(o2n_budget_left(b.most, M(3180), M(9)) == M(9));
            CHECK(o2n_budget_side(b.most, M(3180), 0) == 0);
            CHECK(o2n_budget_side(b.most, M(3180), 2048) == 2048);
        }

    // The console of the player's log: 6964 MiB, refusals from about 4037 MiB in use on.
    O2nBudget off = o2n_budget_of(M(6964), false), on = o2n_budget_of(M(6964), true);
    CHECK(off.larger && off.most == M(3285));
    CHECK(on.larger && !on.most);
    CHECK(o2n_budget_side(off.most, M(2700), 0) == 0);
    CHECK(o2n_budget_side(off.most, M(2700), 2048) == 2048);
    CHECK(o2n_budget_side(off.most, M(2774), 0) == 512);
    CHECK(o2n_budget_side(off.most, M(2774), 1024) == 512);
    CHECK(o2n_budget_side(off.most, M(2774), 256) == 256); // the player's smaller one stays
    CHECK(o2n_budget_side(off.most, M(4500), 2048) == 512);
    CHECK(o2n_budget_side(on.most, M(4500), 0) == 0);

    // Never told that memory is out while there is some; never more than there is.
    CHECK(o2n_budget_left(off.most, M(1000), M(5964)) == M(2285));
    CHECK(o2n_budget_left(off.most, M(3200), M(3764)) == O2N_BUDGET_GENTLE);
    CHECK(o2n_budget_left(off.most, M(5000), M(1964)) == O2N_BUDGET_GENTLE);
    CHECK(o2n_budget_left(off.most, M(6900), M(64)) == M(64));

    // A refusal sets the limit, only downwards.
    on = o2n_budget_after_refusal(on, M(4037));
    CHECK(on.most == M(4037));
    CHECK(o2n_budget_side(on.most, M(4037), 0) == 512);
    CHECK(o2n_budget_after_refusal(on, M(4200)).most == M(4037));
    CHECK(o2n_budget_after_refusal(on, M(3900)).most == M(3900));
    CHECK(o2n_budget_after_refusal(off, M(4037)).most == M(3285));

    if (failures)
        return 1;
    puts("budget: ok");
    return 0;
}
