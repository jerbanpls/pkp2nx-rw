// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/commit.h>

#define LOAD(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define PUT(p,v) __atomic_store_n((p),(v),__ATOMIC_RELEASE)
#define ADD(p,v) __atomic_fetch_add((p),(v),__ATOMIC_RELAXED)
#define SUB(p,v) __atomic_fetch_sub((p),(v),__ATOMIC_RELAXED)

/* Volatile stores, as the compiler would make a call of memset out of others. */
static void wipe(void *p,size_t n)
{
    volatile unsigned char *byte=p;
    while (n--) *byte++=0;
}

static uint64_t chunk_size(const O2nCommit *c)
{
    return UINT64_C(1)<<c->shift;
}

size_t o2n_commit_bitmap_words(uint64_t cap,uint32_t shift)
{
    if (shift>=64) return 0;
    uint64_t chunks=cap>>shift;
    return chunks/64+(chunks%64!=0);
}

/* Between the kernel's page and its largest block, in whole chunks. */
static bool possible(const O2nCommitPlan *p)
{
    if (p->shift<O2N_COMMIT_MIN_SHIFT || p->shift>O2N_COMMIT_MAX_SHIFT) return false;
    uint64_t inside_chunk=(UINT64_C(1)<<p->shift)-1;
    return p->bitmap && p->map && p->unmap && p->cap && p->cap<=UINT64_MAX-p->base &&
           !((p->base|p->cap)&inside_chunk);
}
bool o2n_commit_init(O2nCommit *c,const O2nCommitPlan *plan)
{
    if (!possible(plan)) return false;
    PUT(&c->enabled,0); /* first: the exception entry may look at any time */
    wipe(c,sizeof *c);
    c->base=plan->base;c->cap=plan->cap;c->shift=plan->shift;
    c->bitmap=plan->bitmap;
    c->map=plan->map;c->unmap=plan->unmap;
    return true;
}

static uint64_t bit(uint64_t i){return UINT64_C(1)<<(i%64);}
static bool test(const uint64_t *words,uint64_t i)
{
    return words && (LOAD(words+i/64)&bit(i));
}
static bool set(uint64_t *words,uint64_t i)
{
    return !(__atomic_fetch_or(words+i/64,bit(i),__ATOMIC_ACQ_REL)&bit(i));
}
static bool clear(uint64_t *words,uint64_t i)
{
    return words && (__atomic_fetch_and(words+i/64,~bit(i),__ATOMIC_ACQ_REL)&bit(i));
}
/* The heap is large (up to 155,648 chunks), so sweeps go by 64-chunk words.
   No builtin popcount: it may use SIMD, and this file runs on game threads. */
static uint64_t part(uint64_t from,uint64_t end)
{
    uint64_t low=from%64,left=end-from;
    uint64_t mask=~UINT64_C(0)<<low;
    return left<64-low ? mask&((UINT64_C(1)<<(low+left))-1) : mask;
}
static uint64_t next_word(uint64_t i){return (i|63)+1;}
static uint64_t ones(uint64_t v)
{
    v-=(v>>1)&UINT64_C(0x5555555555555555);
    v=(v&UINT64_C(0x3333333333333333))+((v>>2)&UINT64_C(0x3333333333333333));
    v=(v+(v>>4))&UINT64_C(0x0f0f0f0f0f0f0f0f);
    return (v*UINT64_C(0x0101010101010101))>>56;
}
/* Compressed-memory record of a chunk: 0 while its memory is in place. */
static uint32_t record(const O2nCommit *c,uint64_t i)
{
    uint32_t *z=LOAD(&c->zrec);
    return z?LOAD(z+i):0;
}
static uint64_t index_of(const O2nCommit *c,uint64_t a){return (a-c->base)>>c->shift;}
bool o2n_commit_inside(const O2nCommit *c,uint64_t addr)
{
    return addr>=c->base && addr-c->base<LOAD(&c->limit);
}
bool o2n_commit_mapped(const O2nCommit *c,uint64_t addr)
{
    return o2n_commit_inside(c,addr) && test(c->bitmap,index_of(c,addr));
}
void o2n_commit_set_holes(O2nCommit *c,uint64_t *holes){PUT(&c->holes,holes);}
bool o2n_commit_whole(const O2nCommit *c,uint64_t addr)
{
    return !o2n_commit_inside(c,addr) || !test(LOAD(&c->holes),index_of(c,addr));
}
/* Two threads may map one chunk, which is harmless; only the first counts it. */
bool o2n_commit_mark(O2nCommit *c,uint64_t idx)
{
    if (!set(c->bitmap,idx)) return false;
    ADD(&c->chunks,1);
    return true;
}

