// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/movie_core.h>
#include <string.h>

void o2n_mv_init(O2nMvCore *c,uint32_t cap,int outputs)
{
    *c=(O2nMvCore){.in_cap=cap,.nout=outputs>0 && outputs<=O2N_MV_NOUT?outputs:O2N_MV_NOUT};
    c->ninfree=O2N_MV_NIN;
    for(int i=0;i<O2N_MV_NIN;++i)c->infree[i]=i;
}
void o2n_mv_start(O2nMvCore *c){c->started=true;}

static void erase_input(O2nMvCore *c,int at)
{
    --c->ninfree;
    for(int i=at;i<c->ninfree;++i)c->infree[i]=c->infree[i+1];
}
uint32_t o2n_mv_acquire_input(O2nMvCore *c,uint64_t now,int32_t *idx,int32_t *left,uint64_t *wake)
{
    *idx=-1;*left=0;*wake=0;
    if(!c->started || c->in_eos)return O2N_MV_NO_INPUT;
    for(int k=0;k<c->ninfree;++k) {
        int i=c->infree[k];
        uint64_t since=c->instale[i];
        if(since && now-since<O2N_MV_STALE_NS) {
            uint64_t due=since+O2N_MV_STALE_NS;
            if(!*wake || due<*wake)*wake=due;
            continue;
        }
        erase_input(c,k);
        c->instale[i]=0;c->inown[i]=true;
        *idx=i;*left=c->ninfree;*wake=0;return 0;
    }
    return O2N_MV_NO_INPUT;
}
/* A client may send an input it acquired before a flush, or one it never
 * acquired. Only an input that waits already is refused. */
