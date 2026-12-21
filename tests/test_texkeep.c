// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/texkeep.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static bool even(uint32_t slot,void *arg)
{
    ++*(unsigned *)arg;
    return !(slot%2);
}
int main(int argc, char **argv)
{
    O2nTexKeep q={0};
    for (unsigned i=1;i<=O2N_TEX_KEEP;++i) CHECK(!o2n_tex_keep_add(&q,i));
    CHECK(o2n_tex_keep_add(&q,55)==1);
    unsigned calls=0;
    CHECK(o2n_tex_keep_drop(&q,even,&calls)==1024 && calls==2048);
    CHECK(!o2n_tex_keep_drop(&q,even,&calls) && calls==3072);
    CHECK(!o2n_tex_keep_add(&q,42) && o2n_tex_keep_add(&q,43)==3);
    CHECK(q.n==2051);
    if (failures) return 1;
    puts("TEXKEEP_PASS");
}
