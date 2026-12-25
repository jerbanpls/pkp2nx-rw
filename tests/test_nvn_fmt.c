// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/nvn_fmt.h>
#include <stdio.h>
static int failures;
#define CHECK(c) do { if(!(c)){fprintf(stderr,"line %d: %s\n",__LINE__,#c);++failures;} }while(0)
static uint64_t digest=14695981039346656037ULL;
static void add(unsigned n){digest=(digest^n)*1099511628211ULL;}
int main(void)
{
    /* Numerical ABI and device capabilities, fingerprinted by querying
       the original object across the complete enumerated domains. */
    for(unsigned i=0;i<256;++i) {
        const O2nNvnFormat *f=o2n_nvn_format(i);
        add(!!f);
        if(f){add(f->image);add(f->vsize);add(f->vtype);add(f->flags);}
        const O2nBlock b=o2n_dk_block(i);
        add(b.bytes);if(b.bytes){add(b.w);add(b.h);}else CHECK(b.w==1 && b.h==1);
        int32_t value=0;
        bool ok=o2n_nvn_device_info(i,&value);add(ok);if(ok)add(value);
    }
    printf("ABI %016llx\n",(unsigned long long)digest);
    CHECK(digest==0x1039fffe0c0ee8e4ULL);
    CHECK(o2n_nvn_format(0x25)->image==28 && !o2n_nvn_format(0x9d));
    bool partial=true;
    CHECK(o2n_nvn_dk_depth(9,7,&partial)==2 && partial);
    CHECK(o2n_nvn_dk_depth(9,12,&partial)==2 && !partial);
    CHECK(o2n_nvn_dk_depth(2,0,&partial)==1 && !partial);
    uint32_t word=5; /* no size, no type */
    CHECK(o2n_nvn_vattrib_mend(&word) && word==0x3a400045);
    CHECK(!o2n_nvn_vattrib_mend(&word) && word==0x3a400045);
    word=7u<<27; /* no size */
    CHECK(o2n_nvn_vattrib_mend(&word) && word==0x3a400040);
    uint32_t tic[8]={0};tic[2]=3u<<21;tic[4]=20;tic[5]=10;
    CHECK(o2n_nvn_tic_view_dims(tic,68,37) && tic[4]==5 && tic[5]==2);
    CHECK(!o2n_nvn_tic_view_dims(tic,68,68));
    int32_t value;
    g_o2n_nvn_device.api_minor=19;CHECK(o2n_nvn_device_info(1,&value)&&value==19);
    g_o2n_nvn_device.command_min=2048;CHECK(o2n_nvn_device_info(0x15,&value)&&value==2048);
    if(failures)return 1;
    puts("NVN_FMT_PASS");
}
