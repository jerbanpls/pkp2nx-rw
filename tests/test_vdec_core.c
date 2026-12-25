// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
/* Synthetic packet and picture identifiers. Expectations follow
 * o2n/vdec_core.h, with event and reset details pinned by binary probes. */
#include <o2n/vdec_core.h>
#include <stdio.h>
static unsigned failures;
#define CHECK(x) do { if (!(x)) { if(failures<30)fprintf(stderr,"%d: %s\n",__LINE__,#x); ++failures; } } while(0)

static O2nVdCore c;
static O2nVdOutcome o;
static O2nVdJob job;
static O2nVdTicket t;

static void reg(unsigned i){CHECK(o2n_vd_register(&c,i,5,10+i,&o));}
static bool submit(unsigned n){return o2n_vd_submit(&c,(O2nVdPacket){.size=100+n,.ts=n,.eos=n==99});}
static void take(unsigned n){CHECK(o2n_vd_take(&c,&job));CHECK(job.packet.ts==n&&job.packet.size==100+n&&job.packet.eos==(n==99));}
static int done(unsigned pic){o2n_vd_done(&c,&job,pic,64,32,&o);return o.ev;}
static bool filled(unsigned i){return o.nfilled==1&&o.filled[0]==i;}
static bool dropped(unsigned pic){return o.ndropped==1&&o.dropped[0]==pic;}
static void buffers(void)
{
    o2n_vd_init(&c);
    CHECK(o2n_vd_wants_more(&c)&&o2n_vd_pending(&c)==0);
    CHECK(!o2n_vd_acquire(&c,&t));
    CHECK(!o2n_vd_release(&c,0,&o)&&!o.nfilled&&!o.ndropped&&o.ev==O2N_VD_EV_KEEP);
    CHECK(!o2n_vd_register(&c,O2N_VD_BUFS,0,0,&o));
    CHECK(!o2n_vd_unregister(&c,O2N_VD_BUFS,&o));
    CHECK(o2n_vd_reached(&c,(O2nVdTicket){O2N_VD_BUFS,99}));
    CHECK(!o2n_vd_picture(&c,O2N_VD_BUFS));
    for(unsigned i=0;i<O2N_VD_FIFO+1;i++){reg(i);CHECK(o.not_offered==(i==O2N_VD_FIFO));}
    CHECK(c.empties.count==O2N_VD_FIFO+1&&c.offers.count==O2N_VD_FIFO);
    for(unsigned i=0;i<O2N_VD_FIFO;i++)
        CHECK(o2n_vd_acquire(&c,&t)&&t.buf==i&&t.gen==1&&!o2n_vd_reached(&c,t));
    CHECK(!o2n_vd_acquire(&c,&t));
    CHECK(!o2n_vd_picture(&c,0));
    CHECK(submit(1));take(1);CHECK(done(100)==O2N_VD_EV_KEEP);
    CHECK(filled(0)&&c.pictures==1);
    CHECK(o2n_vd_reached(&c,(O2nVdTicket){0,1})&&!o2n_vd_reached(&c,(O2nVdTicket){0,2}));
    const O2nVdPicture *p=o2n_vd_picture(&c,0);
    CHECK(p&&p->w==64&&p->h==32&&p->ts==1&&!p->eos);
    CHECK(o2n_vd_release(&c,0,&o)&&o.ev==O2N_VD_EV_KEEP&&dropped(100));
    CHECK(!o2n_vd_reached(&c,(O2nVdTicket){0,1}));
    CHECK(o2n_vd_acquire(&c,&t)&&t.buf==0&&t.gen==2);
    CHECK(submit(2));take(2);done(101);
    CHECK(filled(1));
    CHECK(o2n_vd_unregister(&c,1,&o)&&dropped(101));
    CHECK(!o2n_vd_reached(&c,(O2nVdTicket){1,1}));
    CHECK(o2n_vd_unregister(&c,2,&o)&&!o.ndropped);
    CHECK(submit(99));take(99);done(102);
    p=o2n_vd_picture(&c,3);
    CHECK(filled(3)&&p&&p->eos&&p->pic==102);
    reg(3);CHECK(dropped(102)&&c.buf[3].gen==2);
    c.buf[3].gen=UINT32_MAX;reg(3);CHECK(c.buf[3].gen==1);
}
static void queued(void)
{
    o2n_vd_init(&c);
    for(unsigned i=0;i<O2N_VD_HOLD;i++){
        CHECK(o2n_vd_next_place(&c)==(int)i&&submit(i)&&c.submits==i+1);
        CHECK(o2n_vd_wants_more(&c)==(i+1<O2N_VD_READY));
    }
    CHECK(o2n_vd_next_place(&c)==-1&&!submit(0)&&c.refused==1&&c.submits==O2N_VD_HOLD);
    for(unsigned i=0;i<O2N_VD_PICS;i++){take(i);CHECK(job.place==i);CHECK(done(100+i)==O2N_VD_EV_CLEAR);}
    CHECK(c.nheld==O2N_VD_PICS&&o2n_vd_pending(&c)==O2N_VD_HOLD);
    CHECK(!o2n_vd_take(&c,&job));
    for(unsigned i=0;i<O2N_VD_PICS;i++){reg(i);CHECK(o.ev==O2N_VD_EV_CLEAR&&filled(i)&&c.buf[i].show.pic==100+i);}
    CHECK(c.nheld==0&&c.pictures==O2N_VD_PICS);
    for(unsigned i=O2N_VD_PICS;i<O2N_VD_HOLD;i++){
        take(i);CHECK(job.place==i);
        int after=O2N_VD_HOLD-i-1;
        CHECK(done(O2N_VD_NO_PIC)==(after>=O2N_VD_READY?O2N_VD_EV_CLEAR:
                     after==O2N_VD_READY-1?O2N_VD_EV_SIGNAL:O2N_VD_EV_KEEP));
    }
    CHECK(o2n_vd_pending(&c)==0);
}
/* The end of a stream, and starting over. */
static void ends(void)
{
    o2n_vd_init(&c);
    CHECK(submit(99));take(99);
    CHECK(done(O2N_VD_NO_PIC)==O2N_VD_EV_KEEP&&c.end_waits);
    reg(7);CHECK(filled(7)&&c.buf[7].show.eos&&c.buf[7].show.pic==O2N_VD_NO_PIC&&!c.end_waits);
    CHECK(submit(50));take(50);CHECK(submit(51));
    o2n_vd_reset(&c,&o);
    CHECK(o.ev==O2N_VD_EV_SIGNAL&&o2n_vd_pending(&c)==1);
    CHECK(submit(52));
    O2nVdJob other;
    CHECK(!o2n_vd_take(&c,&other));
    CHECK(done(777)==O2N_VD_EV_KEEP&&dropped(777)&&!o.nfilled);
    take(52);CHECK(job.epoch==1&&job.reopen);
    done(888);CHECK(c.nheld==1);
    CHECK(submit(53));take(53);CHECK(!job.reopen);done(889);
    reg(1);CHECK(filled(1));
    o2n_vd_reset(&c,&o);
    CHECK(o.ev==O2N_VD_EV_SIGNAL&&dropped(889)&&c.nheld==0&&o2n_vd_picture(&c,1));
    o2n_vd_close(&c,&o);
    CHECK(o.ev==O2N_VD_EV_KEEP&&dropped(888)&&!c.buf[1].reg&&!c.epoch);
}
/* What the game has and waits for. */
static void awaited(void)
{
    o2n_vd_init(&c);
    for(unsigned i=0;i<3;i++)reg(i);
    CHECK(!o2n_vd_awaited(&c));
    CHECK(submit(1));take(1);done(100);
    CHECK(filled(0)&&!o2n_vd_awaited(&c));
    CHECK(o2n_vd_acquire(&c,&t)&&t.buf==0&&!o2n_vd_awaited(&c));
    CHECK(o2n_vd_acquire(&c,&t)&&t.buf==1&&o2n_vd_awaited(&c)==1);
    o2n_vd_reset(&c,&o);
    CHECK(o2n_vd_awaited(&c)==1);
    CHECK(o2n_vd_unregister(&c,1,&o)&&!o2n_vd_awaited(&c));
}
int main(void){buffers();awaited();queued();ends();if(failures)return 1;puts("VDEC_CORE_PASS");}
