// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/gsfold.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

#include <o2n/util.h>
static bool read_bank(void *ctx,uint32_t bank,uint32_t off,uint32_t *word)
{
    *word=99;
    return bank==3 && off==8;
}
int main(int argc, char **argv)
{
    O2nGsFold entries[2]={{.key=7,.flags=1,.nmask=5,.code={1,4}},{.key=9}};
    CHECK(o2n_gsfold_find(entries,2,9)==entries+1 && !o2n_gsfold_find(entries,2,8));
    CHECK(o2n_gsfold_valid(entries) && !o2n_gsfold_valid(entries+1));
    entries[0].flags=8;
    CHECK(!o2n_gsfold_valid(entries));
    uint32_t out=0;
    uint8_t code[]={1,8,0,0,0,1,2,0,0,0,0};
    unsigned expected[]={10,6,16,32,2,2,0,10,10};
    for (int op=3;op<=11;++op) {
        code[10]=op;
        CHECK(o2n_gsfold_run(code,11,NULL,NULL,&out) && out==expected[op-3]);
    }
    code[10]=O2N_GSF_SHL;
    code[6]=32;
    CHECK(!o2n_gsfold_run(code,11,NULL,NULL,&out));
    CHECK(!o2n_gsfold_run(code,10,NULL,NULL,&out) && !o2n_gsfold_run(code,4,NULL,NULL,&out));
    code[5]=O2N_GSF_LOAD;
    code[6]=3;
    CHECK(o2n_gsfold_run(code,7,read_bank,NULL,&out) && out==99);
    code[6]=2;
    CHECK(!o2n_gsfold_run(code,7,read_bank,NULL,&out));
    code[5]=O2N_GSF_F2I;
    o2n_wr32(code+1,0xbfe00000);
    CHECK(o2n_gsfold_run(code,6,NULL,NULL,&out) && out==UINT32_MAX);
    code[5]=O2N_GSF_F2U;
    CHECK(!o2n_gsfold_run(code,6,NULL,NULL,&out));
    o2n_wr32(code+1,0x7fc00000);
    CHECK(!o2n_gsfold_run(code,6,NULL,NULL,&out));
    uint8_t v[16];
    uint16_t l[16];
    CHECK(o2n_gsfold_copies(5,1,true,7,4,v,l)==2 && v[1]==2 && l[1]==3);
    CHECK(o2n_gsfold_copies(5,1,false,7,4,v,l)==O2N_GSF_KEEP_SHARED);
    CHECK(o2n_gsfold_copies(5,1,true,1,4,v,l)==O2N_GSF_KEEP_VIEWPORT);
    CHECK(o2n_gsfold_copies(5,1,true,7,3,v,l)==O2N_GSF_KEEP_LAYERS);
    /* Black-box: the high mask bits are ignored. */
    CHECK(!o2n_gsfold_copies(65536,0,false,0,0,v,l));
    CHECK(o2n_gsfold_io_ok(8,2,0,2,false,7,false));
    CHECK(!o2n_gsfold_io_ok(8,2,0,2,false,7,true));
    CHECK(!o2n_gsfold_io_ok(0,0,0,0,true,2,false));
    if (failures) return 1;
    puts("GSFOLD_PASS");
}
