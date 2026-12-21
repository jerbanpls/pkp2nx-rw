// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/bisect.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)


int main(int argc, char **argv)
{
    /* Singletons and empty lists still get one phase pair. */
    CHECK(o2n_bisect_phases(0)==3 && o2n_bisect_phases(1)==3);
    CHECK(o2n_bisect_phases(3)==5 && o2n_bisect_phases(256)==17);
    for (unsigned i=0;i<256;++i) {
        CHECK(!o2n_bisect_skips(0,i));
        for (unsigned bit=0;bit<8;++bit) {
            CHECK(o2n_bisect_skips(1+2*bit,i)==((i>>bit)&1));
            CHECK(o2n_bisect_skips(2+2*bit,i)!=((i>>bit)&1));
        }
    }
    uint64_t keys[3];
    uint32_t n=0;
    CHECK(o2n_bisect_add_keys("0123456789ABCDEF, 0000000000000000",keys,&n,3));
    CHECK(n==2 && keys[0]==0x0123456789abcdefULL && keys[1]==0);
    CHECK(!o2n_bisect_add_keys("ffff0000ffff0000 bad",keys,&n,3) && n==3);
    CHECK(!o2n_bisect_add_keys("1111111111111111",keys,&n,3));
    n=0;
    CHECK(!o2n_bisect_add_keys("111111111111111g",keys,&n,3) && !n);
    if (failures) return 1;
    puts("BISECT_PASS");
}
