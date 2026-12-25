// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/nvn_vmap.h>
#include <o2n/nvn_abi.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%d: %s\n", __LINE__, #x); ++fails; } } while (0)
#define P O2N_VMAP_PAGE

static void ranges(void)
{
    CHECK(!o2n_vmap_refusal(0,P,P,true,0,P));
    CHECK(!o2n_vmap_refusal(P,P,2*P,false,-1,0));
    CHECK(strstr(o2n_vmap_refusal(-1,P,P,false,0,0),"outside"));
    CHECK(strstr(o2n_vmap_refusal(0,0,P,false,0,0),"outside"));
    CHECK(strstr(o2n_vmap_refusal(P,P,P,false,0,0),"outside"));
    CHECK(strstr(o2n_vmap_refusal(0,P,P,true,0,P-1),"outside"));
    CHECK(strstr(o2n_vmap_refusal(1,1,P,false,0,0),"64 KiB"));
    CHECK(strstr(o2n_vmap_refusal(0,P,P,true,1,2*P),"64 KiB"));
    CHECK(strstr(o2n_vmap_refusal(P,UINT64_MAX,UINT64_MAX,false,0,0),"outside"));
    O2nVmapRun r={P,4*P,8*P,5,7};
    for (unsigned lo=0;lo<7;++lo) for(unsigned hi=lo;hi<7;++hi) {
        bool overlap=lo<hi && lo<5 && hi>1;
        CHECK(o2n_vmap_overlaps(&r,lo*P,hi*P)==overlap);
        const O2nVmapRest rest=o2n_vmap_cut(&r,lo*P,hi*P);
        const O2nVmapRun *out=rest.run;
        unsigned count=rest.n;
        CHECK(count<=2);
        unsigned pages=0;
        for(unsigned n=0;n<count;++n) {
            CHECK(out[n].pslot==5 && out[n].kind==7);
            CHECK(out[n].poff==8*P+out[n].voff-P);
            for(uint64_t a=out[n].voff;a<out[n].voff+out[n].size;a+=P) {
                CHECK(a>=P && a<5*P);
                CHECK(!overlap || a<lo*P || a>=hi*P);
                pages|=1u<<(a/P);
            }
        }
        unsigned expected=0;
        for(unsigned i=1;i<5;++i) if(!overlap||i<lo||i>=hi) expected|=1u<<i;
        CHECK(pages==expected);
    }
}

static void kinds(void)
{
    /* The public header specifies format categories. Numeric mappings were
       measured against the original object to preserve the driver's ABI. */
    const unsigned classes[]={0x102,0x101,0x105,0x100,0x105,0x104};
    const unsigned raw[]={3,3,4,2,4,5};
    for(unsigned i=0;i<6;++i) {
        unsigned f=0x31+i;
        CHECK(o2n_nvn_storage_class(f,0,0)==classes[i]);
        CHECK(o2n_nvn_raw_storage_class(f,0)==raw[i]);
        CHECK(o2n_nvn_storage_class(f,NVN_TEX_LINEAR,0)==0x100);
        CHECK(o2n_nvn_raw_storage_class(f,NVN_TEX_LINEAR_RENDER_TARGET)==1);
    }
    CHECK(o2n_nvn_raw_storage_class(0,0)==0);
    CHECK(o2n_nvn_raw_storage_class(1,0)==2);
    for(int cls=0;cls<0x500;++cls) {
        const int page=cls&0xff;
        const bool family=(cls&0xf00)==0x100 || (cls&0xf00)==0x300;
        CHECK(o2n_nvn_class_known(cls)==(family && page<=14 && page!=7));
    }
    CHECK(!o2n_nvn_class_known(-1));
}
static void extents(void)
{
    uint64_t off=999;
    CHECK(o2n_cpuaddr_in_pool(99,1,100,8,&off)==O2N_CPUADDR_OUT && off==999);
    CHECK(o2n_cpuaddr_in_pool(107,0,100,8,&off)==O2N_CPUADDR_IN && off==7);
    CHECK(o2n_cpuaddr_in_pool(107,2,100,8,&off)==O2N_CPUADDR_CROSS && off==7);
    CHECK(o2n_cpuaddr_in_pool(100,1,0,200,&off)==O2N_CPUADDR_OUT);
    CHECK(o2n_cpuaddr_in_pool(UINT64_MAX,8,UINT64_MAX-7,8,&off)==O2N_CPUADDR_CROSS);
    CHECK(o2n_copy_extent(5,6,2,4,4,16,0,0)==128);
    CHECK(o2n_copy_extent(5,6,2,4,4,16,8,9)==49);
    CHECK(o2n_copy_extent(5,6,2,4,4,16,-1,-1)==128);
    CHECK(o2n_copy_extent(1,0,1,1,1,4,0,0)==0);
    CHECK(o2n_copy_extent(1,1,1,0,1,4,0,0)==0);
}
int main(void){ranges();kinds();extents();if(fails)return 1; puts("NVN_VMAP_PASS");return 0;}
