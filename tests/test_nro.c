// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/nro.h>
#include <o2n/util.h>
#include <stdio.h>
#include <string.h>
static unsigned failures;
#define CHECK(c) do{if(!(c)){fprintf(stderr,"%d: %s\n",__LINE__,#c);++failures;}}while(0)
static _Alignas(4096) unsigned char image[12288],nrr[4096],bss[4096],patch_mem[65536];
static int maps,unmaps,allocated,locks,held,fail_at,protections;
static uint32_t commit(void*c,uint64_t a,uint64_t n){return 0;}
static void hold(void*c,uint64_t a,uint64_t n,uint64_t b,uint64_t m){held=!!(n||m);}
static bool yes(void*c,uint64_t a,uint64_t n){return true;}
static void sha(void*c,const void*d,uint64_t n,uint8_t out[32]){memset(out,0,32);}
static void *alloc(void*c,uint64_t n){CHECK(n<=sizeof patch_mem);++allocated;memset(patch_mem,0,sizeof patch_mem);return patch_mem;}
static void release(void*c,void*p){--allocated;}
static void lock(void*c,bool on){locks+=on?1:-1;}
static uint64_t find(void*c,uint64_t n){CHECK(locks==1);return 0x100000000ull;}
static uint32_t map(void*c,uint64_t d,uint64_t a,uint64_t n){++maps;return 0;}
static uint32_t unmap(void*c,uint64_t d,uint64_t a,uint64_t n){++unmaps;return 0;}
static uint32_t protect(void*c,uint64_t d,uint64_t n,uint32_t perm){return ++protections==fail_at?77:0;}
int main(void)
{
    static O2nRo ro;O2nNro parsed;O2nRoLoadInfo info;char err[256]={0};
    O2nRoOps ops={NULL,commit,hold,yes,yes,sha,alloc,release,lock,find,map,unmap,protect,NULL};
    memcpy(image+16,"NRO0",4);o2n_wr32(image+24,sizeof image);
    for(int i=0;i<3;++i){o2n_wr32(image+32+8*i,i*4096);o2n_wr32(image+36+8*i,4096);}
    o2n_wr32(image+56,4096);
    CHECK(!o2n_nro_parse(image,sizeof image,sizeof bss,&parsed,err,sizeof err));
    CHECK(parsed.image_size==sizeof image&&parsed.hdr.seg[1].mem_off==4096&&parsed.hdr.bss_size==4096);
    CHECK(o2n_nro_parse(image,sizeof image,0,&parsed,err,sizeof err)<0);
    o2n_wr32(image+40,4097);CHECK(o2n_nro_parse(image,sizeof image,sizeof bss,&parsed,err,sizeof err)<0);o2n_wr32(image+40,4096);
    memcpy(nrr,"NRR0",4);o2n_wr32(nrr+0x340,0x350);o2n_wr32(nrr+0x344,1);
    uint32_t table,count;
    CHECK(!o2n_nrr_parse(nrr,sizeof nrr,&table,&count,err,sizeof err)&&table==0x350&&count==1);
    o2n_wr32(nrr+0x344,99999);CHECK(o2n_nrr_parse(nrr,sizeof nrr,&table,&count,err,sizeof err)<0);o2n_wr32(nrr+0x344,1);
    CHECK(!o2n_ro_register(&ro,&ops,(uintptr_t)nrr,sizeof nrr,err,sizeof err));
    uint64_t addr=0;
    CHECK(!o2n_ro_map(&ro,&ops,(uintptr_t)image,sizeof image,(uintptr_t)bss,sizeof bss,&addr,&info,err,sizeof err));
    CHECK(addr==0x100001000ull && info.slot==0 && maps==2 && !allocated && !locks && !held);
    CHECK(!strcmp(ro.mod[0].name,"nro0")&&ro.nids==1);
    int slot;
    CHECK(!o2n_ro_unmap(&ro,&ops,addr,&slot,err,sizeof err)&&slot==0&&unmaps==2);
    CHECK(o2n_ro_unmap(&ro,&ops,addr,&slot,err,sizeof err)==O2N_RO_RC_NOT_LOADED);
    maps=unmaps=protections=0;fail_at=2;
    CHECK(o2n_ro_map(&ro,&ops,(uintptr_t)image,sizeof image,(uintptr_t)bss,sizeof bss,&addr,&info,err,sizeof err)!=0);
    CHECK(maps==unmaps&&!allocated&&!locks&&!held&&!ro.mod[0].base);
    CHECK(!o2n_ro_unregister(&ro,(uintptr_t)nrr));
    CHECK(o2n_ro_unregister(&ro,(uintptr_t)nrr)==O2N_RO_RC_NOT_REGISTERED);
    if(failures)return 1;
    puts("NRO_PASS");
}
