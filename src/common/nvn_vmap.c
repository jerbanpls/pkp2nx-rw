// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include <o2n/nvn_vmap.h>
#include <o2n/nvn_abi.h>

static bool fits(int64_t offset, uint64_t bytes, uint64_t capacity)
{
    return offset>=0 && (uint64_t)offset<=capacity &&
           bytes<=capacity-(uint64_t)offset;
}

const char *o2n_vmap_refusal(int64_t voff, uint64_t size, uint64_t vsize,
                             bool has_phys, int64_t poff, uint64_t psize)
{
    if (!size || !fits(voff,size,vsize) || (has_phys && !fits(poff,size,psize)))
        return "outside the virtual or the physical pool, or empty";
    const uint64_t mask=O2N_VMAP_PAGE-1;
    if (((voff|size)&mask) || (has_phys && (poff&mask)))
        return "not whole 64 KiB pages (smaller pages are not mapped on the Switch 1 backend)";
    return NULL;
}

/* Bytes of the run in front of a place in the virtual pool: none to all of it. */
static uint64_t bytes_before(const O2nVmapRun *r, uint64_t place)
{
    if (place<=r->voff) return 0;
    return place-r->voff<r->size ? place-r->voff : r->size;
}

bool o2n_vmap_overlaps(const O2nVmapRun *r, uint64_t lo, uint64_t hi)
{
    return bytes_before(r,lo)<bytes_before(r,hi);
}

/* The run without its first bytes. */
static O2nVmapRun behind(O2nVmapRun r, uint64_t bytes)
{
    r.voff+=bytes;
    r.poff+=bytes;
    r.size-=bytes;
    return r;
}

O2nVmapRest o2n_vmap_cut(const O2nVmapRun *r, uint64_t lo, uint64_t hi)
{
    const uint64_t front=bytes_before(r,lo), upto=bytes_before(r,hi);
    O2nVmapRest rest={0};
    if (front>=upto) { /* not met */
        rest.run[rest.n++]=*r;
        return rest;
    }
    if (front) {
        rest.run[rest.n]=*r;
        rest.run[rest.n++].size=front;
    }
    if (upto<r->size) rest.run[rest.n++]=behind(*r,upto);
    return rest;
}

static bool linear(uint32_t flags)
{
    return (flags&(NVN_TEX_LINEAR|NVN_TEX_LINEAR_RENDER_TARGET))!=0;
}

uint32_t o2n_nvn_storage_class(uint32_t f, uint32_t flags, uint32_t target)
{
    if (linear(flags) || target==NVN_TARGET_BUFFER) return O2N_NVN_CLASS_DEFAULT;
    /* Depth and stencil formats occupy the contiguous NVN range 31–36 hex. */
    static const unsigned char extra[]={2,1,5,0,5,4};
    unsigned index=f-0x31;
    return O2N_NVN_CLASS_DEFAULT | (index<sizeof extra ? extra[index] : 0);
}

uint32_t o2n_nvn_raw_storage_class(uint32_t f, uint32_t flags)
{
    if (linear(flags)) return 1;
    if (!f) return 0;
    static const unsigned char raw[]={3,3,4,2,4,5};
    unsigned index=f-0x31;
    return index<sizeof raw ? raw[index] : 2;
}

/* A class is a family, 100 or 300 hex, and the number of a page kind in it. */
bool o2n_nvn_class_known(int32_t storage_class)
{
    const uint32_t cls=(uint32_t)storage_class, family=cls>>8, page=cls&0xff;
    return (family==1 || family==3) && page<15 && page!=7;
}

uint32_t o2n_cpuaddr_in_pool(uint64_t a, uint64_t n, uint64_t cpu, uint64_t size,
                             uint64_t *off)
{
    if (!cpu || a<cpu || a-cpu>=size) return O2N_CPUADDR_OUT;
    uint64_t offset=a-cpu;
    if (off) *off=offset;
    return (n?n:1)>size-offset ? O2N_CPUADDR_CROSS : O2N_CPUADDR_IN;
}

uint64_t o2n_copy_extent(int32_t width, int32_t height, int32_t depth,
                         uint32_t bw, uint32_t bh, uint32_t bpb, int64_t row, int64_t image)
{
    if (width<=0 || height<=0 || !bw || !bh || !bpb) return 0;
    uint64_t columns=1+((uint64_t)width-1)/bw;
    uint64_t rows=1+((uint64_t)height-1)/bh;
    uint64_t last=columns*bpb;
    uint64_t stride=row>0?(uint64_t)row:last;
    uint64_t plane=image>0?(uint64_t)image:stride*rows;
    return (uint64_t)(depth>0?depth-1:0)*plane+(rows-1)*stride+last;
}
