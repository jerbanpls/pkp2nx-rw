// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/movie_core.h>
#include <stdio.h>
static unsigned failures;
#define CHECK(c) do{if(!(c)){fprintf(stderr,"%d: %s\n",__LINE__,#c);++failures;}}while(0)

/* Takes every input there is: each at most once, and `want` of them. */
static void acquire_all(O2nMvCore *c, int want)
{
    bool seen[O2N_MV_NIN] = {false};
    int32_t i, left;
    uint64_t wake;
    int n = 0;
    while (n <= O2N_MV_NIN && !o2n_mv_acquire_input(c, 1, &i, &left, &wake)) {
        CHECK(i >= 0 && i < O2N_MV_NIN && !seen[i]);
        seen[i] = true;
        n++;
    }
    CHECK(n == want);
}

/* An input the decoder is working on is sent once more, or is free again before
   the decoder is through: it must never be in the free line twice. */
static void input_in_use_again(void)
{
    O2nMvCore c;
    O2nMvPacket pk;
    int32_t i, left, slot;
    uint64_t wake;
    uint32_t what;

    /* Sent again: accepted and decoded as well; free once, after the second. */
    o2n_mv_init(&c, 64, 4);
    o2n_mv_start(&c);
    CHECK(!o2n_mv_acquire_input(&c, 1, &i, &left, &wake) && i == 0);
    CHECK(!o2n_mv_send(&c, 0, 0, 8, 1, 0, &what));
    CHECK(o2n_mv_take(&c, &pk, &slot));
    CHECK(!o2n_mv_send(&c, 0, 0, 8, 2, 0, &what) && what == O2N_MV_SENT_QUEUED);
    CHECK(o2n_mv_done(&c, &pk, slot, true) & 1u << O2N_MV_EV_INPUT);
    acquire_all(&c, 3);
    CHECK(o2n_mv_take(&c, &pk, &slot) && pk.in == 0 && pk.pts == 2);
    o2n_mv_done(&c, &pk, slot, true);
    acquire_all(&c, 1);

    /* The second is the end: all four inputs were back, and a fifth place in the
       line would be written over what lies behind it. */
    o2n_mv_init(&c, 64, 4);
    o2n_mv_start(&c);
    CHECK(!o2n_mv_send(&c, 0, 0, 8, 1, 0, &what) && o2n_mv_take(&c, &pk, &slot));
    CHECK(!o2n_mv_send(&c, 0, 0, 8, 2, O2N_MV_FLAG_EOS, &what));
    o2n_mv_done(&c, &pk, slot, true);
    CHECK(c.ninfree == 3);
    CHECK(o2n_mv_take(&c, &pk, &slot));
    o2n_mv_done(&c, &pk, slot, true);
    CHECK(c.ninfree == 4);

    /* Free already, then with the client already. The decoder's thread does not
       reset while it works, but the line must hold even then. */
    for (int owned = 0; owned < 2; owned++) {
        o2n_mv_init(&c, 64, 4);
        o2n_mv_start(&c);
        CHECK(!o2n_mv_send(&c, 0, 0, 8, 1, 0, &what) && o2n_mv_take(&c, &pk, &slot));
        o2n_mv_reset(&c, 1, false);
        if (owned) {
            CHECK(!o2n_mv_acquire_input(&c, 1, &i, &left, &wake) && i == 0);
        }
        o2n_mv_done(&c, &pk, slot, true);
        acquire_all(&c, 4 - owned);
    }
}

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
    input_in_use_again();
    if(failures)return 1;
    puts("MOVIE_CORE_PASS");
}
