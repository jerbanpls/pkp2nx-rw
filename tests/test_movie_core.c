// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/movie_core.h>
#include <stdio.h>
static unsigned failures;
#define CHECK(c) do{if(!(c)){fprintf(stderr,"%d: %s\n",__LINE__,#c);++failures;}}while(0)
int main(void)
{
    O2nMvCore c;int32_t i,left,slot;uint64_t wake;uint32_t what,flags;int64_t pts;bool next;
    O2nMvPacket pk;
    o2n_mv_init(&c,64,2);
    CHECK(o2n_mv_acquire_input(&c,1,&i,&left,&wake)==O2N_MV_NO_INPUT);
    o2n_mv_start(&c);
    CHECK(!o2n_mv_acquire_input(&c,1,&i,&left,&wake)&&i==0&&left==3);
    CHECK(o2n_mv_send(&c,i,60,5,0,0,&what)==O2N_MV_BAD_ARG);
    CHECK(!o2n_mv_send(&c,i,4,8,17,0,&what)&&what&O2N_MV_SENT_QUEUED);
    CHECK(o2n_mv_pending(&c)&&o2n_mv_take(&c,&pk,&slot)&&pk.in==0&&pk.pts==17);
    CHECK(o2n_mv_done(&c,&pk,slot,true)==3);
    CHECK(!o2n_mv_acquire_output(&c,&i,&pts,&flags,&left,&next)&&pts==17&&!flags&&!next);
    CHECK(o2n_mv_release(&c,i)&&!o2n_mv_release(&c,i));
    CHECK(!o2n_mv_acquire_input(&c,2,&i,&left,&wake));
    int32_t held=i;
    o2n_mv_reset(&c,100,false);
    for(int j=0;j<3;j++) CHECK(!o2n_mv_acquire_input(&c,101,&i,&left,&wake)&&i!=held);
    CHECK(o2n_mv_acquire_input(&c,101,&i,&left,&wake)==O2N_MV_NO_INPUT&&wake==100+O2N_MV_STALE_NS);
    CHECK(!o2n_mv_acquire_input(&c,wake,&i,&left,&wake)&&i==held);
    CHECK(!o2n_mv_send(&c,i,0,0,33,O2N_MV_FLAG_EOS,&what));
    CHECK(o2n_mv_acquire_input(&c,300000000,&i,&left,&wake)==O2N_MV_NO_INPUT);
    CHECK(o2n_mv_take(&c,&pk,&slot)&&!pk.size);
    CHECK(o2n_mv_done(&c,&pk,slot,false)==2);
    CHECK(!o2n_mv_acquire_output(&c,&i,&pts,&flags,&left,&next)&&flags==O2N_MV_FLAG_EOS);
    CHECK(o2n_mv_rendered(&c,i)>=0);
    O2nMvDefer d={0};uint32_t dec;int32_t ev;
    CHECK(o2n_mv_defer_add(&d,1,O2N_MV_EV_INPUT,100));
    CHECK(o2n_mv_defer_add(&d,1,O2N_MV_EV_INPUT,200)&&d.n==1);
    CHECK(o2n_mv_defer_add(&d,2,O2N_MV_EV_OUTPUT,50));
    CHECK(!o2n_mv_defer_next(&d,49,&dec,&ev,&wake)&&wake==50);
    CHECK(o2n_mv_defer_next(&d,50,&dec,&ev,&wake)&&dec==2);
    o2n_mv_defer_drop(&d,1);CHECK(!d.n);
    if(failures)return 1;
    puts("MOVIE_CORE_PASS");
}
