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
    CHECK(o2n_vmap_check(0,P,P,true,0,P)==O2N_VMAP_OK);
    CHECK(o2n_vmap_check(P,P,2*P,false,-1,0)==O2N_VMAP_OK);
    CHECK(o2n_vmap_check(-1,P,P,false,0,0)==O2N_VMAP_RANGE);
    CHECK(o2n_vmap_check(0,0,P,false,0,0)==O2N_VMAP_RANGE);
    CHECK(o2n_vmap_check(P,P,P,false,0,0)==O2N_VMAP_RANGE);
    CHECK(o2n_vmap_check(0,P,P,true,0,P-1)==O2N_VMAP_RANGE);
    CHECK(o2n_vmap_check(1,1,P,false,0,0)==O2N_VMAP_ALIGN);
    CHECK(o2n_vmap_check(0,P,P,true,1,2*P)==O2N_VMAP_ALIGN);
    CHECK(o2n_vmap_check(P,UINT64_MAX,UINT64_MAX,false,0,0)==O2N_VMAP_RANGE);
    CHECK(!strcmp(o2n_vmap_why(0),"ok") && !strcmp(o2n_vmap_why(99),"unknown"));
    CHECK(strstr(o2n_vmap_why(1),"outside") && strstr(o2n_vmap_why(2),"64 KiB"));
    O2nVmapRun r={P,4*P,8*P,5,7}, out[2];
    for (unsigned lo=0;lo<7;++lo) for(unsigned hi=lo;hi<7;++hi) {
        bool overlap=lo<hi && lo<5 && hi>1;
        CHECK(o2n_vmap_overlaps(&r,lo*P,hi*P)==overlap);
        unsigned count=o2n_vmap_cut(&r,lo*P,hi*P,out);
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
    const unsigned dk[]={0x2a,1,0x46,0x7b,0x46,0xc3};
    for(unsigned i=0;i<6;++i) {
        unsigned f=0x31+i;
        CHECK(o2n_nvn_storage_class(f,0,0)==classes[i]);
        CHECK(o2n_nvn_raw_storage_class(f,0)==raw[i]);
        CHECK(o2n_nvn_dk_kind(f,0,0)==dk[i]);
        CHECK(o2n_nvn_storage_class(f,NVN_TEX_LINEAR,0)==0x100);
        CHECK(o2n_nvn_raw_storage_class(f,NVN_TEX_LINEAR_RENDER_TARGET)==1);
        CHECK(o2n_nvn_dk_kind(f,0,NVN_TARGET_BUFFER)==0);
    }
    CHECK(o2n_nvn_raw_storage_class(0,0)==0);
    CHECK(o2n_nvn_raw_storage_class(1,0)==2);
    const int map[]={0xfe,1,0x2a,0x46,0xc3,0x46,0xfe,-1,0xfe,0xfe,0x2a,1,0x46,0xc3,0x46};
    for(unsigned base=0x100;base<=0x300;base+=0x200) for(unsigned k=0;k<16;++k) {
        bool known=true;
        unsigned kind=o2n_vmap_kind(base+k,&known);
        int want=k<15?map[k]:-1;
        CHECK(known==(want>=0));
        CHECK(kind==(want<0?0xfeu:(unsigned)want));
    }
    bool known=true;
    CHECK(o2n_vmap_kind(-1,&known)==0xfe && !known);
    CHECK(o2n_nvn_dk_kind(1,0,0)==0xfe);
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
