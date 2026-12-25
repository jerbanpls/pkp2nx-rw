// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/passtime.h>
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
    static O2nPassTable t;
    o2n_pt_init(&t);
    O2nPassShape s={.w=1200,.h=600,.cfmt=4,.ncolor=1};
    unsigned a=o2n_pt_find(&t,&s,1,0);
    CHECK(a==O2N_PT_FIRST && o2n_pt_find(&t,&s,1,0)==a);
    o2n_pt_draw(&t,a,11);
    o2n_pt_draw_vs(&t,a,12);
    o2n_pt_draw_vp(&t,a,600,300);
    o2n_pt_draw_vp(&t,a,1200,600);
    CHECK(t.e[a].vp_hist[5]==1 && t.e[a].vp_hist[10]==1);
    s.w=1000; s.h=500;
    unsigned b=o2n_pt_find(&t,&s,1,0);
    CHECK(a!=b && o2n_pt_find(&t,&s,2,0)==b);
    CHECK(o2n_pt_merge_sizes(&t,2)==1 && !t.e[a].used);
    CHECK(t.e[b].draws==1 && t.e[b].viewports.min.w==600 && t.e[b].viewports.max.h==600);
    CHECK(t.e[b].sizes.min.w==1000 && t.e[b].sizes.max.w==1200);
    for (unsigned i=0;i<100;++i) {
        o2n_pt_draw(&t,b,i%2 ? 1 : 10+i);
        o2n_pt_draw_vs(&t,b,3);
    }
    unsigned hits=0;
    for (int i=0;i<8;++i) if (t.e[b].ps_key[i]==1) hits+=t.e[b].ps_n[i];
    CHECK(hits && hits<=50);
    s.w=800; s.h=400;
    CHECK(o2n_pt_find(&t,&s,3,0)==b);
    O2nPassShape cs={.cs=42};
    a=o2n_pt_find(&t,&cs,3,0);
    o2n_pt_dispatch(&t,a,9);
    CHECK(t.e[a].dispatches==1 && t.e[a].groups==9);
    uint64_t ts[]={1,4,9,14,22,25,29,33,40}, ctr[]={0,3,8,10,2,5,7,8,10};
    const uint64_t *counters[O2N_PT_CTRS]={ctr};
    uint8_t kind[]={0,1,2,0,2,0,2,0,2}, shape[]={0,a,b,0,b,0,a,0,b};
    uint8_t from[]={0,0,0,129,0,0,0,2,0};
    uint16_t order[5];
    O2nPassStamps marks={9,ts,kind,shape,from,counters};
    O2nPassTime sum;
    ts[8]=0;
    CHECK(!o2n_pt_charge(&t,&marks,&sum) && !t.e[a].ticks);
    ts[8]=40;
    CHECK(o2n_pt_charge(&t,&marks,&sum));
    CHECK(sum.busy==27 && sum.end==40 && sum.submits==4 && t.e[a].ticks==7 && t.e[b].ticks==20);
    CHECK(t.e[b].ctr[0]==7 && o2n_pt_order(&t,order,1)==1 && order[0]==b);
    O2nPassGaps gaps=o2n_pt_gaps(&marks);
    CHECK(gaps.split==5 && gaps.split_unshown==5 && gaps.late==3 && gaps.first==1);
    o2n_pt_reset(&t);
    /* Black-box: reset starts the new size range at the current target. */
    CHECK(!t.e[b].ticks && t.e[b].used && t.e[b].sizes.max.w==800 && !t.e[b].draws);
    ts[1]=0;
    marks.ctr=NULL;
    CHECK(o2n_pt_charge(&t,&marks,&sum) && sum.busy==19 && sum.submits==3);
    ts[1]=4;

    static O2nDrawTable d;
    o2n_dt_init(&d);
    const O2nDrawKind one={a,2,3}, two={b,4,5};
    uint16_t x=o2n_dt_find(&d,&one,1), y=o2n_dt_find(&d,&two,2);
    CHECK(x!=y && x==o2n_dt_find(&d,&one,1));
    /* the same pass and vertex shader with another pixel shader is another draw */
    static O2nDrawTable other;
    o2n_dt_init(&other);
    const O2nDrawKind ps={a,2,9};
    CHECK(o2n_dt_find(&other,&one,1)!=o2n_dt_find(&other,&ps,1));
    uint16_t ids[]={x,y,O2N_DT_NONE,y,O2N_DT_NONE,x,O2N_DT_NONE,y,O2N_DT_NONE},rank[4];
    bool start[]={true,false,false,true,false,true,false,true,false};
    CHECK(o2n_dt_charge(&d,&(O2nDrawStamps){9,ts,start,ids,counters}));
    CHECK(d.frames==1 && d.marks==9 && d.busy==27 && d.e[x].ticks==7 && d.e[y].draws==3);
    CHECK(o2n_dt_order(&d,rank,4)==2 && rank[0]==y);
    static O2nDrawPasses sums;
    o2n_dt_by_pass(&d,&sums);
    CHECK(sums.count==2 && sums.ticks==27 && sums.pass[0].pass==b && sums.pass[0].ticks==20);
    o2n_dt_reset(&d,2);
    CHECK(!d.frames && !d.marks && !d.e[x].used && d.e[y].used && !d.e[y].ticks);
    CHECK(o2n_gpu_ticks_to_ns(384)==625);
    if (failures) return 1;
    puts("PASSTIME_PASS");
}