uint32_t o2n_mv_send(O2nMvCore *c,int32_t i,int32_t off,int32_t size,int64_t pts,uint32_t flags,uint32_t *what)
{
    *what=0;
    if(i<0 || i>=O2N_MV_NIN || off<0 || size<0 || (uint64_t)off+size>c->in_cap)
        return O2N_MV_BAD_ARG;
    for(int k=0;k<c->npend;++k)if(c->pend[k].in==i)return O2N_MV_BAD_ARG;
    bool owned=c->inown[i];
    if(c->in_eos) {
        /* Nothing is decoded after the end. The input goes back once. A stale
         * one is in the free list since the flush. */
        if(!owned && !c->instale[i])return O2N_MV_BAD_ARG;
        if(owned)c->infree[c->ninfree++]=i;
        c->inown[i]=false;c->instale[i]=0;
        return 0;
    }
    if(c->npend==O2N_MV_NIN)return O2N_MV_BAD_ARG;
    for(int k=0;k<c->ninfree;++k)if(c->infree[k]==i){erase_input(c,k);break;}
    c->inown[i]=false;c->instale[i]=0;
    c->pend[c->npend++]=(O2nMvPacket){.in=i,.off=off,.size=size,.pts=pts,.flags=flags};
    if(flags&O2N_MV_FLAG_EOS)c->in_eos=true;
    *what=O2N_MV_SENT_QUEUED;
    return 0;
}
bool o2n_mv_take(O2nMvCore *c,O2nMvPacket *pk,int32_t *slot)
{
    if(!c->npend)return false;
    for(int i=0;i<c->nout;++i) {
        if(c->out[i].used)continue;
        *pk=c->pend[0];*slot=i;
        --c->npend;
        for(int k=0;k<c->npend;++k)c->pend[k]=c->pend[k+1];
        c->out[i].used=1;
        /* An end packet without a time, or as long as the buffer, has no data. */
        if((pk->flags&O2N_MV_FLAG_EOS) && (pk->pts<0 || (uint32_t)pk->size>=c->in_cap))
            pk->size=0;
        return true;
    }
    return false;
}
uint32_t o2n_mv_done(O2nMvCore *c,const O2nMvPacket *pk,int32_t slot,bool got)
{
    if(pk->in>=0 && pk->in<O2N_MV_NIN && c->ninfree<O2N_MV_NIN)c->infree[c->ninfree++]=pk->in;
    unsigned events=c->in_eos?0:1u<<O2N_MV_EV_INPUT;
    O2nMvOut *out=c->out+slot;
    if(!got && !(pk->flags&O2N_MV_FLAG_EOS)){out->used=0;return events;}
    *out=(O2nMvOut){.used=1,.pic=got,.flags=pk->flags,.pts=pk->pts};
    c->outq[c->noutq++]=slot;
    if(!c->out_signaled){c->out_signaled=true;events|=1u<<O2N_MV_EV_OUTPUT;}
    return events;
}
uint32_t o2n_mv_acquire_output(O2nMvCore *c,int32_t *idx,int64_t *pts,uint32_t *flags,int32_t *left,bool *next)
{
    *idx=-1;*left=0;*next=false;
    if(!c->noutq || !c->started)return O2N_MV_NO_OUTPUT;
    int i=c->outq[0];--c->noutq;
    for(int k=0;k<c->noutq;++k)c->outq[k]=c->outq[k+1];
    O2nMvOut *out=c->out+i;
    out->cli=1;
    if(++c->held>c->held_max)c->held_max=c->held;
    *idx=i;*pts=out->pts;*flags=out->flags;*left=c->noutq;
    *next=c->noutq!=0;c->out_signaled=*next;
    return 0;
}
static bool release_slot(O2nMvCore *c,int32_t i)
{
    if(i<0 || i>=c->nout || !c->out[i].cli)return false;
    c->out[i].cli=0;c->out[i].used=0;c->out[i].rnd=0;c->out[i].pic=0;
    if(c->held)--c->held;
    return true;
}
bool o2n_mv_release(O2nMvCore *c,int32_t i)
{
    if(i>=0 && i<c->nout && c->out[i].cli && c->out[i].rnd)c->tex_rel=true;
    return release_slot(c,i);
}
int o2n_mv_rendered(O2nMvCore *c,int32_t i)
{
    if(i<0 || i>=c->nout)return 0;
    int released=0;
    if(!c->tex_rel)for(int k=0;k<c->nout;++k)
        if(k!=i && c->out[k].rnd && release_slot(c,k))++released;
    if(c->out[i].cli)c->out[i].rnd=1;
    return released;
}
void o2n_mv_reset(O2nMvCore *c,uint64_t now,bool close)
{
    c->ninfree=O2N_MV_NIN;c->npend=c->noutq=c->held=0;
    c->in_eos=c->out_signaled=false;
    for(int i=0;i<O2N_MV_NIN;++i){
        c->infree[i]=i;
        /* Zero means "not stale", so a flush at time 0 is kept as 1. */
        c->instale[i]=c->inown[i]?(now?now:1):0;
        c->inown[i]=false;
    }
    for(int i=0;i<c->nout;++i) {
        /* The picture stays readable after a flush. */
        O2nMvOut *out=c->out+i;
        out->used=out->cli=out->rnd=0;
        if(close)out->pic=0;
    }
}
bool o2n_mv_pending(const O2nMvCore *c){return c->npend!=0;}

bool o2n_mv_defer_add(O2nMvDefer *d,uint32_t dec,int32_t ev,uint64_t due)
{
    if(ev!=O2N_MV_EV_OUTPUT)for(int i=0;i<d->n;++i)
        if(d->q[i].dec==dec && d->q[i].ev==ev && d->q[i].due<=due)return true;
    if(d->n==O2N_MV_DEFER_MAX)return false;
    d->q[d->n].dec=dec;d->q[d->n].ev=ev;d->q[d->n++].due=due;
    return true;
}
void o2n_mv_defer_drop(O2nMvDefer *d,uint32_t dec)
{
    int n=0;
    for(int i=0;i<d->n;++i)if(d->q[i].dec!=dec)d->q[n++]=d->q[i];
    d->n=n;
}
bool o2n_mv_defer_next(O2nMvDefer *d,uint64_t now,uint32_t *dec,int32_t *ev,uint64_t *next)
{
    *next=0;
    for(int i=0;i<d->n;++i){
        if(d->q[i].due<=now) {
            *dec=d->q[i].dec;*ev=d->q[i].ev;
            --d->n;
            for(int k=i;k<d->n;++k)d->q[k]=d->q[k+1];
            return true;
        }
        if(!*next || d->q[i].due<*next)*next=d->q[i].due;
    }
    return false;
}