/* Intersect a caller range with the heap without wrapping its endpoint. */
typedef struct {uint64_t first,end;} ChunkRange;
static ChunkRange shared(const O2nCommit *c,uint64_t a,uint64_t n)
{
    uint64_t limit=LOAD(&c->limit);
    if (!n) return (ChunkRange){0,0};
    if (a<c->base) {
        uint64_t skip=c->base-a;
        if (n<=skip) return (ChunkRange){0,0};
        a=c->base;n-=skip;
    }
    uint64_t offset=a-c->base;
    if (offset>=limit) return (ChunkRange){0,0};
    if (n>limit-offset) n=limit-offset;
    return (ChunkRange){offset>>c->shift,1+((offset+n-1)>>c->shift)};
}

void o2n_commit_note_fail(O2nCommit *c,O2nCommitTry failed)
{
    uint32_t expect=0;
    if (__atomic_compare_exchange_n(&c->fail_rc,&expect,failed.rc,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        PUT(&c->fail_addr,failed.chunk);
    ADD(&c->fail_count,1);
}

/* Refill a chunk that lost some of its pages. It counts as being filled before
   its hole bit goes, so a thread that sees neither maps the chunk itself. A
   reclaim running meanwhile sets the bit again after its unmap. The exception
   entry does the same (.Lhole in commit_asm.s). */
uint32_t o2n_commit_refill(O2nCommit *c,uint64_t i,O2nCommitMapFn map)
{
    uint64_t *const holes=LOAD(&c->holes);
    __atomic_fetch_add(&c->filling,1,__ATOMIC_SEQ_CST);
    clear(holes,i);
    uint32_t rc=map(c->base+(i<<c->shift),chunk_size(c));
    if(rc)set(holes,i);
    __atomic_fetch_sub(&c->filling,1,__ATOMIC_RELEASE);
    return rc;
}

O2nCommitTry o2n_commit_try_range(O2nCommit *c,uint64_t addr,uint64_t size)
{
    ChunkRange r=shared(c,addr,size);
    uint64_t *holes=LOAD(&c->holes);
    bool plain=!LOAD(&c->zrec);
    for (uint64_t i=r.first;i<r.end;) {
        if (plain) {
            /* Usual case: everything here is mapped and complete. */
            uint64_t want=part(i,r.end);
            if ((LOAD(c->bitmap+i/64)&want)==want &&
                !(holes && (LOAD(holes+i/64)&want)) && !LOAD(&c->filling)) {
                i=next_word(i);
                continue;
            }
        }
        uint64_t a=c->base+(i<<c->shift);
        uint32_t rc=0;
        if (!test(c->bitmap,i)) {
            rc=c->map(a,chunk_size(c));
            if (!rc && o2n_commit_mark(c,i)) ADD(&c->pre,1);
        } else if (record(c,i)) {
            rc=c->zin(a);
        } else if (test(holes,i)) {
            rc=o2n_commit_refill(c,i,c->map);
        } else if (LOAD(&c->filling)) {
            rc=c->map(a,chunk_size(c));
        }
        if (rc) return (O2nCommitTry){a,rc};
        ++i;
    }
    return (O2nCommitTry){0,0};
}

uint32_t o2n_commit_range(O2nCommit *c,uint64_t addr,uint64_t size)
{
    O2nCommitTry t=o2n_commit_try_range(c,addr,size);
    if(t.rc)o2n_commit_note_fail(c,t);
    return t.rc;
}
uint64_t o2n_commit_unmapped(const O2nCommit *c,uint64_t addr,uint64_t size)
{
    ChunkRange r=shared(c,addr,size);
    uint64_t count=0,*holes=LOAD(&c->holes);
    bool plain=!LOAD(&c->zrec);
    for(uint64_t i=r.first;i<r.end;i=next_word(i)) {
        uint64_t want=part(i,r.end);
        uint64_t missing=~LOAD(c->bitmap+i/64);
        if(holes)missing|=LOAD(holes+i/64);
        missing&=want;
        count+=ones(missing);
        if(plain)continue;
        for(uint64_t rest=want&~missing;rest;rest&=rest-1) {
            /* On probation needs no memory: a touch shows it again. */
            uint32_t z=record(c,(i&~UINT64_C(63))+(uint64_t)__builtin_ctzll(rest));
            count+=z&&z!=O2N_ZREC_PROBE;
        }
    }
    return count<<c->shift;
}
uint64_t o2n_commit_mapped_bytes(const O2nCommit *c,uint64_t addr,uint64_t size)
{
    ChunkRange r=shared(c,addr,size);uint64_t count=0;
    for(uint64_t i=r.first;i<r.end;i=next_word(i))
        count+=ones(LOAD(c->bitmap+i/64)&part(i,r.end));
    return count<<c->shift;
}
uint64_t o2n_commit_bytes(const O2nCommit *c){return LOAD(&c->chunks)<<c->shift;}

static void forget_record(O2nCommit *c,uint64_t i)
{
    if(record(c,i))c->zdrop(i);
}
/* Its contents are of no more use to anybody. */
uint32_t o2n_commit_drop(O2nCommit *c,uint64_t addr)
{
    if(!o2n_commit_inside(c,addr))return 0;
    uint64_t i=index_of(c,addr),a=c->base+(i<<c->shift);
    forget_record(c,i);
    if(!clear(c->bitmap,i))return 0;
    /* Compression marks a chunk busy, then checks its bit. With the bit gone
       first, whoever got in before is seen here and waited for. */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    forget_record(c,i);
    /* Who maps it from now on maps all of it. */
    const bool hole=clear(LOAD(&c->holes),i);
    uint32_t rc=c->unmap(a,chunk_size(c));
    if(rc) {
        if(hole)set(LOAD(&c->holes),i);
        set(c->bitmap,i);
        return rc;
    }
    SUB(&c->chunks,1);
    ADD(&c->dropped,1);
    /* Marked again meanwhile: that thread's map may have found the old memory
       still in place, so the chunk is mapped once more. */
    if(test(c->bitmap,i))c->map(a,chunk_size(c));
    return 0;
}
int32_t o2n_commit_zero_pages(const O2nCommit *c,uint64_t addr,uint32_t page,O2nAllZeroFn all_zero)
{
    if(page<8||(page&(page-1))||page>chunk_size(c)||!o2n_commit_mapped(c,addr))return -1;
    uint64_t a=c->base+(index_of(c,addr)<<c->shift);
    int32_t count=0;
    for(uint64_t i=0;i<chunk_size(c);i+=page) {
        int zero=all_zero((const void *)(uintptr_t)(a+i),page);
        if(zero<0)return -1;
        count+=zero!=0;
    }
    return count;
}
int32_t o2n_commit_zero_runs(const O2nCommit *c,uint64_t addr,const O2nZeroSearch *search)
{
    if(!o2n_commit_mapped(c,addr))return -1;
    uint64_t a=c->base+(index_of(c,addr)<<c->shift);
    uint64_t n=chunk_size(c)/O2N_COMMIT_PAGE,start=0,length=0;
    int32_t count=0;
    for(uint64_t i=0;i<=n;++i) {
        if(i<n&&search->all_zero((const void *)(uintptr_t)(a+i*O2N_COMMIT_PAGE),O2N_COMMIT_PAGE)==1) {
            if(!length)start=i;
            ++length;++count;
        } else if(length) {
            if(length>=search->min_pages)
                search->found(search->ctx,a+start*O2N_COMMIT_PAGE,length*O2N_COMMIT_PAGE);
            length=0;
        }
    }
    return count;
}
uint64_t o2n_commit_zero_fill(const O2nCommit *c,uint64_t addr,uint64_t size,
                              O2nCommitFillFn fill)
{
    if(!size)return 0;
    uint64_t limit=LOAD(&c->limit),chunk=chunk_size(c),mask=chunk-1;
    if(addr<c->base || addr-c->base>=limit || size>limit-(addr-c->base)) {
        fill(addr,size);return 0;
    }
    uint64_t start=addr-c->base,end=start+size;
    uint64_t first=(start>>c->shift)+!!(start&mask),last=end>>c->shift;
    if(first>=last){fill(addr,size);return 0;}
    uint64_t pending=start,skipped=0;
    for(uint64_t i=first;i<last;++i) {
        uint64_t want=part(i,last);
        uint64_t gone=~LOAD(c->bitmap+i/64)&want;
        if(!gone) {i=next_word(i)-1;continue;}
        i=(i&~UINT64_C(63))+(uint64_t)__builtin_ctzll(gone);
        uint64_t a=i<<c->shift;
        if(a>pending)fill(c->base+pending,a-pending);
        pending=a+chunk;++skipped;
    }
    if(end>pending)fill(c->base+pending,end-pending);
    return skipped;
}
O2nCommitWalk o2n_commit_walk(const O2nCommit *c,uint64_t *cursor)
{
    uint64_t n=LOAD(&c->limit)>>c->shift;
    return (O2nCommitWalk){.heap=c,.cursor=cursor,.chunks=n,.at=*cursor<n?*cursor:0,.left=n};
}
bool o2n_commit_walk_next(O2nCommitWalk *w,uint64_t *addr)
{
    const O2nCommit *c=w->heap;
    while(w->left) {
        /* No further than the heap's end; behind that it goes on at chunk 0. */
        uint64_t end=w->left<w->chunks-w->at?w->at+w->left:w->chunks;
        uint64_t live=LOAD(c->bitmap+w->at/64)&part(w->at,end);
        uint64_t to=next_word(w->at);
        if(live)to-=63-(uint64_t)__builtin_ctzll(live); /* behind the first one */
        else if(to>end)to=end;
        w->left-=to-w->at;
        w->at=to<w->chunks?to:0;
        if(!live)continue;
        *w->cursor=w->at;
        *addr=c->base+((to-1)<<c->shift);
        return true;
    }
    return false;
}
/* A whole chunk leaves the map; false: the kernel kept it, and it is back there. */
static bool take_chunk(O2nCommit *c,uint64_t addr,uint64_t size,const O2nReclaimOps *ops)
{
    const uint64_t at=index_of(c,addr);
    clear(c->bitmap,at);
    const bool hole=clear(LOAD(&c->holes),at); /* as in o2n_commit_drop */
    if(ops->unmap(addr,size)) {
        if(hole)set(LOAD(&c->holes),at);
        set(c->bitmap,at);
        return false;
    }
    SUB(&c->chunks,1);
    /* Claimed again in the meantime (as in o2n_commit_drop): it has to be mapped. */
    if(test(c->bitmap,at))c->map(addr,size);
    return true;
}
/* Part of a chunk: the chunk stays and is marked as having a hole. */
static bool take_pages(uint64_t *holes,uint64_t at,uint64_t addr,uint64_t size,
                       const O2nReclaimOps *ops)
{
    set(holes,at);
    const bool gone=!ops->unmap(addr,size);
    /* Once more: a refill may have cleared the mark while the pages were going. */
    if(gone)set(holes,at);
    return gone;
}
O2nReclaimResult o2n_commit_reclaim(O2nCommit *c,uint64_t addr,uint64_t size,const O2nReclaimOps *ops)
{
    const bool pages=size && !((addr|size)&(O2N_COMMIT_PAGE-1));
    if(!pages || !o2n_commit_mapped(c,addr))return O2N_RECLAIM_BUSY;

    /* Only what lies in one chunk and under the limit; less than a chunk needs the hole map. */
    const uint64_t chunk=chunk_size(c),at=index_of(c,addr),from=addr-c->base;
    uint64_t *const holes=LOAD(&c->holes);
    const bool whole=size==chunk;
    const bool inside=size<=chunk-(from&(chunk-1)) && size<=LOAD(&c->limit)-from;
    if(!inside || (!whole && !holes) || record(c,at))return O2N_RECLAIM_BUSY;

    /* No writes while the pages are looked at. */
    if(!ops->plain(addr,size) || ops->protect(addr,size,false))return O2N_RECLAIM_BUSY;
    const bool zero=ops->all_zero((const void *)(uintptr_t)addr,size)==1;
    if(zero && (whole?take_chunk(c,addr,size,ops):take_pages(holes,at,addr,size,ops))) {
        ADD(&c->reclaimed,size/O2N_COMMIT_PAGE);
        return O2N_RECLAIM_DONE;
    }
    /* It stays, and the game must be able to write there again. */
    ops->protect(addr,size,true);
    return zero?O2N_RECLAIM_FAILED:O2N_RECLAIM_NOT_ZERO;
}
/* For when nobody else uses the memory: all chunks go, also after a failure, then all
   that was noted about them. */
uint32_t o2n_commit_release(O2nCommit *c)
{
    const uint64_t chunks=c->cap>>c->shift;
    uint32_t failed=0;
    for(uint64_t word=0;word<chunks;word=next_word(word)) {
        uint64_t live=LOAD(c->bitmap+word/64)&part(word,chunks);
        for(;live;live&=live-1) {
            const uint64_t i=word+(uint64_t)__builtin_ctzll(live);
            forget_record(c,i);
            const uint32_t rc=c->unmap(c->base+(i<<c->shift),chunk_size(c));
            if(!failed)failed=rc;
        }
    }
    for(uint64_t word=0;word<chunks;word=next_word(word)) {
        PUT(c->bitmap+word/64,0);
        if(c->holes)PUT(c->holes+word/64,0);
    }
    /* What the chunks did, how maps failed, who waited, and who touched them first.
       oom_gen goes on: a thread may be asleep on its value. */
    c->chunks=c->pre=c->faults=c->reclaimed=0;
    c->repeats=c->repeat_far=c->repeat_run=c->gave_up=0;
    c->fail_rc=c->fail_count=c->fail_addr=0;
    c->oom_want=c->oom_waits=0;
    c->pc_other=c->retired_other=c->other_seen=0;
    wipe(c->pcs,sizeof c->pcs);
    wipe(c->retired,sizeof c->retired);
    return failed;
}

static bool same_place(const O2nCommitPc *a,const O2nCommitPc *b)
{
    return a->pc==b->pc && a->lr==b->lr;
}
/* Adds a place, with what the list has of it already; the smallest falls off. */
static void list_pc(O2nCommitPcList *l,O2nCommitPc p)
{
    if(!l->room||!p.count)return;
    O2nCommitPc *const at=l->at;
    for(uint32_t i=0;i<l->n;++i)if(same_place(at+i,&p)){
        p.count+=at[i].count;
        for(uint32_t j=i+1;j<l->n;++j)at[j-1]=at[j];
        --l->n;break;
    }
    uint32_t pos=0;
    while(pos<l->n&&at[pos].count>=p.count)++pos;
    if(pos==l->room)return;
    if(l->n<l->room)++l->n;
    for(uint32_t j=l->n-1;j>pos;--j)at[j]=at[j-1];
    at[pos]=p;
}
void o2n_commit_top_pcs(const O2nCommit *c,O2nCommitPcList *top)
{
    /* Aggregate before truncating so a recurring pair in both tables keeps
       its full count even when neither component would make the top n. */
    O2nCommitPc room[2*O2N_COMMIT_TOP_PCS];
    O2nCommitPcList all={.at=room,.room=2*O2N_COMMIT_TOP_PCS};
    for(unsigned i=0;i<O2N_COMMIT_TOP_PCS;++i){
        if(c->pcs[i].pc)list_pc(&all,c->pcs[i]);
        if(c->retired[i].pc)list_pc(&all,c->retired[i]);
    }
    top->n=all.n<top->room?all.n:top->room;
    for(unsigned i=0;i<top->n;++i)top->at[i]=room[i];
    top->other=c->pc_other+c->retired_other;
}
/* Notes a place in the table of quiet ones, which keeps the largest counts: a new
   one takes the smallest one's entry, if it has more itself. Whichever does not
   stay counts as other. */
static void retire(O2nCommit *c,O2nCommitPc p)
{
    O2nCommitPc *const end=c->retired+O2N_COMMIT_TOP_PCS,*smallest=c->retired,*r=c->retired;
    while(r!=end && !same_place(r,&p)) {
        if(r->count<smallest->count)smallest=r;
        ++r;
    }
    if(r!=end) {
        r->count+=p.count;
    } else if(p.count>smallest->count) {
        c->retired_other+=smallest->count;
        *smallest=(O2nCommitPc){.pc=p.pc,.lr=p.lr,.count=p.count};
    } else {
        c->retired_other+=p.count;
    }
}
void o2n_commit_window_pcs(O2nCommit *c,O2nCommitPcList *top)
{
    top->n=0;
    for(unsigned i=0;i<O2N_COMMIT_TOP_PCS;++i) {
        O2nCommitPc *p=c->pcs+i;
        O2nCommitPc now={.pc=LOAD(&p->pc),.count=LOAD(&p->count),.lr=p->lr};
        if(!now.count)continue;
        if(now.count>p->seen) {
            uint64_t total=now.count;
            now.count-=p->seen;
            if(now.pc)list_pc(top,now);
            p->seen=total;
            continue;
        }
        /* Quiet since the last window. The pc goes first, so the exception
           entry never sees a half cleared slot as its own. */
        if(now.pc)retire(c,now);
        PUT(&p->pc,0);
        p->lr=p->seen=0;
        PUT(&p->count,0);
    }
    uint64_t all=LOAD(&c->pc_other);
    top->other=all>c->other_seen?all-c->other_seen:0;
    c->other_seen=all;
}
