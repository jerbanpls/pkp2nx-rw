// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/pgate.h>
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
    O2nPgateFrames frames = {0};
    O2nPgateCtl c;
    o2n_pgate_ctl_init(&c,0,2);
    if (argc > 1) {
        clock_t start = clock();
        for (unsigned i=0; i<30000000; ++i)
            if (o2n_pgate_frame(&frames, c.k, i&1))
                o2n_pgate_ctl_note(&c, frames.last_group, 20000+(i%17000), 14000);
        printf("%.2f M/s shown=%llu\n",30.0*CLOCKS_PER_SEC/(clock()-start),
               (unsigned long long)frames.shown);
        return 0;
    }
    CHECK(o2n_pgate_k_max(0)==4 && o2n_pgate_k_max(9)==4);
    CHECK(o2n_pgate_k_min(29,0)==3 && o2n_pgate_k_min(10,2)==2);
    CHECK(o2n_pgate_frame(&frames,1,false));
    CHECK(!o2n_pgate_frame(&frames,2,true));
    CHECK(!o2n_pgate_frame(&frames,2,false));
    CHECK(o2n_pgate_frame(&frames,2,false));
    CHECK(frames.waited==1 && frames.forced==1 && frames.last_group==3);
    o2n_pgate_frame(&frames,2,false);
    o2n_pgate_restart(&frames);
    CHECK(!frames.since);
    CHECK(o2n_pgate_ctl_note(&c,1,100000,0)==1 && c.hitches==1);
    for (int i=0;i<3;++i) o2n_pgate_ctl_note(&c,1,33334,1);
    CHECK(c.k==2 && c.ups==1);
    for (int i=0;i<60;++i) o2n_pgate_ctl_note_fewer(&c,2,33334,30000,1000);
    CHECK(c.k==1 && c.downs==1 && c.settle==3);
    for (int i=0;i<6;++i) o2n_pgate_ctl_note(&c,1,33334,1);
    CHECK(c.k==2 && c.spare_need==120);
    O2nSteps s;
    o2n_steps_init(&s,30,3);
    CHECK(o2n_steps_next(&s,0)==2);
    /* Black-box: carry saturates at half a refresh. */
    CHECK(o2n_steps_next(&s,1000)==2 && s.carry_us==-8333);
    CHECK(o2n_steps_next(&s,90000)==3 && s.carry_us==8333);
    CHECK(o2n_steps_next(&s,200000)==2 && s.gaps==1 && s.steps==9);
    O2nSgtCount t={0};
    CHECK(o2n_sgt_step(&t,1,10,5,1,1)==-1);
    CHECK(o2n_sgt_step(&t,20,10,5,1,1)==0);
    CHECK(o2n_sgt_step(&t,1,10,5,1,1)==1);
    O2nRepeat r={0};
    uint64_t key=o2n_repeat_hash("a",1,0);
    CHECK(key==0xaf63dc4c8601ec8cULL && o2n_repeat_hash("",0,12)==0xcbf29ce484222329ULL);
    CHECK(o2n_repeat_look(&r,key,1).age==UINT32_MAX);
    CHECK(!o2n_repeat_seen(&r,key,1));
    o2n_repeat_seen(&r,key,2);
    o2n_repeat_seen(&r,key,2);
    CHECK(o2n_repeat_look(&r,key,2).streak==2 && o2n_repeat_look(&r,key,4).age==2);
    CHECK(!o2n_repeat_look(&r,key,3).streak);
    if (failures) return 1;
    puts("PGATE_PASS");
}
