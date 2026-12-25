// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/commit.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#define B 0x1000000ULL
#define C 0x10000ULL
#define N 256
static O2nCommit c;
static uint64_t bits[N/64], holes[N/64];
static uint32_t zrec[N];
static uint64_t calls, last_addr, last_size;
static uint32_t result;
static bool remap, readable=true, writable=true;
static int fails;
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"%d: %s\n",__LINE__,#x); ++fails; } } while (0)
static uint32_t map(uint64_t a,uint64_t n)
{
    ++calls; last_addr=a; last_size=n; return result;
}
static uint32_t unmap(uint64_t a,uint64_t n)
{
    ++calls; last_addr=a; last_size=n;
    if(remap) o2n_commit_mark(&c,(a-B)/C);
    return result;
}
static uint32_t zin(uint64_t a)
{
    zrec[(a-B)/C]=0; return map(a,C);
}
static void zdrop(uint64_t i){zrec[i]=0;}
static O2nCommitPlan plan(uint64_t base,uint64_t cap,uint32_t shift,uint64_t *map_bits)
{
    return (O2nCommitPlan){base,cap,shift,map_bits,map,unmap};
}
static void setup(void)
{
    memset(bits,0,sizeof bits);
    memset(holes,0,sizeof holes);
    memset(zrec,0,sizeof zrec);
    calls=0; result=0; remap=false;
    O2nCommitPlan whole=plan(B,N*C,16,bits);
    CHECK(o2n_commit_init(&c,&whole));
    CHECK(!c.limit && !c.enabled);
    c.limit=N*C;
    c.enabled=1;
}
static void mapping(void)
{
    CHECK(o2n_commit_bitmap_words(64*C+1,16)==1);
    CHECK(o2n_commit_bitmap_words(65*C,16)==2);
    const O2nCommitPlan wrong[]={plan(B+1,C,16,bits),plan(B,C,11,bits),plan(B,0,16,bits),plan(B,C,16,NULL)};
    for(unsigned i=0;i<4;++i)CHECK(!o2n_commit_init(&c,&wrong[i]));
    setup();
    CHECK(o2n_commit_inside(&c,B) && !o2n_commit_inside(&c,B-1));
    CHECK(!o2n_commit_inside(&c,B+N*C));
    CHECK(!o2n_commit_range(&c,B-1,C+2));
    CHECK(calls==2 && c.chunks==2 && c.pre==2 && bits[0]==3);
    CHECK(o2n_commit_mapped_bytes(&c,B-1,3*C)==2*C);
    CHECK(o2n_commit_unmapped(&c,B,C*3)==C);
    CHECK(!o2n_commit_range(&c,B,2*C) && calls==2);
    CHECK(o2n_commit_mark(&c,63) && !o2n_commit_mark(&c,63));
    result=123;
    O2nCommitTry got=o2n_commit_try_range(&c,B+2*C,1);
    CHECK(got.rc==123 && got.chunk==B+2*C);
    CHECK(!c.fail_count);
    CHECK(o2n_commit_range(&c,B+2*C,1)==123);
    o2n_commit_note_fail(&c,(O2nCommitTry){B+3*C,321});
    CHECK(c.fail_count==2 && c.fail_rc==123 && c.fail_addr==B+2*C);
    result=0;
    o2n_commit_set_holes(&c,holes); holes[0]=1;
    CHECK(!o2n_commit_whole(&c,B) && o2n_commit_unmapped(&c,B,1)==C);
    CHECK(!o2n_commit_range(&c,B,1) && !holes[0] && c.pre==2);
    holes[0]=1; result=77;
    CHECK(o2n_commit_try_range(&c,B,1).rc==77 && holes[0]==1 && !c.filling);
    result=0;
    c.zrec=zrec;c.zin=zin;c.zdrop=zdrop;zrec[1]=4;
    CHECK(o2n_commit_unmapped(&c,B+C,1)==C && !o2n_commit_range(&c,B+C,1) && !zrec[1]);
    CHECK(o2n_commit_bytes(&c)==3*C);
    CHECK(!o2n_commit_drop(&c,B+C+1) && c.chunks==2 && c.dropped==1);
    CHECK(!o2n_commit_mapped(&c,B+C));
    result=8;
    CHECK(o2n_commit_drop(&c,B)==8 && o2n_commit_mapped(&c,B));
    result=0;remap=true;
    CHECK(!o2n_commit_drop(&c,B) && o2n_commit_mapped(&c,B) && last_addr==B);
    remap=false;
    CHECK(!o2n_commit_release(&c) && !c.chunks && !c.pre && !c.fail_count);
}
static uint64_t seen[8], spans[8];static unsigned runs;
static void run(void *ctx,uint64_t a,uint64_t n){(void)ctx; if(runs<8){seen[runs]=a;spans[runs]=n;} ++runs;}
static void fill(uint64_t a,uint64_t n){run(NULL,a,n);}
static int all_zero(const void *a,size_t n){(void)n;return (uintptr_t)a==B+4096?-1:1;}
static bool plain(uint64_t a,uint64_t n){return readable;}
static uint32_t protect(uint64_t a,uint64_t n,bool rw){writable=rw;return 0;}
static int zero(const void *a,size_t n){return readable;}
static void reclaims(void)
{
    setup();o2n_commit_mark(&c,0);o2n_commit_mark(&c,2);
    runs=0;
    CHECK(o2n_commit_zero_fill(&c,B+5,3*C-10,fill)==1 && runs==2);
    CHECK(seen[0]==B+5 && spans[0]==C-5 && seen[1]==B+2*C && spans[1]==C-5);
    uint64_t cursor=1,at;
    O2nCommitWalk walk=o2n_commit_walk(&c,&cursor);
    CHECK(o2n_commit_walk_next(&walk,&at) && at==B+2*C);
    CHECK(o2n_commit_walk_next(&walk,&at) && at==B && cursor==1);
    CHECK(!o2n_commit_walk_next(&walk,&at));
    CHECK(o2n_commit_zero_pages(&c,B,4096,all_zero)==-1);
    runs=0;
    const O2nZeroSearch two={2,all_zero,run,NULL},one={1,zero,run,NULL};
    CHECK(o2n_commit_zero_runs(&c,B,&two)==15 && runs==1 && seen[0]==B+8192);
    CHECK(o2n_commit_zero_runs(&c,B+C,&one)==-1);
    O2nReclaimOps ops={plain,protect,unmap,zero};
    o2n_commit_set_holes(&c,holes);
    writable=true;
    CHECK(o2n_commit_reclaim(&c,B,4096,&ops)==O2N_RECLAIM_DONE);
    CHECK(holes[0]==1 && !writable && c.reclaimed==1);
    CHECK(!o2n_commit_range(&c,B,1));
    result=11;
    CHECK(o2n_commit_reclaim(&c,B,4096,&ops)==O2N_RECLAIM_FAILED && writable);
    result=0;
    CHECK(o2n_commit_reclaim(&c,B,C,&ops)==O2N_RECLAIM_DONE && !o2n_commit_mapped(&c,B));
    CHECK(c.chunks==1 && c.reclaimed==17);
    /* A chunk that lost pages and then leaves whole comes back whole; one that the
       kernel keeps still misses them. */
    CHECK(!holes[0] && !o2n_commit_range(&c,B,1) && o2n_commit_whole(&c,B));
    holes[0]=1;result=11;
    CHECK(o2n_commit_reclaim(&c,B,C,&ops)==O2N_RECLAIM_FAILED && holes[0]==1);
    CHECK(o2n_commit_drop(&c,B)==11 && holes[0]==1);
    result=0;
    CHECK(o2n_commit_reclaim(&c,B,C,&ops)==O2N_RECLAIM_DONE && !holes[0]);
    CHECK(!o2n_commit_range(&c,B,1));holes[0]=1;
    CHECK(!o2n_commit_drop(&c,B) && !holes[0] && !c.filling);
}
static void pcs(void)
{
    setup();
    c.pcs[0]=(O2nCommitPc){11,5,12,2};
    c.pcs[1]=(O2nCommitPc){22,6,23,6};
    c.pc_other=10;c.other_seen=3;
    O2nCommitPc out[2];
    O2nCommitPcList list={.at=out,.room=1};
    o2n_commit_window_pcs(&c,&list);
    CHECK(list.n==1 && out[0].count==3 && list.other==7);
    CHECK(c.pcs[0].seen==5 && !c.pcs[1].pc && c.retired[0].count==6);
    list.room=2;
    o2n_commit_top_pcs(&c,&list);
    CHECK(list.n==2 && out[0].count==6 && out[1].count==5 && list.other==10);
}
static void *mark_thread(void *arg)
{
    (void)arg;
    for(unsigned i=0;i<N;++i)o2n_commit_mark(&c,i);
    return NULL;
}
static void concurrent(void)
{
    setup();pthread_t thread[4];
    for(unsigned i=0;i<4;++i)CHECK(!pthread_create(&thread[i],NULL,mark_thread,NULL));
    for(unsigned i=0;i<4;++i)CHECK(!pthread_join(thread[i],NULL));
    CHECK(c.chunks==N);
}
/* A thread touches memory in the middle of taking it away. Its own map call may
 * come before the unmap, so the chunk has to be mapped again afterwards. */
