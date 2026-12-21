// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/* Synthetic packet and picture identifiers. Expectations follow
 * o2n/vdec_core.h, with event and reset details pinned by binary probes. */
#include <o2n/vdec_core.h>
#include <stdio.h>
static unsigned failures;
#define CHECK(x) do { if (!(x)) { if(failures<30)fprintf(stderr,"%d: %s\n",__LINE__,#x); ++failures; } } while(0)

static O2nVdCore c;
static O2nVdFilled f;
static O2nVdDropped d;
static uint32_t slot,epoch,idx,gen;
static bool full,reopen;
static int ev;
static O2nVdPacket p;

static void init(void){o2n_vd_init(&c);f.n=d.n=0;}
static void reg(unsigned i){CHECK(!o2n_vd_register(&c,i,5,10+i,&full,&f,&d,&ev));}
static void submit(unsigned n){CHECK(!o2n_vd_submit(&c,100+n,n,n==99,&slot,&ev));}
static void take(unsigned n){CHECK(o2n_vd_take(&c,&slot,&p,&epoch,&reopen));CHECK(p.ts==n&&p.size==100+n&&p.eos==(n==99));}
static int done(unsigned pic,bool eos){return o2n_vd_done(&c,epoch,pic,64,32,p.ts,eos,&f,&d);}
static void buffers(void)
{
    init();
    CHECK(o2n_vd_start(&c)==O2N_VD_EV_SIGNAL && o2n_vd_pending(&c)==0);
    CHECK(o2n_vd_acquire(&c,&idx,&gen)==O2N_VD_RC_NONE);
    CHECK(o2n_vd_release(&c,0,&f,&d,&ev)==O2N_VD_RC_BAD_ARG);
    CHECK(o2n_vd_register(&c,O2N_VD_BUFS,0,0,&full,&f,&d,&ev)==O2N_VD_RC_BAD_ARG);
    CHECK(o2n_vd_sync_reached(&c,O2N_VD_BUFS,99));
    for(unsigned i=0;i<O2N_VD_FIFO+1;i++){reg(i);CHECK(full==(i==O2N_VD_FIFO));}
    CHECK(c.pcount==O2N_VD_FIFO+1&&c.fcount==O2N_VD_FIFO);
    for(unsigned i=0;i<O2N_VD_FIFO;i++){
        CHECK(!o2n_vd_acquire(&c,&idx,&gen)&&idx==i&&gen==1);
        CHECK(!o2n_vd_sync_reached(&c,idx,gen));
    }
    CHECK(o2n_vd_acquire(&c,&idx,&gen)==O2N_VD_RC_NONE);
    uint16_t w,h;int64_t ts;bool eos;
    CHECK(o2n_vd_props(&c,0,&w,&h,&ts,&eos)==O2N_VD_RC_NONE);
    submit(1);take(1);CHECK(done(100,false)==O2N_VD_EV_KEEP);
    CHECK(f.n==1&&f.idx[0]==0&&c.pictures==1);
    CHECK(o2n_vd_sync_reached(&c,0,1)&&!o2n_vd_sync_reached(&c,0,2));
    CHECK(!o2n_vd_props(&c,0,&w,&h,&ts,&eos)&&w==64&&h==32&&ts==1&&!eos);
    CHECK(!o2n_vd_release(&c,0,&f,&d,&ev)&&ev==O2N_VD_EV_KEEP&&d.n==1&&d.pic[0]==100);
    CHECK(!o2n_vd_sync_reached(&c,0,1));
    CHECK(!o2n_vd_acquire(&c,&idx,&gen)&&idx==0&&gen==2);
    submit(2);take(2);done(101,false);
    CHECK(f.n==2&&f.idx[1]==1);
    CHECK(!o2n_vd_unregister(&c,1,&d)&&d.n==2&&d.pic[1]==101);
    CHECK(!o2n_vd_sync_reached(&c,1,1));
    CHECK(!o2n_vd_unregister(&c,2,&d));
    submit(3);take(3);done(102,true);
    CHECK(f.n==3&&f.idx[2]==3&&!o2n_vd_props(&c,3,&w,&h,&ts,&eos)&&eos);
    reg(3);CHECK(d.n==3&&d.pic[2]==102&&c.buf[3].gen==2);
}
static void queued(void)
{
    init();
    for(unsigned i=0;i<O2N_VD_HOLD;i++){
        submit(i);CHECK(slot==i&&ev==(i+1<O2N_VD_READY?O2N_VD_EV_SIGNAL:O2N_VD_EV_CLEAR));
    }
    CHECK(o2n_vd_submit(&c,0,0,0,&slot,&ev)==O2N_VD_RC_BUSY&&ev==O2N_VD_EV_CLEAR&&c.refused==1);
    for(unsigned i=0;i<O2N_VD_PICS;i++){take(i);CHECK(slot==i);CHECK(done(100+i,false)==O2N_VD_EV_CLEAR);}
    CHECK(c.nheld==O2N_VD_PICS&&o2n_vd_pending(&c)==O2N_VD_HOLD);
    CHECK(!o2n_vd_take(&c,&slot,&p,&epoch,&reopen));
    for(unsigned i=0;i<O2N_VD_PICS;i++){reg(i);CHECK(ev==O2N_VD_EV_CLEAR&&c.buf[i].pic==100+i);}
    CHECK(c.nheld==0&&c.pictures==O2N_VD_PICS);
    for(unsigned i=O2N_VD_PICS;i<O2N_VD_HOLD;i++){
        take(i);CHECK(slot==i);
        int after=O2N_VD_HOLD-i-1;
        CHECK(done(O2N_VD_NO_PIC,false)==(after>=O2N_VD_READY?O2N_VD_EV_CLEAR:
                     after==O2N_VD_READY-1?O2N_VD_EV_SIGNAL:O2N_VD_EV_KEEP));
    }
    CHECK(o2n_vd_pending(&c)==0);
    submit(99);CHECK(slot==0);take(99);
    CHECK(done(O2N_VD_NO_PIC,true)==O2N_VD_EV_KEEP&&c.eos_pending);
    reg(7);CHECK(c.buf[7].filled&&c.buf[7].eos&&c.buf[7].pic==O2N_VD_NO_PIC&&!c.eos_pending);
    submit(50);take(50);submit(51);
    CHECK(o2n_vd_reset(&c,&d)==O2N_VD_EV_SIGNAL&&c.busy&&c.epoch==1&&c.reopen&&c.qcount==0);
    submit(52);
    CHECK(!o2n_vd_take(&c,&slot,&p,&epoch,&reopen));
    unsigned before=d.n;
    CHECK(done(777,false)==O2N_VD_EV_KEEP&&d.n==before+1&&d.pic[before]==777);
    take(52);CHECK(epoch==1&&reopen&&!c.reopen);
    done(888,false);CHECK(c.nheld==1);
    CHECK(o2n_vd_reset(&c,&d)==O2N_VD_EV_SIGNAL&&d.pic[d.n-1]==888&&c.nheld==0);
}
int main(void){buffers();queued();if(failures)return 1;puts("VDEC_CORE_PASS");}
