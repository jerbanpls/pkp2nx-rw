// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/fpsblock.h>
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
int main(int argc, char **argv)
{
    unsigned char mem[180]={0}, *b=mem+4;
    o2n_wr32(b,O2N_FPS_MAGIC);
    CHECK(o2n_fps_find(mem,178)==4 && o2n_fps_find(mem,177)==-1);
    O2nFpsState s={0};
    if (argc>1) {
        s.res_on=1;
        clock_t start=clock();
        for (unsigned i=1;i<=6000000;++i) {
            o2n_fps_bind(&s,1,1280,720);
            o2n_fps_viewport(&s,0,0,1280,720);
            o2n_fps_scissor(&s,0,0,1024,640);
            o2n_fps_frame(b,&s,i*100ull,6000);
        }
        printf("%.2f M/s fps=%u\n",6.0*CLOCKS_PER_SEC/(clock()-start),b[4]);
        return 0;
    }
    o2n_fps_bind(&s,1,1280,720);
    CHECK(!s.depths[0].calls);
    b[64]=b[65]=255;
    b[10]=77;
    o2n_fps_frame(b,&s,100,100);
    CHECK(s.res_on && b[9] && b[14]==1 && b[10]==77 && !b[64]);
    o2n_fps_bind(&s,0,1280,720);
    o2n_fps_bind(&s,1,100,160);
    o2n_fps_bind(&s,1,361,200);
    o2n_fps_bind(&s,1,120,200);
    o2n_fps_bind(&s,1,120,200);
    CHECK(s.depths[0].calls==2 && !s.depths[1].calls);
    o2n_fps_viewport(&s,1,0,800,600);
    o2n_fps_viewport(&s,0,0,1000.8f,600.9f);
    o2n_fps_scissor(&s,0,0,1000,600);
    o2n_fps_scissor(&s,0,0,800,500);
    CHECK(s.views[0].w==1000 && s.views[0].calls==1 && s.views[1].w==800);
    o2n_fps_frame(b,&s,110,100);
    CHECK(b[64]==2 && b[112]==1 && !s.views[0].calls && o2n_rd32(b+15)==10);
    /* Black-box: exponential average gives the latest duration 10 percent. */
    o2n_fps_frame(b,&s,130,100);
    float avg;
    memcpy(&avg,b+5,sizeof avg);
    CHECK(s.avg==11 && avg>9.09f && avg<9.10f);
    o2n_fps_frame(b,&s,200,100);
    CHECK(b[4]==3 && o2n_rd64(b+165)==4 && s.count==1);
    O2nFpsLimit l={.interval=10};
    CHECK(!o2n_fps_limit_wait(&l,1) && o2n_fps_limit_wait(&l,6)==5);
    O2nPace p={0};
    for (int i=0;i<30;++i) o2n_pace_step(&p,true,7000,false,16000);
    CHECK(p.d_us==2000 && o2n_pace_step(&p,false,0,true,16000)==1000);
    if (failures) return 1;
    puts("FPSBLOCK_PASS");
}