static uint64_t mapped_at, unmapped_at, step;
static uint32_t map_step(uint64_t a,uint64_t n){(void)a;(void)n;mapped_at=++step;return 0;}
static uint32_t touched(uint64_t a,uint64_t n)
{
    (void)n;o2n_commit_range(&c,a,1);
    unmapped_at=++step;
    return 0;
}
static void races(void)
{
    O2nReclaimOps ops={plain,protect,touched,zero};
    for(unsigned kind=0;kind<3;++kind){
        setup();c.map=map_step;c.unmap=touched;o2n_commit_set_holes(&c,holes);
        readable=true;o2n_commit_range(&c,B,1);
        if(kind==0)CHECK(!o2n_commit_drop(&c,B));
        else CHECK(o2n_commit_reclaim(&c,B,kind==1?C:4096,&ops)==O2N_RECLAIM_DONE);
        if(kind<2)CHECK(o2n_commit_mapped(&c,B) && mapped_at>unmapped_at);
        /* Part of a chunk: the hole is known, so the next touch refills it. */
        else CHECK(!o2n_commit_whole(&c,B) && o2n_commit_unmapped(&c,B,1)==C);
        CHECK(!c.filling);
    }
}
/* Whole words of the bitmap are skipped: compare with a look at every chunk. */
static void words(void)
{
    uint32_t seed=1;
    for(unsigned t=0;t<4000;++t){
        setup();
        for(unsigned i=0;i<N;++i){seed=seed*1664525u+1013904223u;if((seed>>24)<(t%4)*85)o2n_commit_mark(&c,i);}
        uint64_t first=seed%N,n=1+(seed>>9)%(N-first),want=0;
        for(uint64_t i=first;i<first+n;++i)want+=o2n_commit_mapped(&c,B+i*C)?C:0;
        CHECK(o2n_commit_mapped_bytes(&c,B+first*C,n*C)==want);
        CHECK(o2n_commit_unmapped(&c,B+first*C,n*C)==n*C-want);
        uint64_t before=c.chunks;
        CHECK(!o2n_commit_range(&c,B+first*C,n*C) && c.chunks==before+n-want/C);
        CHECK(o2n_commit_mapped_bytes(&c,B+first*C,n*C)==n*C);
    }
}
static void bench(void)
{
    setup();for(unsigned i=0;i<N;++i)o2n_commit_mark(&c,i);
    clock_t start=clock();uint64_t sum=0;
    for(unsigned i=0;i<8000000;++i) {
        uint64_t a=B+(i%(N-5))*C;
        sum+=o2n_commit_try_range(&c,a,5*C).rc;
        sum+=o2n_commit_unmapped(&c,a,5*C);
    }
    printf("bench %.2f M/s checksum %llu\n",8.0*CLOCKS_PER_SEC/(clock()-start),(unsigned long long)sum);
}
int main(int argc,char **argv){if(argc>1){bench();return 0;}mapping();reclaims();pcs();concurrent();races();words();if(fails)return 1;puts("COMMIT_PASS");return 0;}
