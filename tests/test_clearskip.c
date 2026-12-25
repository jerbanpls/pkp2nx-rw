// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/clearskip.h>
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
    O2nClearSkip s={0};
    unsigned t=11, other=12, v=64;
    CHECK(!o2n_cs_clear(&s,&t,4,&v,4,(O2nClearArea){5,10,20,20}));
    o2n_cs_bind(&s,&t,4);
    CHECK(o2n_cs_clear(&s,&t,4,&v,4,(O2nClearArea){6,11,19,19}));
    CHECK(o2n_cs_clear(&s,&t,4,&v,4,(O2nClearArea){5,10,20,20}));
    CHECK(!o2n_cs_clear(&s,&t,4,&v,4,(O2nClearArea){5,10,21,20}));
    o2n_cs_bind(&s,&other,4);
    CHECK(!s.armed && !o2n_cs_clear(&s,&t,4,&v,4,(O2nClearArea){5,10,21,20}));
    ++v;
    CHECK(!o2n_cs_clear(&s,&t,4,&v,4,(O2nClearArea){5,10,21,20}));
    o2n_cs_reset(&s);
    CHECK(!s.armed);
    CHECK(!o2n_cs_clear(&s,&t,257,&v,4,(O2nClearArea){0,0,1,1}) && !s.armed);
    CHECK(!o2n_cs_clear(&s,&t,4,&v,33,(O2nClearArea){0,0,1,1}) && !s.armed);
    CHECK(!o2n_cs_clear(&s,&t,4,&v,4,(O2nClearArea){UINT32_MAX,0,8,8}));
    CHECK(o2n_cs_clear(&s,&t,4,&v,4,(O2nClearArea){UINT32_MAX,0,8,8}));
    o2n_cs_reset(&s);
    CHECK(!s.armed);
    if (failures) return 1;
    puts("CLEARSKIP_PASS");
}
