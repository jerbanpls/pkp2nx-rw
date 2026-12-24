// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/commit.h>

O2nCommit g_o2n_commit;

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

bool o2n_commit_init(O2nCommit *c,uint64_t base,uint64_t cap,uint32_t shift,
                     uint64_t *bitmap,O2nCommitMapFn map)
{
    if (shift<O2N_COMMIT_MIN_SHIFT || shift>O2N_COMMIT_MAX_SHIFT ||
        !cap || !bitmap || !map || cap>UINT64_MAX-base) return false;
    uint64_t alignment=(UINT64_C(1)<<shift)-1;
    if ((base|cap)&alignment) return false;
    PUT(&c->enabled,0);
    wipe(c,sizeof *c);
    c->base=base;c->cap=cap;c->shift=shift;c->bitmap=bitmap;c->map=map;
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
bool o2n_commit_has_holes(const O2nCommit *c,uint64_t addr)
{
    return o2n_commit_inside(c,addr) && test(LOAD(&c->holes),index_of(c,addr));
}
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

void o2n_commit_note_fail(O2nCommit *c,uint64_t chunk,uint32_t rc)
{
    uint32_t expect=0;
    if (__atomic_compare_exchange_n(&c->fail_rc,&expect,rc,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        PUT(&c->fail_addr,chunk);
    ADD(&c->fail_count,1);
}

/* Refill a chunk that lost some of its pages. It counts as being filled before
   its hole bit goes, so a thread that sees neither maps the chunk itself. A
   reclaim running meanwhile sets the bit again after its unmap. */
static uint32_t refill(O2nCommit *c,uint64_t *holes,uint64_t i)
{
    __atomic_fetch_add(&c->filling,1,__ATOMIC_SEQ_CST);
    clear(holes,i);
    uint32_t rc=c->map(c->base+(i<<c->shift),chunk_size(c));
    if(rc)set(holes,i);
    __atomic_fetch_sub(&c->filling,1,__ATOMIC_RELEASE);
    return rc;
}

uint32_t o2n_commit_try_range(O2nCommit *c,uint64_t addr,uint64_t size,uint64_t *failed)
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
            rc=refill(c,holes,i);
        } else if (LOAD(&c->filling)) {
            rc=c->map(a,chunk_size(c));
        }
        if (rc) {
            if(failed)*failed=a;
            return rc;
        }
        ++i;
    }
    return 0;
}

