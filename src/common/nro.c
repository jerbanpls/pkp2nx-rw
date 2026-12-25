// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/nro.h>
#include <o2n/util.h>

static bool aligned(uint64_t n){return !(n&(O2N_RO_PAGE-1));}

/* ELF's numbers for the entries of a module's dynamic list that are read here. */
enum { DYN_END=0, DYN_HASH=4, DYN_STRINGS=5, DYN_SYMBOLS=6, DYN_STRINGS_SIZE=10, DYN_KINDS };
enum { SYMBOL_SIZE=24 };

/* Whether size bytes at off lie in [from, from+len). */
static bool within(uint64_t off,uint64_t size,uint64_t from,uint64_t len)
{
    return off>=from && off-from<=len && size<=len-(off-from);
}

/* Collects the values of the dynamic list that MOD0 points at, by kind; those that
 * are missing are 0. False without a MOD0. */
static bool read_dynamic(const uint8_t *img,uint64_t size,uint64_t value[DYN_KINDS])
{
    const uint64_t mod=o2n_rd32(img+4);
    if(!within(mod,8,0,size) || o2n_memcmp(img+mod,"MOD0",4))return false;
    /* Relative to MOD0, and may point before it. */
    uint64_t at=mod+(int32_t)o2n_rd32(img+mod+4);
    for(;within(at,16,0,size);at+=16) {
        const uint64_t kind=o2n_rd64(img+at);
        if(kind==DYN_END)break;
        if(kind<DYN_KINDS)value[kind]=o2n_rd64(img+at+8);
    }
    return true;
}

/* Notes where the names and symbols are, for hooks by name. A module loads
 * without them, so a table that does not lie in rodata is only left out. */
static void find_symbols(const uint8_t *img,uint64_t size,O2nNsoHeader *h)
{
    uint64_t dyn[DYN_KINDS]={0};
    if(!read_dynamic(img,size,dyn))return;
    const uint64_t ro=h->seg[1].mem_off,ro_size=h->seg[1].size;
    const uint64_t strings=dyn[DYN_STRINGS],symbols=dyn[DYN_SYMBOLS],hash=dyn[DYN_HASH];
    if(within(strings,dyn[DYN_STRINGS_SIZE],ro,ro_size)) {
        h->dynstr_off=strings-ro;
        h->dynstr_size=dyn[DYN_STRINGS_SIZE];
    }
    /* Only the hash table has the number of symbols. Without one they are taken
     * to reach up to the strings, as linkers lay them. */
    uint64_t bytes=strings>symbols?strings-symbols:0;
    if(hash && within(hash,8,0,size))bytes=(uint64_t)SYMBOL_SIZE*o2n_rd32(img+hash+4);
    if(within(symbols,bytes,ro,ro_size)) {
        h->dynsym_off=symbols-ro;
        h->dynsym_size=bytes;
    }
}
int o2n_nro_parse(const uint8_t *img,uint64_t size,uint64_t bss_size,O2nNsoHeader *out,char *err,size_t cap)
{
    if(!img || size<0x80 || !aligned(size)||!aligned(bss_size)||o2n_memcmp(img+16,"NRO0",4)||
       o2n_rd32(img+24)!=size)return o2n_refuse(err,cap,"invalid NRO header or size");
    O2nNsoHeader parsed={0},*const h=&parsed;
    uint64_t end=0;
    for(unsigned i=0;i<3;++i){
        uint32_t off=o2n_rd32(img+32+8*i),n=o2n_rd32(img+36+8*i);
        if(off!=end || !aligned(off) || !aligned(n) || n>size-end)return o2n_refuse(err,cap,"invalid NRO segment");
        h->seg[i]=(O2nNsoSegment){.mem_off=off,.file_off=off,.size=n,.file_size=n};
        end+=n;
    }
    h->bss_size=o2n_rd32(img+56);
    if(end!=size || !h->seg[0].size || h->bss_size>bss_size)return o2n_refuse(err,cap,"NRO image or bss does not fit");
    o2n_memcpy(h->module_id,img+64,32);
    find_symbols(img,size,h);
    *out=parsed;
    return 0;
}
int o2n_nrr_parse(const uint8_t *data,uint64_t size,uint32_t *table,uint32_t *count,char *err,size_t cap)
{
    if(!data || size<0x348 || o2n_memcmp(data,"NRR0",4))return o2n_refuse(err,cap,"invalid NRR header");
    unsigned off=data[5]==1?0x4c0:0x340;
    if(size<off+8)return o2n_refuse(err,cap,"short NRR header");
    unsigned start=o2n_rd32(data+off),n=o2n_rd32(data+off+4);
    if(start>size || 32ull*n>size-start)return o2n_refuse(err,cap,"NRR hash list outside file");
    *table=start;*count=n;return 0;
}
/* The place of the list at an address; of the first free one for address 0, which
 * no list has. NULL: there is none. */
