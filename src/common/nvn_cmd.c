// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/nvn_cmd.h>
#include <o2n/util.h>

O2nNvnCbStats g_o2n_nvn_cb_stats;
bool g_o2n_nvn_cmd_remember, g_o2n_nvn_cmd_spill, g_o2n_nvn_cmd_spill_alt;
uint32_t g_o2n_nvn_cmd_min = O2N_NVN_CMD_MIN_DEFAULT;
void *(*g_o2n_nvn_spill_alloc)(void);
void (*g_o2n_nvn_spill_free)(void *);
bool (*g_o2n_nvn_spill_owns)(const void *);
uint64_t (*g_o2n_nvn_cb_clock)(void);

static void count(uint64_t *p,uint64_t n) { __atomic_fetch_add(p,n,__ATOMIC_RELAXED); }
static uint64_t address(const void *p) { return ((uintptr_t)p>>3)&O2N_NVN_CTL_ADDR_MASK; }
static uint64_t piece(const void *p,size_t n) { return (O2N_NVN_CTL_PIECE<<62)|((uint64_t)(n/8)<<44)|address(p); }
static void *decode(uint64_t word) { return (void *)(uintptr_t)((word&O2N_NVN_CTL_ADDR_MASK)<<3); }
size_t o2n_nvn_cmd_command_free(const O2nNvnCmd *c) { return c->cur ? c->end-c->cur : 0; }
size_t o2n_nvn_cmd_control_free(const O2nNvnCmd *c) { return c->ctl ? c->ctl_end-c->ctl : 0; }

static void release_spills(O2nNvnCmd *c)
{
    O2nNvnSpill *block=c->spill;
    for(unsigned i=0;block && i<O2N_NVN_SPILL_MAX;++i) {
        if((g_o2n_nvn_spill_owns && !g_o2n_nvn_spill_owns(block)) || block->owner!=c) break;
        O2nNvnSpill *next=block->next;
        if(g_o2n_nvn_spill_free) g_o2n_nvn_spill_free(block);
        block=next;
    }
    c->spill=NULL;
    c->spill_used=0;
}
void o2n_nvn_cmd_init(O2nNvnCmd *c,void *dev)
{
    bool done=c->magic==O2N_NVN_CMD_DONE;
    bool had=done || c->magic==O2N_NVN_CMD_MAGIC;
    uint32_t last=had ? c->round+c->cmd_used : 0;
    if(had) release_spills(c);
    uint64_t reserved=c->game10;
    *c=(O2nNvnCmd){.magic=O2N_NVN_CMD_MAGIC,.game10=reserved,.dev=dev,.spill_ok=done,.last_round=last};
}
void o2n_nvn_cmd_fini(O2nNvnCmd *c)
{
    release_spills(c);
    c->recording=0;
    c->magic=O2N_NVN_CMD_DONE;
}
void o2n_nvn_cmd_set_callback(O2nNvnCmd *c,O2nNvnMemCb cb) { c->cb=cb; }
void o2n_nvn_cmd_set_callback_data(O2nNvnCmd *c,void *data) { c->cb_data=data; }

