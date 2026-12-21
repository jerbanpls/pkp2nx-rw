// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/commit.h>

O2nCommit g_o2n_commit;

#define LOAD(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define PUT(p,v) __atomic_store_n((p),(v),__ATOMIC_RELEASE)
#define ADD(p,v) __atomic_fetch_add((p),(v),__ATOMIC_RELAXED)
#define SUB(p,v) __atomic_fetch_sub((p),(v),__ATOMIC_RELAXED)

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
    /* Volatile stores keep the freestanding initialization out of libc. */
    volatile unsigned char *dst=(volatile unsigned char *)c;
    for (size_t i=0;i<sizeof *c;++i) dst[i]=0;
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

uint32_t o2n_commit_try_range(O2nCommit *c,uint64_t addr,uint64_t size,uint64_t *failed)
{
    ChunkRange r=shared(c,addr,size);
    uint64_t *holes=LOAD(&c->holes);
    uint32_t *zrec=LOAD(&c->zrec);
    for (uint64_t i=r.first;i<r.end;++i) {
        uint64_t a=c->base+(i<<c->shift);
        uint32_t rc=0;
        if (zrec && LOAD(zrec+i) && c->zin) {
            rc=c->zin(a);
        } else {
            bool mapped=test(c->bitmap,i);
            bool hole=test(holes,i);
            if (mapped && !hole && !LOAD(&c->filling)) continue;
            /* Publish the in-progress fill before clearing its hole bit.
               Another mapper must therefore fill the range as well. */
            if (hole) ADD(&c->filling,1);
            bool claimed=hole && clear(holes,i);
            rc=c->map(a,chunk_size(c));
            if (rc && claimed) set(holes,i);
            if (!rc && o2n_commit_mark(c,i)) ADD(&c->pre,1);
            if (hole) SUB(&c->filling,1);
        }
        if (rc) {
            if(failed)*failed=a;
            return rc;
        }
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
    uint64_t count=0,*holes=LOAD(&c->holes);uint32_t *zrec=LOAD(&c->zrec);
    for(uint64_t i=r.first;i<r.end;++i)
        count+=!test(c->bitmap,i)||test(holes,i)||(zrec&&LOAD(zrec+i));
    return count<<c->shift;
}
uint64_t o2n_commit_mapped_bytes(const O2nCommit *c,uint64_t addr,uint64_t size)
{
    ChunkRange r=shared(c,addr,size);uint64_t count=0;
    for(uint64_t i=r.first;i<r.end;++i)count+=test(c->bitmap,i);
    return count<<c->shift;
}
uint64_t o2n_commit_bytes(const O2nCommit *c){return LOAD(&c->chunks)<<c->shift;}

uint32_t o2n_commit_drop(O2nCommit *c,uint64_t addr,O2nCommitMapFn unmap)
{
    if(!o2n_commit_inside(c,addr))return 0;
    uint64_t i=index_of(c,addr),a=c->base+(i<<c->shift);
    if(c->zdrop)c->zdrop(i);
    if(!clear(c->bitmap,i))return 0;
    SUB(&c->chunks,1);
    if(c->zdrop)c->zdrop(i);
    uint32_t rc=unmap(a,chunk_size(c));
    if(rc)o2n_commit_mark(c,i);
    else {
        ADD(&c->dropped,1);
        if(test(c->bitmap,i))rc=c->map(a,chunk_size(c));
    }
    return rc;
}
int32_t o2n_commit_zero_pages(const O2nCommit *c,uint64_t addr,uint32_t page,O2nAllZeroFn all_zero)
{
    if(!o2n_commit_mapped(c,addr)||!page||chunk_size(c)%page)return -1;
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
        if(test(c->bitmap,i))continue;
        uint64_t a=i<<c->shift;
        if(a>pending)fill(ctx,c->base+pending,a-pending);
        pending=a+chunk;++skipped;
    }
    if(end>pending)fill(ctx,c->base+pending,end-pending);
    return skipped;
}
uint64_t o2n_commit_scan(const O2nCommit *c,uint64_t *cursor,O2nCommitChunkFn fn,void *ctx)
{
    uint64_t n=LOAD(&c->limit)>>c->shift;
    if(!n){*cursor=0;return 0;}
    uint64_t i=*cursor%n,count=0;
    for(uint64_t left=n;left;--left) {
        uint64_t idx=i;
        if(++i==n)i=0;
        if(!test(c->bitmap,idx))continue;
        ++count;
        if(!fn(ctx,c->base+(idx<<c->shift)))break;
    }
    *cursor=i;
    return count;
}
O2nReclaimResult o2n_commit_reclaim(O2nCommit *c,uint64_t addr,uint64_t size,const O2nReclaimOps *ops)
{
    if(!size || (addr|size)&(O2N_COMMIT_PAGE-1) || !o2n_commit_mapped(c,addr))
        return O2N_RECLAIM_BUSY;
    uint64_t chunk=chunk_size(c),i=index_of(c,addr),offset=(addr-c->base)&(chunk-1);
    uint64_t *holes=LOAD(&c->holes);
    if(size>chunk-offset||size>LOAD(&c->limit)-(addr-c->base)||
       (size!=chunk&&!holes)||(c->zrec&&LOAD(c->zrec+i))||
       !ops->plain(addr,size)||ops->protect(addr,size,false))return O2N_RECLAIM_BUSY;
    if(ops->all_zero((const void *)(uintptr_t)addr,size)!=1){
        ops->protect(addr,size,true);return O2N_RECLAIM_NOT_ZERO;
    }
    bool whole=size==chunk,changed;
    if(whole){
        changed=clear(c->bitmap,i);if(changed)SUB(&c->chunks,1);
    }else changed=set(holes,i);
    if(ops->unmap(addr,size)){
        if(whole)o2n_commit_mark(c,i);
        else if(changed)clear(holes,i);
        ops->protect(addr,size,true);return O2N_RECLAIM_FAILED;
    }
    if(whole)clear(holes,i);
    ADD(&c->reclaimed,size/O2N_COMMIT_PAGE);
    return O2N_RECLAIM_DONE;
}
uint32_t o2n_commit_release(O2nCommit *c,O2nCommitMapFn unmap)
{
    uint32_t rc=0;
    uint64_t n=c->cap>>c->shift;
    for(uint64_t i=0;i<n;++i){
        if(c->zdrop)c->zdrop(i);
        if(test(c->bitmap,i)){
            uint32_t result=unmap(c->base+(i<<c->shift),chunk_size(c));
            if(!rc)rc=result;
        }
    }
    for(size_t i=0;i<o2n_commit_bitmap_words(c->cap,c->shift);++i){
        PUT(c->bitmap+i,0);
        if(c->holes)PUT(c->holes+i,0);
    }
    PUT(&c->chunks,0);PUT(&c->pre,0);PUT(&c->faults,0);
    PUT(&c->repeats,0);PUT(&c->fail_rc,0);PUT(&c->fail_count,0);PUT(&c->fail_addr,0);
    return rc;
}

