// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/patch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static uint64_t text(void *ctx,const char *name,uint32_t *bytes)
{
    *bytes=64;
    return !strcmp(name,"main") ? 4096 : !strcmp(name,"cave") ? 8192 : 0;
}
int main(int argc, char **argv)
{
    O2nPatch p[4], moved[2];
    char err[128];
    CHECK(o2n_patch_is_nro("nro00") && !o2n_patch_is_nro("nro") && !o2n_patch_is_nro("nro1A"));
    /* Black-box: hex prefixes required, module names alphanumeric. */
    CHECK(!o2n_patch_parse("a_b+0x0 0x0 0x1",p));
    CHECK(!o2n_patch_parse("a+0 0x0 0x1",p));
    CHECK(!o2n_patch_parse("main+0x2 0x0 0x1",p));
    CHECK(!o2n_patch_parse("main+0x0 0x0 0x123456789",p));
    CHECK(o2n_patch_parse_entry("main+0x4 0x17 label",p));
    CHECK(!p->new_word && !strcmp(p->note,"label"));
    CHECK(o2n_patch_parse(" main+0X0 0x0 0x1 first word",p));
    CHECK(!strcmp(p->note,"first word") && p->new_word==1);
    CHECK(o2n_patch_parse("nro2+0x0 0x0 0x2",p+1));
    CHECK(o2n_patch_parse("main+0x10 0x0 bl:cave+0x4",p+2));
    CHECK(o2n_patch_parse("nro3+0x0 0x0 0x3",p+3));
    uint32_t n=4;
    CHECK(o2n_patch_split_nro(p,&n,moved,1)==-1 && n==4);
    CHECK(o2n_patch_split_nro(p,&n,moved,2)==2 && n==2 && moved[0].new_word==2);
    CHECK(o2n_cave_need(&(O2nCode){0},p,n)==8 && p[1].branch==O2N_PATCH_BL);
    CHECK(o2n_patch_branch(8,4,false)==0x17ffffff);
    CHECK(!o2n_patch_branch(1,4,true) && !o2n_patch_branch(0,1u<<27,true));
    CHECK(!o2n_patch_branches(p,n,text,NULL,err,sizeof err) && p[1].new_word==0x940003fd);
    uint8_t image[24]={0};
    bool applied[2]={0};
    const O2nPatchImage module={"main",image,8,16,8};
    image[16]=2;
    CHECK(o2n_patch_apply(&module,p,n,applied,err,sizeof err)==-1 && !image[0]);
    image[16]=0;
    CHECK(o2n_patch_apply(&module,p,n,applied,err,sizeof err)==2);
    CHECK(image[0]==1 && applied[0] && applied[1]);
    O2nCode code={0};
    CHECK(o2n_code_parse("cave+0x4 0x1 b:main+0x0",&code));
    CHECK(code.count==2 && code.branch_count==1 && code.set[0]==6);
    CHECK(!o2n_code_parse("cave+0x0 0x1 0x2",&code) && code.set[0]==6);
    CHECK(!o2n_code_parse("cave+0x4000 0x1",&code));
    CHECK(o2n_cave_need(&code,p,n)==12 && !o2n_code_clash(&code,p,n));
    CHECK(o2n_patch_parse("cave+0x4 0x0 0x1",p) && o2n_code_clash(&code,p,n)==p);
    uint32_t cave[3]={0};
    CHECK(!o2n_cave_write(&code,cave,sizeof cave,p,0,NULL,text,NULL,err,sizeof err));
    CHECK(cave[1]==1 && cave[2]==0x17fffbfe);
    /* a patch in the cave is written after the code lines */
    O2nPatch over;
    bool done[1]={0};
    CHECK(o2n_patch_parse("cave+0x4 0x1 0x5",&over));
    CHECK(o2n_cave_write(&code,cave,sizeof cave,&over,1,done,text,NULL,err,sizeof err)==1);
    CHECK(done[0] && cave[1]==5);
    if (failures) return 1;
    puts("PATCH_PASS");
}