static void raw_control(O2nNvnCmd *c,uint64_t word)
{
    if(!c->handle) c->handle=(uint64_t *)c->ctl;
    *(uint64_t *)c->ctl=word;
    c->ctl+=8;
    if(!c->spill_ctl) c->ctl_used+=8;
}
void o2n_nvn_cmd_add_control(O2nNvnCmd *c,void *mem,size_t size)
{
    if(!mem || ((uintptr_t)mem&7) || size<8) return;
    if(c->recording && c->handle && o2n_nvn_cmd_control_free(c)>=8)
        raw_control(c,(O2N_NVN_CTL_LINK<<62)|address(mem));
    c->ctl=mem;
    c->ctl_end=c->ctl+(size&~(size_t)7);
    c->ctl_size=size;
    c->ctl_used=0;
    c->spill_ctl=0;
}
static bool request(O2nNvnCmd *c,int event,size_t minimum)
{
    if(c->cb_depth) return false;
    if(g_o2n_nvn_cmd_spill && c->spill_ok && minimum<=O2N_NVN_SPILL_DATA &&
       c->spill_used<O2N_NVN_SPILL_MAX && g_o2n_nvn_spill_alloc) {
        O2nNvnSpill *b=g_o2n_nvn_spill_alloc();
        if(b) {
            b->owner=c;b->next=c->spill;c->spill=b;++c->spill_used;
            count(&g_o2n_nvn_cb_stats.spills,1);
            if(event==O2N_NVN_OUT_OF_CONTROL_MEMORY) {
                o2n_nvn_cmd_add_control(c,b+1,O2N_NVN_SPILL_DATA);
                c->spill_ctl=1;
            } else {
                o2n_nvn_cmd_add_command(c,b+1,O2N_NVN_SPILL_DATA);
                c->spill_cmd=1;
            }
            return true;
        }
        count(&g_o2n_nvn_cb_stats.spill_fails,1);
    }
    if(!c->cb) return false;
    if(event==O2N_NVN_OUT_OF_COMMAND_MEMORY && g_o2n_nvn_cmd_remember && c->last_round) {
        size_t ask=c->last_round>O2N_NVN_REMEMBER_MAX?O2N_NVN_REMEMBER_MAX:c->last_round;
        if(ask>minimum){minimum=ask;count(&g_o2n_nvn_cb_stats.raised,1);count(&g_o2n_nvn_cb_stats.raised_bytes,ask);}
        c->last_round=0;
    }
    uint64_t before=g_o2n_nvn_cb_clock?g_o2n_nvn_cb_clock():0;
    ++c->cb_depth; c->cb(c,event,minimum,c->cb_data); --c->cb_depth;
    count(&g_o2n_nvn_cb_stats.calls[event],1);
    if(g_o2n_nvn_cb_clock) {
        uint64_t elapsed=g_o2n_nvn_cb_clock()-before;
        count(&g_o2n_nvn_cb_stats.ticks,elapsed);
        uint64_t max=__atomic_load_n(&g_o2n_nvn_cb_stats.ticks_max,__ATOMIC_RELAXED);
        while(elapsed>max && !__atomic_compare_exchange_n(&g_o2n_nvn_cb_stats.ticks_max,&max,elapsed,true,__ATOMIC_RELAXED,__ATOMIC_RELAXED)) {}
    }
    return true;
}
static bool control(O2nNvnCmd *c,uint64_t word)
{
    size_t need=word?16:8;
    if(o2n_nvn_cmd_control_free(c)<need) request(c,O2N_NVN_OUT_OF_CONTROL_MEMORY,256);
    if(o2n_nvn_cmd_control_free(c)<need) return false;
    raw_control(c,word);
    return true;
}
static bool close_piece(O2nNvnCmd *c)
{
    if(c->piece) {
        if(c->cur!=c->piece) c->pending=piece(c->piece,c->cur-c->piece);
        c->piece=NULL;
    }
    if(!c->pending) return true;
    if(!control(c,c->pending)) return false;
    c->pending=0;
    return true;
}
void o2n_nvn_cmd_split(O2nNvnCmd *c) { if(c->recording && !close_piece(c)) ++c->drops; }
void o2n_nvn_cmd_add_command(O2nNvnCmd *c,void *mem,size_t size)
{
    if(!mem || ((uintptr_t)mem&7)) return;
    if(c->recording && !close_piece(c)) {++c->drops;return;}
    if(c->spill_cmd) count(&g_o2n_nvn_cb_stats.spill_bytes,c->cur?c->cmd_size-o2n_nvn_cmd_command_free(c):0);
    else {c->round+=c->cmd_used;count(&g_o2n_nvn_cb_stats.bytes,c->cmd_used);}
    c->cur=mem;c->end=c->cur+(size&~(size_t)7);c->cmd_size=size&~(size_t)7;
    c->cmd_used=0;c->spill_cmd=0;
}
void o2n_nvn_cmd_begin(O2nNvnCmd *c)
{
    c->recording=1;c->piece=NULL;c->pending=0;c->handle=NULL;
}
uint64_t o2n_nvn_cmd_end(O2nNvnCmd *c)
{
    if(!c->recording) return 0;
    bool ok=close_piece(c) && control(c,0);
    c->recording=0;
    if(!ok){++c->drops;return 0;}
    count(&g_o2n_nvn_cb_stats.recordings,1);
    return (uintptr_t)c->handle;
}
void *o2n_nvn_cmd_put(O2nNvnCmd *c,uint32_t op,uint32_t payload)
{
    if(!c->recording || payload>O2N_NVN_REC_MAX-8) goto fail;
    size_t bytes=(payload+15u)&~7u;
    if(c->pending && !close_piece(c)) goto fail;
    if(c->piece && (size_t)(c->cur-c->piece)+bytes>O2N_NVN_PIECE_MAX && !close_piece(c)) goto fail;
    if(o2n_nvn_cmd_command_free(c)<bytes) {
        if(!close_piece(c)) goto fail;
        request(c,O2N_NVN_OUT_OF_COMMAND_MEMORY,bytes>g_o2n_nvn_cmd_min?bytes:g_o2n_nvn_cmd_min);
        if(o2n_nvn_cmd_command_free(c)<bytes) goto fail;
    }
    if(!c->piece)c->piece=c->cur;
    uint32_t *header=(uint32_t *)c->cur;
    header[0]=op;header[1]=bytes;
    c->cur+=bytes;
    if(!c->spill_cmd)c->cmd_used+=bytes;
    return header+2;
fail:
    ++c->drops;return NULL;
}
void o2n_nvn_cmd_walk(uint64_t handle,O2nNvnRecFn fn,void *ctx,O2nNvnWalk *out)
{
    o2n_nvn_cmd_walk_inline(handle,fn,ctx,out);
}
int32_t o2n_nvn_cmd_pieces(uint64_t handle,uint32_t max)
{
    const uint64_t *p=(const uint64_t *)(uintptr_t)handle;
    int32_t n=0;
    while(p) {
        if((uintptr_t)p&7)return -1;
        if(!max--)return -2;
        uint64_t word=*p++;
        if(!word)return n;
        if(word>>62==O2N_NVN_CTL_LINK)p=decode(word);
        else if(word>>62==O2N_NVN_CTL_PIECE)++n;
        else return -1;
    }
    return n;
}
void o2n_nvn_cmd_flatten(uint64_t handle,uint64_t *out,int32_t n)
{
    const uint64_t *p=(const uint64_t *)(uintptr_t)handle;
    for(unsigned i=0;p && n>0 && i<O2N_NVN_WALK_MAX_ENTRIES;++i) {
        uint64_t word=*p++;
        if(word>>62==O2N_NVN_CTL_LINK)p=decode(word);
        else if(word>>62==O2N_NVN_CTL_PIECE){*out++=word;--n;}
        else break;
    }
    *out=0;
}
static bool call_failed(O2nNvnCmd *c,uint64_t h)
{
    ++c->drops;count(&g_o2n_nvn_cb_stats.call_fails,1);
    if(!h)count(&g_o2n_nvn_cb_stats.call_zero,1);
    return false;
}
bool o2n_nvn_cmd_call(O2nNvnCmd *c,uint64_t handle)
{
    if(!c->recording || !handle || o2n_nvn_cmd_pieces(handle,O2N_NVN_WALK_MAX_ENTRIES)<0 || !close_piece(c)) return call_failed(c,handle);
    const uint64_t *p=(const uint64_t *)(uintptr_t)handle;
    while(p && *p) {
        uint64_t word=*p++;
        if(word>>62==O2N_NVN_CTL_LINK)p=decode(word);
        else if(!control(c,word))return call_failed(c,handle);
    }
    return true;
}
typedef struct { O2nNvnCmd *c; uint32_t head; bool ok,was_head; } Copy;
static void copy_record(void *ctx,uint32_t op,const void *payload,uint32_t size)
{
    Copy *copy=ctx;
    if(!copy->ok)return;
    if(op==copy->head && !copy->was_head)o2n_nvn_cmd_split(copy->c);
    copy->was_head=op==copy->head;
    void *dst=o2n_nvn_cmd_put(copy->c,op,size);
    if(dst)o2n_memcpy(dst,payload,size);
    else copy->ok=false;
}
bool o2n_nvn_cmd_copy(O2nNvnCmd *c,uint64_t handle,uint32_t head_op)
{
    if(!c->recording || !handle)return call_failed(c,handle);
    Copy copy={.c=c,.head=head_op,.ok=true};
    O2nNvnWalk walk;
    o2n_nvn_cmd_walk(handle,copy_record,&copy,&walk);
    return copy.ok && !walk.bad ? true : call_failed(c,handle);
}