static O2nRoRange *list_at(O2nRo *ro,uint64_t addr)
{
    for(O2nRoRange *list=ro->lists;list!=ro->lists+O2N_RO_MAX_NRR;++list)
        if(list->addr==addr)return list;
    return NULL;
}
uint32_t o2n_ro_register(O2nRo *ro,const O2nRoOps *ops,uint64_t addr,uint64_t size,char *err,size_t cap)
{
    if(!addr||!aligned(addr))return O2N_RO_RC_INVALID_ADDRESS;
    if(!size||!aligned(size))return O2N_RO_RC_INVALID_SIZE;
    if(list_at(ro,addr))return O2N_RO_RC_INVALID_NRR;
    O2nRoRange *const place=list_at(ro,0);
    if(!place)return O2N_RO_RC_TOO_MANY_NRR;
    const O2nRoRange list={addr,size};
    uint32_t table,count;
    const bool good=!ops->commit(list) && ops->readable(list) &&
        !o2n_nrr_parse((const uint8_t *)(uintptr_t)addr,size,&table,&count,err,cap);
    if(good)*place=list;
    return good?0:O2N_RO_RC_INVALID_NRR;
}
uint32_t o2n_ro_unregister(O2nRo *ro,uint64_t addr)
{
    O2nRoRange *const list=addr?list_at(ro,addr):NULL;
    if(list)*list=(O2nRoRange){0};
    return list?0:O2N_RO_RC_NOT_REGISTERED;
}
/* Whether a list has the digest. It is the game's memory: each look reads all of it anew. */
static bool vouches(const O2nRoRange *list,const O2nRoOps *ops,const uint8_t digest[32])
{
    if(!list->addr || !ops->readable(*list))return false;
    const uint8_t *const data=(const uint8_t *)(uintptr_t)list->addr;
    uint32_t table,left;
    if(o2n_nrr_parse(data,list->size,&table,&left,NULL,0))return false;
    const uint8_t *entry=data+table;
    for(;left && o2n_memcmp(entry,digest,32);--left)entry+=32;
    return left!=0;
}
static bool registered(const O2nRo *ro,const O2nRoOps *ops,const uint8_t digest[32])
{
    const O2nRoRange *list=ro->lists,*const end=list+O2N_RO_MAX_NRR;
    while(list!=end && !vouches(list,ops,digest))++list;
    return list!=end;
}
typedef struct { O2nRo *ro; O2nRoModule *module; } Lookup;
static uint64_t module_text(void *ctx,const char *name,uint32_t *size)
{
    Lookup *l=ctx;
    if(!o2n_strcmp(name,l->module->name)){*size=l->module->text_size;return l->module->base;}
    for(unsigned i=0;i<O2N_RO_MAX_NRO;++i)if(l->ro->mod[i].base && !o2n_strcmp(name,l->ro->mod[i].name)){
        *size=l->ro->mod[i].text_size;return l->ro->mod[i].base;
    }
    return l->ro->plan.text?l->ro->plan.text(NULL,name,size):0;
}
static void name_module(O2nRo *ro,O2nRoModule *m)
{
    unsigned index=0;
    while(index<ro->nids && o2n_memcmp(ro->ids[index],m->build_id,32))++index;
    if(index==ro->nids && index<O2N_RO_MAX_IDS){o2n_memcpy(ro->ids[ro->nids++],m->build_id,32);}
    if(index<O2N_RO_MAX_IDS)o2n_snprintf(m->name,sizeof m->name,"nro%u",index);
    else o2n_strlcpy(m->name,"nro?",sizeof m->name);
}
static bool install_patches(O2nRo *ro,O2nRoModule *m,O2nRewriteTarget *t,const O2nNsoHeader *h,O2nRoLoadInfo *info,char *err,size_t cap)
{
    uint8_t *img=(uint8_t *)(uintptr_t)m->nro_src;
    bool installed[O2N_HOOK_TABLE_MAX]={0};
    if(ro->by_name.n>O2N_HOOK_TABLE_MAX)return false;
    if(ro->by_name.n){
        info->hooks=o2n_hook_install(&(O2nHookImage){img,m->nro_size,h,m->base},t,ro->by_name.at,ro->by_name.n,installed,err,cap);
        if(info->hooks<0)return false;
    }
    for(unsigned type=0;type<2;++type){
        const O2nRoPlaces places=type?ro->plan.probes:ro->plan.game_log;
        uint64_t target=type?ro->enter.probes:ro->enter.game_log;
        for(unsigned i=0;i<places.n;++i){
            const O2nPatch *p=places.at+i;
            if(o2n_strcmp(p->module,m->name))continue;
            if(p->offset+4ull>m->text_size||o2n_rd32(img+p->offset)!=p->old_word)return false;
            const O2nHookPlace place={.img=img,.text_size=m->text_size,.img_addr=m->base,.off=p->offset,
                                      .index=i,.target=target,.probe=type!=0};
            if(!o2n_hook_place(&place,t,err,cap))return false;
            ++info->entries;
        }
    }
    static O2nPatch local[O2N_PATCH_MAX]; /* loader service serializes requests */
    unsigned count=0;
    Lookup lookup={ro,m};
    for(unsigned i=0;i<ro->plan.patches.n;++i){
        O2nPatch p=ro->plan.patches.at[i];
        if(o2n_strcmp(p.module,m->name))continue;
        if(count>=O2N_PATCH_MAX)return false;
        if(p.branch){
            uint32_t bytes=0;uint64_t dest=module_text(&lookup,p.target,&bytes);
            if(!dest||p.target_offset+4ull>bytes||p.offset+4ull>m->text_size)return false;
            dest+=p.target_offset;
            p.new_word=o2n_patch_branch(m->base+p.offset,dest,p.branch==O2N_PATCH_BL);
            if(!p.new_word){
                if(p.branch!=O2N_PATCH_BL)return false;
                size_t at=(t->patch_used+1)&~(size_t)1;
                if(at+4>t->patch_cap)return false;
                p.new_word=o2n_patch_branch(m->base+p.offset,t->patch_addr+4*at,true);
                if(!p.new_word)return false;
                t->patch[at]=0x58000050;t->patch[at+1]=0xd61f0200;
                o2n_wr64(t->patch+at+2,dest);t->patch_used=at+4;
            }
        }
        local[count++]=p;
    }
    const O2nPatchImage image={.name=m->name,.bytes=img,.text_size=m->text_size,
                               .ro_off=h->seg[1].mem_off,.ro_size=m->ro_size};
    info->patches=o2n_patch_apply(&image,local,count,NULL,err,cap);
    return info->patches>=0;
}
static uint32_t alias(const O2nRoOps *ops,O2nRoAlias a,O2nRoLoadInfo *info)
{
    if(!a.src.size)return 0;
    uint32_t rc=0;
    for(unsigned i=0;i<O2N_RO_MAP_TRIES;++i){
        rc=ops->show(a);
        if(!rc)return 0;
        if(i+1<O2N_RO_MAP_TRIES){++info->map_retries;ops->commit(a.src);}
    }
    return rc;
}
uint32_t o2n_ro_map(O2nRo *ro,const O2nRoOps *ops,uint64_t addr,uint64_t size,uint64_t bss,uint64_t bss_size,
                    uint64_t *out,O2nRoLoadInfo *info,char *err,size_t cap)
{
    *out=0;*info=(O2nRoLoadInfo){.slot=-1};
    if(!addr || !aligned(addr) || (bss_size&&(!bss||!aligned(bss))))return O2N_RO_RC_INVALID_ADDRESS;
    if(!size||!aligned(size)||!aligned(bss_size))return O2N_RO_RC_INVALID_SIZE;
    int slot=-1;
    for(int i=0;i<O2N_RO_MAX_NRO;++i) {
        if(ro->mod[i].base && ro->mod[i].nro_src==addr)return O2N_RO_RC_ALREADY_LOADED;
        if(!ro->mod[i].base && slot<0)slot=i;
    }
    if(slot<0)return O2N_RO_RC_TOO_MANY_NRO;
    const O2nRoRange image={addr,size},zeroed={bss,bss_size};
    uint32_t rc=O2N_RO_RC_INVALID_NRO;
    O2nNsoHeader parsed;
    O2nRoModule m={.nro_src=addr,.nro_size=size,.bss_src=bss,.bss_size=bss_size};
    bool locked=false,patch_mapped=false,image_mapped=false,bss_mapped=false;
    uint8_t *img=(void *)(uintptr_t)addr,digest[32];
    ops->hold(image,zeroed);
    if(ops->commit(image)||!ops->plain(image)||
       (bss_size&&(ops->commit(zeroed)||!ops->plain(zeroed))))goto done;
    if(o2n_nro_parse(img,size,bss_size,&parsed,err,cap))goto done;
    ops->digest(image,digest);
    if(!registered(ro,ops,digest))goto done;
    m.text_size=parsed.seg[0].size;m.ro_size=parsed.seg[1].size;
    o2n_memcpy(m.build_id,parsed.module_id,32);
    for(unsigned i=0;i<O2N_RO_MAX_NRO;++i)
        if(ro->mod[i].base&&!o2n_memcmp(ro->mod[i].build_id,m.build_id,32)){rc=O2N_RO_RC_ALREADY_LOADED;goto done;}
    name_module(ro,&m);
    if(ops->save)ops->save(&m);
    o2n_rewrite_scan((const uint32_t *)img,m.text_size/4,&ro->plan.opt,&info->st);
    uint64_t words=info->st.patch_words+o2n_hook_room(ro->by_name.n+ro->plan.game_log.n,O2N_HOOK_VENEER_WORDS)+
        o2n_hook_room(ro->plan.probes.n,O2N_PROBE_VENEER_WORDS)+5ull*ro->plan.patches.n;
    if(info->st.unsupported||words>(O2N_RO_BRANCH_REACH/4))goto done;
    uint64_t reserve=O2N_ALIGN_UP(words*4+16,O2N_RO_PAGE);
    m.patch_size=reserve;
    if(reserve+m.text_size>O2N_RO_BRANCH_REACH||size>UINT64_MAX-reserve||bss_size>UINT64_MAX-reserve-size)goto done;
    m.patch_mem=ops->code_pages(reserve);
    if(!m.patch_mem){rc=O2N_RO_RC_INTERNAL;goto done;}
    ops->claim();locked=true;
    m.start=ops->room(reserve+size+bss_size);
    if(!m.start){rc=O2N_RO_RC_OUT_OF_ADDRESS_SPACE;goto done;}
    m.base=m.start+reserve;
    O2nRewriteTarget t={(uint32_t *)img,m.text_size/4,m.base,m.patch_mem,reserve/4,0,m.start};
    if(o2n_rewrite_apply(&t,&ro->plan.opt,&info->st,err,cap)||!install_patches(ro,&m,&t,&parsed,info,err,cap))goto done;
    info->patch_used=t.patch_used; /* in words, for the log */
    m.patch_size=O2N_ALIGN_UP(4*t.patch_used,O2N_RO_PAGE);
    if(!m.patch_size){ops->free_pages(m.patch_mem);m.patch_mem=NULL;}
    const O2nRoAlias code={m.start,{(uintptr_t)m.patch_mem,m.patch_size}},
                     loaded={m.base,image},tail={m.base+size,zeroed};
    if(m.patch_size){rc=alias(ops,code,info);if(rc)goto done;patch_mapped=true;}
    rc=alias(ops,loaded,info);if(rc)goto done;image_mapped=true;
    if(bss_size){rc=alias(ops,tail,info);if(rc)goto done;bss_mapped=true;}
    ops->settle();locked=false;
    if(m.patch_size&&(rc=ops->protect((O2nRoRange){m.start,m.patch_size},5)))goto done;
    for(unsigned i=0;i<3;++i){
        O2nNsoSegment *seg=parsed.seg+i;
        if(seg->size&&(rc=ops->protect((O2nRoRange){m.base+seg->mem_off,seg->size},i==0?5:i==1?1:3)))goto done;
    }
    if(bss_size&&(rc=ops->protect((O2nRoRange){m.base+size,bss_size},3)))goto done;
    ro->mod[slot]=m;*out=m.base;info->slot=slot;rc=0;
done:
    if(rc){
        if(bss_mapped)ops->hide((O2nRoAlias){m.base+size,zeroed});
        if(image_mapped)ops->hide((O2nRoAlias){m.base,image});
        if(patch_mapped)ops->hide((O2nRoAlias){m.start,{(uintptr_t)m.patch_mem,m.patch_size}});
        if(m.patch_mem)ops->free_pages(m.patch_mem);
    }
    if(locked)ops->settle();
    ops->hold((O2nRoRange){0},(O2nRoRange){0});
    return rc;
}
static O2nRoModule *module_at(O2nRo *ro,uint64_t base)
{
    for(O2nRoModule *m=ro->mod;base && m!=ro->mod+O2N_RO_MAX_NRO;++m)
        if(m->base==base)return m;
    return NULL;
}
uint32_t o2n_ro_unmap(O2nRo *ro,const O2nRoOps *ops,uint64_t base,int *slot,char *err,size_t cap)
{
    O2nRoModule *const m=module_at(ro,base);
    if(!m)return O2N_RO_RC_NOT_LOADED;
    /* All three are tried; the first failure is the answer, and the module stays. */
    const O2nRoAlias parts[]={
        {base+m->nro_size,{m->bss_src,m->bss_size}},
        {base,{m->nro_src,m->nro_size}},
        {m->start,{(uintptr_t)m->patch_mem,m->patch_size}},
    };
    uint32_t failed=0;
    for(unsigned i=0;i<O2N_ARRAY_SIZE(parts);++i) {
        const uint32_t rc=parts[i].src.size?ops->hide(parts[i]):0;
        if(!failed)failed=rc;
    }
    if(failed)return failed;
    if(m->patch_mem)ops->free_pages(m->patch_mem);
    *slot=(int)(m-ro->mod);
    *m=(O2nRoModule){0};
    return 0;
}