static void insert_pc(O2nCommitPc *out,uint32_t *used,uint32_t capacity,O2nCommitPc p)
{
    if(!capacity||!p.count)return;
    for(uint32_t i=0;i<*used;++i)if(out[i].pc==p.pc&&out[i].lr==p.lr){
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
static void retire(O2nCommit *c,O2nCommitPc p)
{
    for(unsigned i=0;i<O2N_COMMIT_TOP_PCS;++i){
        O2nCommitPc *r=c->retired+i;
        if(!r->pc){*r=p;return;}
        if(r->pc==p.pc&&r->lr==p.lr){r->count+=p.count;return;}
    }
    c->retired_other+=p.count;
}
uint32_t o2n_commit_window_pcs(O2nCommit *c,O2nCommitPc *out,uint32_t n,uint64_t *other)
{
    uint32_t used=0;
    for(unsigned i=0;i<O2N_COMMIT_TOP_PCS;++i){
        O2nCommitPc *p=c->pcs+i;
        if(!LOAD(&p->pc))continue;
        O2nCommitPc sample=*p;
        uint64_t delta=sample.count-sample.seen;
        if(delta){
            sample.count=delta;insert_pc(out,&used,n,sample);p->seen+=delta;
        }else{
            retire(c,sample);PUT(&p->pc,0);PUT(&p->count,0);PUT(&p->lr,0);p->seen=0;
        }
    }
    if(other)*other=c->pc_other-c->other_seen;
    c->other_seen=c->pc_other;
    return used;
}