uint32_t o2n_commit_range(O2nCommit *c,uint64_t addr,uint64_t size)
{
    uint64_t failed;
    uint32_t rc=o2n_commit_try_range(c,addr,size,&failed);
    if(rc)o2n_commit_note_fail(c,failed,rc);
    return rc;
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

uint32_t o2n_commit_drop(O2nCommit *c,uint64_t addr,O2nCommitMapFn unmap)
{
    if(!o2n_commit_inside(c,addr))return 0;
    uint64_t i=index_of(c,addr),a=c->base+(i<<c->shift);
    if(record(c,i))c->zdrop(i);
    if(!clear(c->bitmap,i))return 0;
    /* Compression marks a chunk busy, then checks its bit. With the bit gone
       first, whoever got in before is seen here and waited for. */
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if(record(c,i))c->zdrop(i);
    uint32_t rc=unmap(a,chunk_size(c));
    if(rc) {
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
int32_t o2n_commit_zero_runs(const O2nCommit *c,uint64_t addr,uint32_t min_pages,
                             O2nAllZeroFn all_zero,O2nCommitRunFn cb,void *ctx)
{
    if(!o2n_commit_mapped(c,addr))return -1;
    uint64_t a=c->base+(index_of(c,addr)<<c->shift);
    uint64_t n=chunk_size(c)/O2N_COMMIT_PAGE,start=0,length=0;
    int32_t count=0;
    for(uint64_t i=0;i<=n;++i) {
        if(i<n&&all_zero((const void *)(uintptr_t)(a+i*O2N_COMMIT_PAGE),O2N_COMMIT_PAGE)==1) {
            if(!length)start=i;
            ++length;++count;
        } else if(length) {
            if(length>=min_pages)cb(ctx,a+start*O2N_COMMIT_PAGE,length*O2N_COMMIT_PAGE);
            length=0;
        }
    }
    return count;
}
uint64_t o2n_commit_zero_fill(const O2nCommit *c,uint64_t addr,uint64_t size,
                              O2nCommitFillFn fill,void *ctx)
{
    if(!size)return 0;
    uint64_t limit=LOAD(&c->limit),chunk=chunk_size(c),mask=chunk-1;
    if(addr<c->base || addr-c->base>=limit || size>limit-(addr-c->base)) {
        fill(ctx,addr,size);return 0;
    }
    uint64_t start=addr-c->base,end=start+size;
    uint64_t first=(start>>c->shift)+!!(start&mask),last=end>>c->shift;
    if(first>=last){fill(ctx,addr,size);return 0;}
    uint64_t pending=start,skipped=0;
    for(uint64_t i=first;i<last;++i) {
        uint64_t want=part(i,last);
        uint64_t gone=~LOAD(c->bitmap+i/64)&want;
        if(!gone) {i=next_word(i)-1;continue;}
        i=(i&~UINT64_C(63))+(uint64_t)__builtin_ctzll(gone);
        uint64_t a=i<<c->shift;
        if(a>pending)fill(ctx,c->base+pending,a-pending);
        pending=a+chunk;++skipped;
    }
    if(end>pending)fill(ctx,c->base+pending,end-pending);
    return skipped;
}
uint64_t o2n_commit_scan(const O2nCommit *c,uint64_t *cursor,O2nCommitChunkFn fn,void *ctx)
{
    uint64_t n=LOAD(&c->limit)>>c->shift,count=0;
    if(!n)return 0;
    uint64_t start=*cursor<n?*cursor:0;
    /* From the cursor to the end, then from the front up to the cursor. */
    for(unsigned lap=0;lap<2;++lap) {
        uint64_t i=lap?0:start,end=lap?start:n;
        while(i<end) {
            uint64_t live=LOAD(c->bitmap+i/64)&part(i,end);
            if(!live) {i=next_word(i);continue;}
            i=(i&~UINT64_C(63))+(uint64_t)__builtin_ctzll(live);
            uint64_t a=c->base+(i<<c->shift);
            ++i;
            ++count;
            *cursor=i<n?i:0;
            if(!fn(ctx,a))return count;
        }
    }
    return count;
}
/* A whole chunk: it leaves the map, and comes back if that does not work. */
static O2nReclaimResult drop_chunk(O2nCommit *c,uint64_t addr,uint64_t size,const O2nReclaimOps *ops)
{
    const uint64_t at=index_of(c,addr);
    clear(c->bitmap,at);
    const bool stuck=ops->unmap(addr,size)!=0;
    if(stuck) {
        set(c->bitmap,at);
        ops->protect(addr,size,true);
        return O2N_RECLAIM_FAILED;
    }
    SUB(&c->chunks,1);
    /* Claimed again in the meantime (as in o2n_commit_drop): it has to be mapped. */
    if(test(c->bitmap,at))c->map(addr,size);
    return O2N_RECLAIM_DONE;
}
/* Part of a chunk: the chunk stays and is marked as having a hole. */
static O2nReclaimResult punch_hole(uint64_t *holes,uint64_t at,uint64_t addr,uint64_t size,
                                   const O2nReclaimOps *ops)
{
    set(holes,at);
    if(ops->unmap(addr,size)!=0) {
        ops->protect(addr,size,true);
        return O2N_RECLAIM_FAILED;
    }
    /* Once more: a refill may have cleared the mark while the pages were going. */
    set(holes,at);
    return O2N_RECLAIM_DONE;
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
    if(ops->all_zero((const void *)(uintptr_t)addr,size)!=1) {
        ops->protect(addr,size,true);
        return O2N_RECLAIM_NOT_ZERO;
    }

    const O2nReclaimResult result=whole?drop_chunk(c,addr,size,ops)
                                       :punch_hole(holes,at,addr,size,ops);
    if(result==O2N_RECLAIM_DONE)ADD(&c->reclaimed,size/O2N_COMMIT_PAGE);
    return result;
}
/* For when nobody else uses the memory: all chunks go, also after a failure, then all
   that was noted about them. */
uint32_t o2n_commit_release(O2nCommit *c,O2nCommitMapFn unmap)
{
    const uint64_t chunks=c->cap>>c->shift;
    uint32_t failed=0;
    for(uint64_t word=0;word<chunks;word=next_word(word)) {
        uint64_t live=LOAD(c->bitmap+word/64)&part(word,chunks);
        for(;live;live&=live-1) {
            const uint64_t i=word+(uint64_t)__builtin_ctzll(live);
            if(record(c,i))c->zdrop(i);
            const uint32_t rc=unmap(c->base+(i<<c->shift),chunk_size(c));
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
static void insert_pc(O2nCommitPc *out,uint32_t *used,uint32_t capacity,O2nCommitPc p)
{
    if(!capacity||!p.count)return;
    for(uint32_t i=0;i<*used;++i)if(same_place(out+i,&p)){
        p.count+=out[i].count;
        for(uint32_t j=i+1;j<*used;++j)out[j-1]=out[j];
        --*used;break;
    }
    uint32_t pos=0;
    while(pos<*used&&out[pos].count>=p.count)++pos;
    if(pos==capacity)return;
    if(*used<capacity)++*used;
    for(uint32_t j=*used-1;j>pos;--j)out[j]=out[j-1];
    out[pos]=p;
}
uint32_t o2n_commit_top_pcs(const O2nCommit *c,O2nCommitPc *out,uint32_t n,uint64_t *other)
{
    /* Aggregate before truncating so a recurring pair in both tables keeps
       its full count even when neither component would make the top n. */
    O2nCommitPc combined[2*O2N_COMMIT_TOP_PCS];uint32_t used=0;
    for(unsigned i=0;i<O2N_COMMIT_TOP_PCS;++i){
        if(c->pcs[i].pc)insert_pc(combined,&used,2*O2N_COMMIT_TOP_PCS,c->pcs[i]);
        if(c->retired[i].pc)insert_pc(combined,&used,2*O2N_COMMIT_TOP_PCS,c->retired[i]);
    }
    if(n>used)n=used;
    for(unsigned i=0;i<n;++i)out[i]=combined[i];
    if(other)*other=c->pc_other+c->retired_other;
    return n;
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
uint32_t o2n_commit_window_pcs(O2nCommit *c,O2nCommitPc *out,uint32_t n,uint64_t *other)
{
    uint32_t used=0;
    for(unsigned i=0;i<O2N_COMMIT_TOP_PCS;++i) {
        O2nCommitPc *p=c->pcs+i;
        O2nCommitPc now={LOAD(&p->pc),LOAD(&p->count),p->lr,0};
        if(!now.count)continue;
        if(now.count>p->seen) {
            uint64_t total=now.count;
            now.count-=p->seen;
            if(now.pc)insert_pc(out,&used,n,now);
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
    if(other)*other=all>c->other_seen?all-c->other_seen:0;
    c->other_seen=all;
    return used;
}
