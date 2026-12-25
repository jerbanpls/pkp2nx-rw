// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/giveback.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)


#define C O2N_GB_CHUNK
#define B (100*C)
static O2nGiveback g;
static int calls, fail;
static bool marked, writable;
static uint32_t unmap(uint64_t a,uint64_t n)
{
    ++calls;
    if (marked) CHECK(o2n_gb_out(&g,a,n)==n);
    return fail;
}
static uint32_t map(uint64_t a,uint64_t n) { return fail; }
static int zero(const void *p,size_t n)
{
    uintptr_t a=(uintptr_t)p;
    return a==B+2*C ? 0 : a==B+3*C ? -1 : 1;
}
static bool plain(uint64_t a,uint64_t n) { return true; }
static uint32_t protect(uint64_t a,uint64_t n,bool rw) { writable=rw; return 0; }
static uint64_t hash(uint64_t a,uint64_t n) { return a+n; }

int main(int argc, char **argv)
{
    uint64_t bits[2]={0}, dropped[2]={0}, kept[2]={0}, lost[2]={0}, reused[2]={0};
    O2nGbOps ops={unmap,map,zero};
    O2nReclaimOps reclaim={plain,protect,unmap,zero};
    /* Original counts complete chunks only. */
    CHECK(!o2n_gb_words(1) && o2n_gb_words(65*C)==2);
    CHECK(!o2n_gb_init(&g,B+1,C,bits) && !o2n_gb_init(&g,B,0,bits));
    CHECK(o2n_gb_init(&g,B,65*C,bits));
    g.dropped=dropped;
    CHECK(o2n_gb_give(&g,B-1,6*C+1,&ops)==4*C && calls==2);
    CHECK(g.out==4*C && g.given==4*C && g.peak==4*C);
    CHECK(o2n_gb_is_out(&g,B+9) && !o2n_gb_is_out(&g,B-1));
    CHECK(o2n_gb_out(&g,B+1,5*C)==2*C);
    fail=7;
    CHECK(o2n_gb_back(&g,B,1,&ops)==7 && g.out==4*C);
    CHECK(!o2n_gb_drop(&g,B+2*C,2*C,&ops) && g.out==4*C);
    fail=0;
    CHECK(!o2n_gb_back(&g,B,6*C,&ops) && g.taken==4*C);
    marked=true;
    CHECK(o2n_gb_drop(&g,B+63*C,2*C,&ops)==2*C);
    CHECK(o2n_gb_drop_check(&g,B+64*C-1,2)==2*C && g.drop_bytes==2*C);
    CHECK(o2n_gb_forget(&g,B+63*C+1,2*C)==C);
    CHECK(!o2n_gb_back(&g,B+63*C,1,&ops));
    CHECK(!o2n_gb_drop_check(&g,B,65*C));
    CHECK(o2n_gb_reclaim(&g,B+2*C,C,&reclaim)==O2N_RECLAIM_NOT_ZERO && writable);
    fail=8;
    CHECK(o2n_gb_reclaim(&g,B,C,&reclaim)==O2N_RECLAIM_FAILED && writable && !g.out);
    fail=0;
    CHECK(o2n_gb_reclaim(&g,B,C,&reclaim)==O2N_RECLAIM_DONE && g.reclaimed==C);
    CHECK(o2n_gb_reclaim(&g,B,C,&reclaim)==O2N_RECLAIM_BUSY);
    O2nGbKeep k={.of=&g,.hash=hash,.bits=kept,.reused=reused,.lost=lost};
    CHECK(o2n_gb_keep(&k,B,19*C)==18*C && k.n==2 && k.bytes==18*C);
    CHECK(k.e[0].size==16*C && o2n_gb_kept_check(&k,B+C,1)==C);
    uint64_t missing;
    CHECK(o2n_gb_keep_made_over(&k,B+C,1,&missing)==C && !missing);
    CHECK(o2n_gb_kept_reused(&k,B+C,1));
    k.e[1].hash++;
    CHECK(o2n_gb_reclaim_kept(&k,&g,k.e+1,&reclaim)==O2N_RECLAIM_NOT_ZERO);
    CHECK(o2n_gb_reclaim_kept(&k,&g,k.e,&reclaim)==O2N_RECLAIM_DONE);
    o2n_gb_keep_remove(&k,0);
    CHECK(k.n==1 && k.bytes==2*C && o2n_gb_is_lost(&k,B+C));
    CHECK(!o2n_gb_keep_made_over(&k,B+C,1,&missing) && missing==C);
    o2n_gb_keep_forget(&k,B,C*2);
    CHECK(!o2n_gb_kept_reused(&k,B+C,1) && !o2n_gb_is_lost(&k,B+C));
    uint64_t words[4]={1,2,3,4};
    uint64_t h=o2n_gb_hash((uint64_t)(uintptr_t)words,sizeof words);
    words[2]++;
    CHECK(o2n_gb_hash((uint64_t)(uintptr_t)words,sizeof words)!=h);
    if (failures) return 1;
    puts("GIVEBACK_PASS");
}
