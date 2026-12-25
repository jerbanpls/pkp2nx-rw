// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/livesize.h>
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
    O2nLiveSize l;
    o2n_live_init(&l,(O2nLiveDim){1280,720},(O2nLiveDim){416,234},(O2nLiveDim){32,18});
    CHECK(l.steps==27 && o2n_live_size(&l)==((720ull<<32)|1280));
    CHECK(!o2n_live_note(&l,0,100,1,6));
    CHECK(!o2n_live_note(&l,144,100,1,6));
    CHECK(!o2n_live_note(&l,144,100,1,6));
    CHECK(!o2n_live_note(&l,144,100,2,6));
    /* Black-box: largest whole size meeting the 85% target. */
    CHECK(o2n_live_note(&l,144,100,3,6) && l.at==10 && l.downs==1);
    CHECK(o2n_live_size(&l)==((540ull<<32)|960));
    for (int i=4;i<20;++i) CHECK(!o2n_live_note(&l,50,100,i,21));
    CHECK(o2n_live_note(&l,50,100,20,21) && l.at==1 && l.ups==1);
    o2n_live_init(&l,(O2nLiveDim){1280,720},(O2nLiveDim){1280,720},(O2nLiveDim){0,0});
    for (int i=1;i<=8;++i) CHECK(!o2n_live_note(&l,200,100,i,i+1));
    CHECK(!l.steps && !l.at);
    if (failures) return 1;
    puts("LIVESIZE_PASS");
}
