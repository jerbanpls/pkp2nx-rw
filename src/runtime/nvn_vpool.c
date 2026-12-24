/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "nvn_priv.h"
#include "o2n/gfx.h"
#include "o2n/log.h"
#include "o2n/nvn_vmap.h"

/* The result of what cannot be done. */
static const Result k_fail = MAKERESULT(Module_Libnx, LibnxError_BadInput);

/* A log line at its first use only, by place. */
#define ONCE_AT(level, ...) \
    do { static bool once_ = false; if (!once_) { once_ = true; level(__VA_ARGS__); } } while (0)
#define ONCE_INFO(...) ONCE_AT(O2N_INFO, __VA_ARGS__)
#define ONCE(...) ONCE_AT(O2N_ERR, __VA_ARGS__)

#define AS_OFFSET ((sizeof(DkDeviceMaker) + _Alignof(NvAddressSpace) - 1u) & ~(_Alignof(NvAddressSpace) - 1u))
#define LAYOUT_KIND 37u
#define IMAGE_IOVA 64u

_Static_assert(sizeof(DkImageLayout) >= 64u && sizeof(DkImage) >= IMAGE_IOVA + 8u, "deko3d image");

#define KIND_PITCH 0x00u
#define KIND_GENERIC 0xfeu
#define VP_WINDOW (2ull << 20)
#define XIMG_DEPTH_N 6
#define XIMG_MAPS (1 + XIMG_DEPTH_N)
#define KIND_LOG_N 128

enum {
    XR_GENERIC = 0,
    XR_DEPTH = 1,
    XR_N = 2
};

typedef struct {
    O2nVmapRun r;
    NvMap map;
    bool xmap[XR_N];
    bool pending;
} VpRun;

struct NvnVPool {
    uint64_t span;
    bool sparse;
    uint64_t xgpu[XR_N];
    VpRun *run;
    uint32_t n;
    uint32_t cap;
    uint32_t textures;
    uint32_t rekinded;
    uint8_t *dkind;
};

struct NvnXImg {
    NvMap map;
    uint32_t handle;
    bool own;
    uint64_t size;
    uint64_t generic;
    uint64_t depth[XIMG_DEPTH_N];
    uint8_t depth_kind[XIMG_DEPTH_N];
    bool gpu_cached;
};

uint8_t g_nvn_vp_mode;
uint8_t g_nvn_vp_rekind;
uint8_t g_nvn_ximg_test;
uint8_t g_nvn_ximg_offpage;

static const char *const k_xr_name[XR_N] = {"block-linear", "depth"};
/* deko3d's GPU address space, once dev_as has looked for it. */
static bool g_as_checked;
static NvAddressSpace *g_as;
static DkMemBlock g_carrier; /* what images in virtual memory are made on */
static uint32_t g_deferred;
static uint64_t g_requests; /* for MapVirtual */
static uint32_t g_ximg_made;
static uint32_t g_ximg_depth;
static uint32_t g_ximg_kinds2;

static struct {
    uint64_t gpu;
    uint64_t lo;
    uint64_t n;
    uint64_t off;
    uint64_t size;
    uint64_t submits;
    uint32_t slot;
    uint8_t kind;
} g_kind_log[KIND_LOG_N];
static uint32_t g_kind_log_n;

static uint64_t align_up(uint64_t v, uint64_t a) {
    return (v + a - 1u) & ~(a - 1u);
}

static NvAddressSpace *dev_as(void) {
    if (g_as_checked)
        return g_as;
    if (!g_nvn.dev)
        return NULL;
    g_as_checked = true;
    NvAddressSpace *as = (NvAddressSpace *)((uint8_t *)g_nvn.dev + AS_OFFSET);
    nvioctl_va_region reg[2] = {0};
    if (!as->has_init || as->page_size != O2N_VMAP_PAGE || as->fd == UINT32_MAX ||
        R_FAILED(nvioctlNvhostAsGpu_GetVARegions(as->fd, reg))) {
        O2N_ERR("NVN: the GPU address space cannot be found in deko3d where version 0.5.0 has it "
                "(init %d, page 0x%x); virtual memory pools go without a GPU range",
                (int)as->has_init, (unsigned)as->page_size);
        return NULL;
    }
    ONCE_INFO("NVN: virtual memory pools get their ranges from the GPU address space: 0x%lx pages "
              "of 0x%x at 0x%lx, 0x%lx pages of 0x%x at 0x%lx",
              (unsigned long)reg[0].pages, (unsigned)reg[0].page_size, (unsigned long)reg[0].offset,
              (unsigned long)reg[1].pages, (unsigned)reg[1].page_size, (unsigned long)reg[1].offset);
    g_as = as;
    return as;
}

static void idle_queues(void) {
    for (uint32_t i = 0; i < NVN_MAX_QUEUES; i++) {
        if (g_nvn.queues[i].q)
            dkQueueWaitIdle(g_nvn.queues[i].q);
    }
}

static void dkind_note(struct NvnVPool *vp, uint64_t lo, uint64_t hi, uint8_t kind) {
    const uint64_t n = vp->span / O2N_VMAP_PAGE;
    if (!vp->dkind && kind) /* a byte a page, from the first depth texture on */
        vp->dkind = calloc(n, 1);
    if (!vp->dkind)
        return;
    uint64_t a = kind ? align_up(lo, O2N_VMAP_PAGE) / O2N_VMAP_PAGE : lo / O2N_VMAP_PAGE;
    uint64_t b = kind ? hi / O2N_VMAP_PAGE : align_up(hi, O2N_VMAP_PAGE) / O2N_VMAP_PAGE;
    if (b > n)
        b = n;
    for (uint64_t p = a; p < b; p++)
        vp->dkind[p] = kind;
}

static void unmap_at(uint64_t gpu) {
    Result rc = nvAddressSpaceUnmap(g_as, gpu);
    if (R_FAILED(rc))
        O2N_ERR("NVN: the GPU pages at 0x%lx could not be unmapped: 0x%x", (unsigned long)gpu, rc);
}

static void run_unmap(NvnPoolHost *v, struct NvnVPool *vp, uint32_t i) {
    VpRun *e = &vp->run[i];
    dkind_note(vp, e->r.voff, e->r.voff + e->r.size, 0u);
    if (e->pending) {
        vp->run[i] = vp->run[--vp->n];
        __atomic_fetch_sub(&v->vpend, 1u, __ATOMIC_RELEASE);
        __atomic_fetch_sub(&g_nvn_vp_runs, 1u, __ATOMIC_RELAXED);
        return;
    }
    if (g_as) {
        unmap_at(v->gpu + e->r.voff);
        for (int x = 0; x < XR_N; x++) {
            if (e->xmap[x])
                unmap_at(vp->xgpu[x] + e->r.voff);
        }
    }
    nvMapClose(&e->map);
    vp->run[i] = vp->run[--vp->n];
    __atomic_fetch_sub(&g_nvn_vp_runs, 1u, __ATOMIC_RELAXED);
}

static void xmap_run(uint32_t vslot, NvnPoolHost *v, struct NvnVPool *vp, VpRun *e, int x) {
    Result res = nvAddressSpaceMapFixed(g_as, nvMapGetHandle(&e->map),
                                        !o2n_nvn_pool_gpu_uncached(v->flags),
                                        NvKind_Generic_16BX2,
                                        vp->xgpu[x] + e->r.voff);
    e->xmap[x] = R_SUCCEEDED(res);
    if (R_FAILED(res)) {
        O2N_ERR("NVN: virtual memory pool %u: 0x%lx bytes are missing from its %s range, as "
                "mapping gave 0x%x",
                vslot, (unsigned long)e->r.size, k_xr_name[x], res);
    }
}

static bool run_room(struct NvnVPool *vp) {
    if (vp->n < vp->cap)
        return true;
    uint32_t cap = vp->cap ? vp->cap * 2u : 8u;
    VpRun *nr = realloc(vp->run, (size_t)cap * sizeof(*nr));
    if (!nr)
        return false;
    vp->run = nr;
    vp->cap = cap;
    return true;
}

static uint32_t run_pending(NvnPoolHost *v, struct NvnVPool *vp, const O2nVmapRun *r) {
    if (!run_room(vp))
        return k_fail;
    vp->run[vp->n++] = (VpRun){.r = *r, .pending = true};
    __atomic_fetch_add(&v->vpend, 1u, __ATOMIC_RELEASE);
    __atomic_fetch_add(&g_nvn_vp_runs, 1u, __ATOMIC_RELAXED);
    return 0u;
}

static uint32_t run_map(uint32_t vslot, NvnPoolHost *v, struct NvnVPool *vp, const O2nVmapRun *r) {
    NvAddressSpace *as = dev_as();
    if (as && r->size > 0xFFFF0000ull) { /* its size is 32 bits, in whole pages */
        ONCE("NVN: virtual memory pool %u: 0x%lx bytes in one mapping are more than an nvmap "
             "handle can hold; not done",
             vslot, (unsigned long)r->size);
        as = NULL;
    }
    if (!as)
        return k_fail;
    if (!run_room(vp))
        return k_fail;
    NvnPoolHost *p = &g_nvn.pools[r->pslot - 1u];
    uint8_t *cpu = p->cpu + r->poff;
    uint32_t crc = o2n_nvn_commit(p, r->pslot, (uint64_t)(uintptr_t)cpu, r->size);
    if (crc != 0u)
        return crc;
    armDCacheFlush(cpu, r->size); /* the GPU reads it past the CPU's cache */

    VpRun *e = &vp->run[vp->n]; /* it counts once vp->n does */
    *e = (VpRun){.r = *r};
    Result rc = nvMapCreate(&e->map, cpu, (u32)r->size, (u32)O2N_VMAP_PAGE,
                            NvKind_Pitch, o2n_nvn_pool_cpu_cached(p->flags));
    if (R_FAILED(rc)) {
        O2N_ERR("NVN: virtual memory pool %u: nvmap gave no handle for 0x%lx bytes of pool %u: "
                "0x%x",
                vslot, (unsigned long)r->size, r->pslot, rc);
        return k_fail;
    }
    rc = nvAddressSpaceMapFixed(as, nvMapGetHandle(&e->map),
                                !o2n_nvn_pool_gpu_uncached(v->flags),
                                NvKind_Pitch, v->gpu + r->voff);
    if (R_FAILED(rc)) {
        O2N_ERR("NVN: virtual memory pool %u: could not map 0x%lx bytes of pool %u to GPU 0x%lx: "
                "0x%x",
                vslot, (unsigned long)r->size, r->pslot, (unsigned long)(v->gpu + r->voff), rc);
        nvMapClose(&e->map); /* e does not count yet */
        return k_fail;
    }
    /* The ranges with other page kinds that images have asked for. */
    for (int x = 0; x < XR_N; x++) {
        if (vp->xgpu[x] != 0u)
            xmap_run(vslot, v, vp, e, x);
    }
    dkind_note(vp, r->voff, r->voff + r->size, 0u);
    vp->n++;
    __atomic_fetch_add(&g_nvn_vp_runs, 1u, __ATOMIC_RELAXED);
    return 0u;
}

static void cut(uint32_t vslot, NvnPoolHost *v, struct NvnVPool *vp, uint64_t lo, uint64_t hi) {
    __atomic_fetch_add(&v->vpend, 1u, __ATOMIC_ACQ_REL);
    __atomic_fetch_add(&g_nvn_vp_runs, 1u, __ATOMIC_RELAXED);
    bool idled = false;
    uint32_t i = 0;
    while (i < vp->n) {
        const VpRun *at = &vp->run[i];
        const bool pending = at->pending;
        if (!o2n_vmap_overlaps(&at->r, lo, hi)) {
            i++;
            continue;
        }
        O2nVmapRun rest[2];
        const uint32_t nrest = o2n_vmap_cut(&at->r, lo, hi, rest);
        /* What is mapped again is gone for a moment: the GPU must not run. */
        if (nrest && !pending && !idled) {
            idle_queues();
            idled = true;
        }
        run_unmap(v, vp, i); /* the last run takes its place, so i stays */
        for (uint32_t j = 0; j < nrest; j++) {
            if (pending) {
                (void)run_pending(v, vp, &rest[j]);
            } else if (run_map(vslot, v, vp, &rest[j]) != 0u) {
                O2N_ERR("NVN: virtual memory pool %u: a smaller request cut into a mapping, and "
                        "what was left of it, 0x%lx bytes at 0x%lx, could not be put back",
                        vslot, (unsigned long)rest[j].size, (unsigned long)rest[j].voff);
            }
        }
    }
    __atomic_fetch_sub(&g_nvn_vp_runs, 1u, __ATOMIC_RELAXED);
    __atomic_fetch_sub(&v->vpend, 1u, __ATOMIC_RELEASE);
}

static void note_request(uint32_t vslot, const NvnVmapReq *q) {
    const uint64_t k = ++g_requests;
    const bool tell = k <= 16u || (k & (k - 1u)) == 0u;
    if (!tell)
        return;
    if (q->pslot != 0u) {
        O2N_INFO("NVN: MapVirtual, time %lu: pool %u shows at 0x%lx..0x%lx what pool %u has at "
                 "0x%lx (class 0x%x)",
                 (unsigned long)k, vslot, (unsigned long)q->voff,
                 (unsigned long)(q->voff + q->size), q->pslot,
                 (unsigned long)q->poff, (unsigned)q->storage_class);
    } else {
        O2N_INFO("NVN: MapVirtual %lu: pool %u + 0x%lx..0x%lx unmapped",
                 (unsigned long)k, vslot, (unsigned long)q->voff,
                 (unsigned long)(q->voff + q->size));
    }
}

static NvnPoolHost *phys_pool(uint32_t vslot, uint32_t pslot) {
    if (pslot >= 1u && pslot <= NVN_MAX_POOLS && pslot != vslot) {
        NvnPoolHost *p = &g_nvn.pools[pslot - 1u];
        if (p->used && p->cpu && ((uintptr_t)p->cpu & 0xFFFu) == 0u &&
            !(p->flags & NVN_POOL_VIRTUAL))
            return p;
        ONCE("NVN: MapVirtual: pool %u asks for memory of pool %u, but that is not a physical pool "
             "or is empty (flags 0x%x)",
             vslot, pslot, p->flags);
        return NULL;
    }
    ONCE("NVN: MapVirtual: pool %u asks for memory of pool %u, but that is not a physical pool or "
         "is empty (flags 0x%x)",
         vslot, pslot, 0u);
    return NULL;
}

static uint32_t alias_req(uint32_t vslot, NvnPoolHost *v, const NvnVmapReq *q) {
    if (!q->pslot)
        return 0u;
    if (q->pslot == v->alias && (q->poff - q->voff) == (int64_t)v->alias_off)
        return 0u;
    ONCE("NVN: virtual memory pool %u already stands for pool %u + 0x%lx; to move it to pool %u + "
         "0x%lx at 0x%lx takes GPU page mapping, which is off; not done",
         vslot, v->alias, (unsigned long)v->alias_off, q->pslot,
         (unsigned long)q->poff, (unsigned long)q->voff);
    return k_fail;
}

static uint32_t alias_first(uint32_t vslot, NvnPoolHost *v, const NvnVmapReq *q, uint32_t n) {
    const NvnVmapReq *f = NULL;
    for (uint32_t i = 0; i < n; i++) {
        if (q[i].pslot) {
            f = &q[i];
            break;
        }
    }
    if (!f)
        return 0u;
    NvnPoolHost *p = phys_pool(vslot, f->pslot);
    if (!p)
        return k_fail;
    if (f->voff != 0 || f->size != v->size || f->poff < 0 ||
        (uint64_t)f->poff + f->size > p->size || ((uint64_t)f->poff & 0xFFFu) != 0u) {
        ONCE("NVN: virtual memory pool %u: GPU page mapping is off, so memory can only be given to "
             "all of it at once, and this mapping has 0x%lx bytes at 0x%lx; not done",
             vslot, (unsigned long)f->size, (unsigned long)f->voff);
        return k_fail;
    }
    /* An ordinary pool over the other one's memory from here on. The flag goes
       last: game threads look at cpu of every pool without it. */
    v->cpu = p->cpu + f->poff;
    v->alias_off = (uint64_t)f->poff;
    v->alias = f->pslot;
    v->flags &= ~NVN_POOL_VIRTUAL;
    O2N_INFO("NVN: virtual memory pool %u now stands for memory pool %u + 0x%lx (GPU page mapping "
             "is off, so this cannot be changed later)",
             vslot, f->pslot, (unsigned long)f->poff);
    for (uint32_t i = 0; i < n; i++) {
        if (alias_req(vslot, v, &q[i]) != 0u)
            return k_fail;
    }
    return 0u;
}

static uint32_t ensure_runs(uint32_t slot, NvnPoolHost *v, struct NvnVPool *vp,
                            uint64_t off, uint64_t size) {
    uint64_t step = size ? size : 1u;
    uint64_t end = (step > vp->span - off) ? vp->span : (off + step);
    uint64_t lo = off & ~(VP_WINDOW - 1u);
    uint64_t hi = align_up(end, VP_WINDOW);
    if (hi > vp->span)
        hi = vp->span;
    uint32_t i = 0;
    while (i < vp->n) {
        const VpRun *at = &vp->run[i];
        if (!at->pending || !o2n_vmap_overlaps(&at->r, lo, hi)) {
            i++;
            continue;
        }
        const O2nVmapRun r = at->r;
        run_unmap(v, vp, i); /* another run is at i now */
        /* The part in [lo, hi) is mapped, the rest waits on. */
        const uint64_t r_end = r.voff + r.size;
        const uint64_t from = r.voff > lo ? r.voff : lo, to = r_end < hi ? r_end : hi;
        O2nVmapRun rest[2], now = r;
        const uint32_t nrest = o2n_vmap_cut(&r, from, to, rest);
        for (uint32_t j = 0; j < nrest; j++)
            (void)run_pending(v, vp, &rest[j]);
        now.size = to - from;
        now.voff = from;
        now.poff += from - r.voff;
        const uint32_t rc = run_map(slot, v, vp, &now);
        if (rc != 0u) {
            (void)run_pending(v, vp, &now); /* tried again at the next use */
            return rc;
        }
    }
    return 0u;
}

static bool carrier(void) {
    if (!g_carrier) {
        DkMemBlockMaker maker;
        dkMemBlockMakerDefaults(&maker, g_nvn.dev, (uint32_t)O2N_VMAP_PAGE);
        maker.flags = DkMemBlockFlags_Image | DkMemBlockFlags_GpuCached |
                      DkMemBlockFlags_CpuUncached;
        g_carrier = o2n_nvn_memblock(&maker);
        if (!g_carrier)
            ONCE("NVN: textures in virtual memory pools need a small block of deko3d's to be made "
                 "on, and there is no memory for it");
    }
    return g_carrier != NULL;
}

static bool xrange(uint32_t slot, NvnPoolHost *h, struct NvnVPool *vp, int x) {
    static uint32_t logged = 0;
    if (vp->xgpu[x])
        return true;
    if (!g_as)
        return false;
    iova_t iova = 0;
    Result rc = nvAddressSpaceAlloc(g_as, true, vp->span, &iova);
    if (R_FAILED(rc)) {
        Result rc2 = nvAddressSpaceAlloc(g_as, false, vp->span, &iova);
        if (R_FAILED(rc2)) {
            ONCE("NVN: virtual memory pool %u: could not reserve a %s range of 0x%lx bytes (0x%x)",
                 slot, k_xr_name[x], (unsigned long)vp->span, rc);
            return false;
        }
    }
    vp->xgpu[x] = iova;
    for (uint32_t i = 0; i < vp->n; i++) {
        if (!vp->run[i].pending)
            xmap_run(slot, h, vp, &vp->run[i], x);
    }
    if (logged++ < 8u) {
        O2N_INFO("NVN: virtual memory pool %u: its pages show a second time in the %s range "
                 "0x%lx..0x%lx, for %s textures",
                 slot, k_xr_name[x], (unsigned long)iova,
                 (unsigned long)(iova + vp->span), k_xr_name[x]);
    }
    return true;
}

static bool xcovered(const struct NvnVPool *vp, uint64_t lo, uint64_t hi, int x) {
    bool any = false;
    for (uint32_t i = 0; i < vp->n; i++) {
        if (!o2n_vmap_overlaps(&vp->run[i].r, lo, hi))
            continue;
        if (vp->run[i].pending || !vp->run[i].xmap[x])
            return false;
        any = true;
    }
    return any;
}

static bool rekind(uint32_t slot, struct NvnVPool *vp, uint64_t off, uint64_t size, uint32_t kind) {
    uint64_t lo = off;
    uint64_t hi = align_up(off + size, O2N_VMAP_PAGE);
    if (!xcovered(vp, lo, hi, XR_DEPTH))
        return false;
    for (uint32_t i = 0; i < vp->n; i++) {
        const O2nVmapRun *r = &vp->run[i].r;
        if (vp->run[i].pending || !o2n_vmap_overlaps(r, lo, hi))
            continue;
        uint64_t a = lo > r->voff ? lo : r->voff;
        uint64_t b = hi < r->voff + r->size ? hi : r->voff + r->size;
        Result rc = nvAddressSpaceModify(g_as, vp->xgpu[XR_DEPTH] + r->voff,
                                         a - r->voff, b - a, (NvKind)kind);
        if (R_FAILED(rc)) {
            O2N_ERR("NVN: virtual memory pool %u: could not set the kind of 0x%lx bytes at 0x%lx "
                    "to 0x%x: 0x%x",
                    slot, (unsigned long)(b - a), (unsigned long)a, kind, rc);
            dkind_note(vp, a, b, 0u);
            return false;
        }
        dkind_note(vp, a, b, (uint8_t)kind);
    }
    if (!vp->rekinded++) {
        O2N_INFO("NVN: virtual memory pool %u: in the depth range, 0x%lx..0x%lx now has the page "
                 "kind of its depth texture, 0x%x",
                 slot, (unsigned long)lo, (unsigned long)hi, kind);
    }
    return true;
}

static uint64_t tex_gpu(uint32_t slot, NvnPoolHost *h, struct NvnVPool *vp,
                        uint64_t off, uint64_t size, uint32_t kind, bool *failed) {
    *failed = false;
    if (kind == KIND_PITCH)
        return h->gpu + off;
    uint64_t lo = off;
    uint64_t hi = off + (size ? size : 1u);
    if (kind != KIND_GENERIC) {
        uint64_t phi = align_up(off + size, O2N_VMAP_PAGE);
        const char *why = NULL;
        if (g_nvn_vp_rekind == 2u)
            why = "it failed in the self-test at boot";
        else if ((off & (O2N_VMAP_PAGE - 1u)) != 0u)
            why = "its start is not the start of a page";
        else if (!xrange(slot, h, vp, XR_DEPTH))
            why = "the pool has no depth range";
        else if (!xcovered(vp, off, phi, XR_DEPTH))
            why = "its pages are not mapped (yet)";
        if (!why && rekind(slot, vp, off, size, kind))
            return vp->xgpu[XR_DEPTH] + off;
        *failed = true;
        ONCE("NVN: a depth texture wants page kind 0x%x in virtual memory pool %u but has to do "
             "with generic pages (%s): to render depth there makes the GPU fault",
             kind, slot, why ? why : "changing the pages' kind failed");
    }
    if (xrange(slot, h, vp, XR_GENERIC) && xcovered(vp, lo, hi, XR_GENERIC))
        return vp->xgpu[XR_GENERIC] + off;
    *failed = true;
    ONCE("NVN: virtual memory pool %u has no generic pages for a tiled texture: it reads the "
         "pool's linear pages, so its texels are in the wrong order", slot);
    return h->gpu + off;
}

static bool carrier_image(DkImage *img, const DkImageLayout *l, uint8_t *kind) {
    if (!carrier())
        return false;
    *kind = *((const uint8_t *)l + LAYOUT_KIND);
    uint32_t align = dkImageLayoutGetAlignment(l);
    bool special = (*kind != KIND_PITCH && *kind != KIND_GENERIC);
    bool sane = special ? (align == O2N_VMAP_PAGE)
                        : (*kind == KIND_PITCH ? (align <= 128u) : (align == 512u));
    if (!sane) {
        ONCE("NVN: this deko3d is not 0.5.0 by the way it lays out images (kind byte 0x%x, "
             "alignment 0x%x); no textures are made in virtual memory pools or in image mappings "
             "of ours",
             *kind, align);
        return false;
    }
    DkImageLayout l2 = *l;
    if (special)
        *((uint8_t *)&l2 + LAYOUT_KIND) = KIND_GENERIC;
    uint32_t err0 = o2n_nvn_dk_errors();
    dkImageInitialize(img, &l2, g_carrier, 0u);
    uint64_t iova = *(const uint64_t *)((const uint8_t *)img + IMAGE_IOVA);
    if (o2n_nvn_dk_errors() != err0 || iova == 0u || iova != dkImageGetGpuAddr(img)) {
        ONCE("NVN: this deko3d is not 0.5.0 by its image structure (address 0x%lx); no textures "
             "are made in virtual memory pools or in image mappings of ours",
             (unsigned long)iova);
        return false;
    }
    return true;
}

static bool carrier_place(DkImage *img, uint64_t gpu, uint8_t kind) {
    *(uint64_t *)((uint8_t *)img + IMAGE_IOVA) = gpu;
    *((uint8_t *)img + LAYOUT_KIND) = kind;
    return dkImageGetGpuAddr(img) == gpu;
}

static uint32_t block_nvmap_handle(DkMemBlock mb, const void *cpu, uint64_t size) {
    if (!mb)
        return 0u;
    const NvMap *m = (const NvMap *)((const uint8_t *)mb + sizeof(void *));
    return (m->has_init && m->size == size && m->cpu_addr == cpu) ? m->handle : 0u;
}

static uint64_t ximg_gpu(const struct NvnXImg *x, int i) {
    return i == 0 ? x->generic : x->depth[i - 1];
}

static void kind_note(uint32_t slot, uint64_t gpu, uint64_t lo, uint64_t n,
                      uint64_t off, uint64_t size, uint8_t kind) {
    uint32_t k = g_kind_log_n++ % KIND_LOG_N;
    g_kind_log[k].gpu = gpu;
    g_kind_log[k].lo = lo;
    g_kind_log[k].n = n;
    g_kind_log[k].off = off;
    g_kind_log[k].size = size;
    g_kind_log[k].submits = o2n_nvn_submits_all();
    g_kind_log[k].slot = slot;
    g_kind_log[k].kind = kind;
}

void o2n_nvn_vpool_device_reset(void) {
    if (g_carrier) {
        dkMemBlockDestroy(g_carrier);
        g_carrier = NULL;
    }
    g_as = NULL;
    g_as_checked = false;
}

uint32_t o2n_nvn_vpool_reserve(uint32_t slot) {
    NvnPoolHost *h = &g_nvn.pools[slot - 1u];
    if (g_nvn_vp_mode == 2u) {
        ONCE_INFO("NVN: virtual memory pool %u stays without a GPU range, as GPU page mapping "
                  "failed in the self-test at boot: it is usable once one physical pool fills all "
                  "of it", slot);
        return k_fail;
    }
    NvAddressSpace *as = dev_as();
    if (!as || !h->size || h->size > (64ull << 30)) {
        __atomic_store_n(&h->state, 2u, __ATOMIC_RELEASE);
        return k_fail;
    }
    struct NvnVPool *vp = calloc(1, sizeof(*vp));
    if (!vp) {
        __atomic_store_n(&h->state, 2u, __ATOMIC_RELEASE);
        return k_fail;
    }
    vp->span = align_up(h->size, O2N_VMAP_PAGE);
    iova_t iova = 0;
    Result s_rc = nvAddressSpaceAlloc(as, true, vp->span, &iova);
    vp->sparse = R_SUCCEEDED(s_rc);
    if (!vp->sparse) {
        Result p_rc = nvAddressSpaceAlloc(as, false, vp->span, &iova);
        if (R_FAILED(p_rc)) {
            O2N_ERR("NVN: virtual memory pool %u: could not reserve 0x%lx bytes of GPU addresses "
                    "(sparse 0x%x, plain 0x%x)",
                    slot, (unsigned long)vp->span, s_rc, p_rc);
            free(vp);
            __atomic_store_n(&h->state, 2u, __ATOMIC_RELEASE);
            return k_fail;
        }
        O2N_ERR("NVN: virtual memory pool %u: the driver gives no sparse GPU range (0x%x), so it "
                "has a plain one, where the GPU faults on any page without memory",
                slot, s_rc);
    }
    h->vp = vp;
    h->mb = NULL;
    h->gpu = iova;
    o2n_nvn_gpu_span_add(slot, iova, h->size, 0u);
    __atomic_store_n(&h->state, 1u, __ATOMIC_RELEASE);
    O2N_INFO("NVN: virtual memory pool %u: has the GPU addresses 0x%lx..0x%lx (%s), to be filled "
             "by MapVirtual",
             slot, (unsigned long)iova, (unsigned long)(iova + vp->span),
             vp->sparse ? "sparse" : "plain");
    return 0u;
}

/* One request for the virtual pool v: what is mapped there goes, and pages of
   a physical pool take its place, unless it only unmaps. */
static uint32_t vmap_one(uint32_t slot, NvnPoolHost *v, struct NvnVPool *vp,
                         const NvnVmapReq *q) {
    bool known = true;
    if (q->pslot)
        (void)o2n_vmap_kind(q->storage_class, &known);
    note_request(slot, q);
    NvnPoolHost *p = q->pslot ? phys_pool(slot, q->pslot) : NULL;
    if (q->pslot && !p)
        return k_fail;
    const uint32_t why = o2n_vmap_check(q->voff, q->size, v->size,
                                        p != NULL, q->poff, p ? p->size : 0u);
    if (why != 0u) {
        ONCE("NVN: MapVirtual, pool %u: a mapping of 0x%lx bytes at 0x%lx (out of pool %u + 0x%lx) "
             "is %s and is not made",
             slot, (unsigned long)q->size, (unsigned long)q->voff,
             q->pslot, (unsigned long)q->poff, o2n_vmap_why(why));
        return k_fail;
    }
    if (!known)
        ONCE_INFO("NVN: MapVirtual storage class 0x%x is not one the Switch 2 driver gives out; "
                  "its pages are mapped like any others, as textures need them",
                  (unsigned)q->storage_class);
    if (vp->rekinded)
        ONCE_INFO("NVN: virtual memory pool %u gets new memory under depth textures whose pages "
                  "had their own kind; in the depth range the new pages have the generic one",
                  slot);

    const uint64_t lo = (uint64_t)q->voff, hi = lo + q->size;
    cut(slot, v, vp, lo, hi);
    if (!p)
        return 0u;
    const O2nVmapRun r = {.voff = lo, .size = q->size, .poff = (uint64_t)q->poff,
                          .pslot = q->pslot, .kind = KIND_PITCH};
    /* Of a pool one side cannot access, pages without memory yet wait for
       their first use, unless the game has the range's address. */
    const uint32_t one_sided = NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_NO_ACCESS;
    uint64_t without = 0;
    if (g_nvn_gb_test != 2u && __atomic_load_n(&v->vraw, __ATOMIC_ACQUIRE) == 0u &&
        (p->flags & one_sided) != 0u)
        without = o2n_nvn_uncommitted((uint64_t)(uintptr_t)(p->cpu + r.poff), r.size);
    if (without == 0u)
        return run_map(slot, v, vp, &r);
    const uint32_t rc = run_pending(v, vp, &r);
    if (rc == 0u && g_deferred++ < 8u)
        O2N_INFO("NVN: virtual memory pool %u + 0x%lx..0x%lx: of pool %u only the pages under "
                 "textures and buffers get mapped, which saves %lu MiB",
                 slot, (unsigned long)lo, (unsigned long)hi, q->pslot,
                 (unsigned long)(without >> 20));
    return rc;
}

uint32_t o2n_nvn_vmap(uint32_t slot, const NvnVmapReq *q, uint32_t n) {
    NvnPoolHost *v = &g_nvn.pools[slot - 1u];
    struct NvnVPool *vp = v->vp;
    const bool alias = v->alias != 0u;
    if (!alias && !vp) {
        if (g_nvn_vp_mode == 2u && __atomic_load_n(&v->state, __ATOMIC_ACQUIRE) == 0u)
            return alias_first(slot, v, q, n);
        ONCE("NVN: MapVirtual into pool %u is refused: it has no GPU range", slot);
        return k_fail;
    }
    uint32_t rc = 0u;
    for (const NvnVmapReq *end = q + n; q < end && rc == 0u; q++) {
        if (alias) {
            note_request(slot, q);
            rc = alias_req(slot, v, q);
        } else {
            rc = vmap_one(slot, v, vp, q);
        }
    }
    return rc;
}
void o2n_nvn_vpool_destroy(uint32_t slot) {
    NvnPoolHost *h = &g_nvn.pools[slot - 1u];
    bool idled = false;
    if (__atomic_load_n(&g_nvn_vp_runs, __ATOMIC_RELAXED) != 0u) {
        uint32_t top = nvn_pools_top();
        for (uint32_t s = 1u; s <= top; s++) {
            NvnPoolHost *vh = &g_nvn.pools[s - 1u];
            struct NvnVPool *vvp = vh->vp;
            if (!vvp)
                continue;
            for (uint32_t i = 0; i < vvp->n;) {
                if (vvp->run[i].r.pslot != slot) {
                    i++;
                    continue;
                }
                if (!idled) { /* once: a pool can have thousands of runs */
                    idle_queues();
                    idled = true;
                    O2N_INFO("NVN: the game finalized memory pool %u, but virtual memory pool %u "
                             "still shows its pages; these mappings are removed",
                             slot, s);
                }
                run_unmap(vh, vvp, i);
            }
        }
    }
    struct NvnVPool *vp = h->vp;
    if (vp) {
        if (vp->n > 0u && !idled)
            idle_queues();
        while (vp->n > 0u)
            run_unmap(h, vp, vp->n - 1u);
        if (g_as) {
            Result rc = nvAddressSpaceFree(g_as, h->gpu, vp->span);
            if (R_FAILED(rc))
                O2N_ERR("NVN: virtual memory pool %u: could not free its GPU addresses: 0x%x",
                        slot, rc);
            for (int x = 0; x < XR_N; x++) {
                if (!vp->xgpu[x])
                    continue;
                rc = nvAddressSpaceFree(g_as, vp->xgpu[x], vp->span);
                if (R_FAILED(rc)) {
                    O2N_ERR("NVN: virtual memory pool %u: could not free its %s range: 0x%x",
                            slot, k_xr_name[x], rc);
                }
            }
        }
        h->vp = NULL;
        free(vp->dkind);
        free(vp->run);
        free(vp);
    }
    if (h->alias) { /* a virtual pool without memory again */
        h->flags |= NVN_POOL_VIRTUAL;
        h->cpu = NULL;
        h->alias_off = 0u;
        h->alias = 0u;
    }
}

uint32_t o2n_nvn_vpool_ensure(uint32_t slot, uint64_t off, uint64_t size) {
    NvnPoolHost *v = &g_nvn.pools[slot - 1u];
    uint64_t span_len = size ? size : 1u;
    uint64_t w0 = off / VP_WINDOW;
    uint64_t w1 = (off + span_len - 1u) / VP_WINDOW;
    for (uint64_t w = w0; w <= w1 && w < 128u; w++)
        v->vwin[w / 64u] |= 1ull << (w % 64u);
    if (size > v->vbig)
        v->vbig = size;

    struct NvnVPool *vp = v->vp;
    if (!vp || __atomic_load_n(&v->vpend, __ATOMIC_ACQUIRE) == 0u || off >= vp->span)
        return 0u;
    __atomic_fetch_add(&v->vpend, 1u, __ATOMIC_ACQ_REL);
    __atomic_fetch_add(&g_nvn_vp_runs, 1u, __ATOMIC_RELAXED);
    uint32_t rc = ensure_runs(slot, v, vp, off, size);
    __atomic_fetch_sub(&g_nvn_vp_runs, 1u, __ATOMIC_RELAXED);
    __atomic_fetch_sub(&v->vpend, 1u, __ATOMIC_RELEASE);
    return rc;
}

bool o2n_nvn_vtex_kind_kept(const DkImageLayout *l, uint32_t slot, uint64_t off) {
    if (slot < 1u || slot > NVN_MAX_POOLS)
        return false;
    struct NvnVPool *vp = g_nvn.pools[slot - 1u].vp;
    if (!vp || !vp->dkind || !vp->xgpu[XR_DEPTH])
        return false;
    uint8_t kind = *((const uint8_t *)l + LAYOUT_KIND);
    if (kind == KIND_PITCH || kind == KIND_GENERIC)
        return false;
    if ((off & (O2N_VMAP_PAGE - 1u)) != 0u)
        return false;
    uint64_t size = dkImageLayoutGetSize(l);
    if (!size || off >= vp->span || size > vp->span - off)
        return false;
    uint64_t hi = align_up(off + size, O2N_VMAP_PAGE);
    if (!xcovered(vp, off, hi, XR_DEPTH))
        return false;
    for (uint64_t p = off / O2N_VMAP_PAGE; p < hi / O2N_VMAP_PAGE; p++) {
        if (vp->dkind[p] != kind)
            return false;
    }
    return true;
}

bool o2n_nvn_vtex(DkImage *img, const DkImageLayout *l, uint32_t slot, uint64_t off) {
    NvnPoolHost *h = &g_nvn.pools[slot - 1u];
    struct NvnVPool *vp = h->vp;
    uint8_t kind = 0u;
    if (!vp || !carrier_image(img, l, &kind))
        return false;
    __atomic_store_n(&h->vraw, 1u, __ATOMIC_RELEASE);
    uint64_t size = dkImageLayoutGetSize(l);
    (void)o2n_nvn_vpool_ensure(slot, off, size);
    bool failed = false;
    uint64_t gpu = tex_gpu(slot, h, vp, off, size, kind, &failed);
    if (failed && g_nvn_vp_rekind == 3u)
        return false;
    if (!carrier_place(img, gpu, kind))
        return false;
    static uint32_t logged = 0;
    if (!vp->textures++ && logged < 8u) {
        logged++;
        O2N_INFO("NVN: virtual memory pool %u: its first texture (+ 0x%lx, 0x%lx bytes, page kind "
                 "0x%x) has its image at an address of the pool's GPU range",
                 slot, (unsigned long)off, (unsigned long)size, kind);
    }
    return true;
}

struct NvnXImg *o2n_nvn_ximg_create(uint32_t slot, DkMemBlock mb, uint8_t *cpu,
                                    uint64_t size, uint32_t flags) {
    NvAddressSpace *as = dev_as();
    if (g_nvn_ximg_test == 2u) {
        ONCE("NVN: memory pool %u: draws go without its textures: deko3d made no image mappings "
             "for it, and those of the runtime failed in the self-test at boot", slot);
        return NULL;
    }
    if (!as || !cpu || !size || size > 0xFFFF0000ull)
        return NULL;
    struct NvnXImg *x = calloc(1, sizeof(*x));
    if (x == NULL)
        return NULL;
    x->gpu_cached = !o2n_nvn_pool_gpu_uncached(flags);
    x->size = size;
    x->handle = block_nvmap_handle(mb, cpu, size);
    x->own = x->handle == 0u;
    if (x->own) { /* a second handle over the same memory does as well */
        Result rc = nvMapCreate(&x->map, cpu, (u32)size, (u32)O2N_VMAP_PAGE,
                                NvKind_Pitch, o2n_nvn_pool_cpu_cached(flags));
        if (R_FAILED(rc)) {
            O2N_ERR("NVN: memory pool %u: could not get an nvmap handle to make image mappings "
                    "over 0x%lx bytes: 0x%x; draws go without its textures",
                    slot, (unsigned long)size, rc);
            free(x);
            o2n_nv_out_of_memory("an nvmap handle for image mappings");
            return NULL;
        }
        x->handle = nvMapGetHandle(&x->map);
    }
    if (g_ximg_made++ == 0u) {
        const char *on = x->own ? "a new nvmap handle (that of the block was not to be read)"
                                : "the block's nvmap handle";
        O2N_INFO("NVN: memory pool %u: the runtime makes the image mappings for its 0x%lx bytes, "
                 "the generic 16Bx2 one with the first texture that needs it, using %s",
                 slot, (unsigned long)size, on);
    }
    return x;
}

const char *o2n_nvn_ximg_find(const struct NvnXImg *x, uint64_t addr, uint64_t *off, bool near) {
    uint64_t best = UINT64_MAX;
    const char *best_name = NULL;
    if (!x) /* most pools have no image mappings; the fault report asks for all */
        return NULL;
    for (int i = 0; i < XIMG_MAPS; i++) {
        uint64_t g = ximg_gpu(x, i);
        if (!g)
            continue;
        const char *name = k_xr_name[i == 0 ? XR_GENERIC : XR_DEPTH];
        if (addr >= g && addr - g < x->size) {
            *off = addr - g;
            return name;
        }
        uint64_t d = (addr < g) ? (g - addr) : (addr - (g + x->size) + 1u);
        if (near && d < best) {
            best = d;
            best_name = name;
        }
    }
    if (best_name)
        *off = best;
    return best_name;
}

void o2n_nvn_ximg_destroy(struct NvnXImg *x) {
    if (!x)
        return;
    for (int i = 0; i < XIMG_MAPS; i++) {
        uint64_t g = ximg_gpu(x, i);
        if (g && g_as) {
            o2n_nvn_gone_note(0u, g, x->size);
            unmap_at(g);
        }
    }
    if (x->own)
        nvMapClose(&x->map);
    free(x);
}

void o2n_nvn_kind_log(uint64_t addr) {
    uint64_t page = addr & ~(uint64_t)(O2N_VMAP_PAGE - 1u);
    uint64_t now = o2n_nvn_submits_all();
    uint32_t top = g_kind_log_n < KIND_LOG_N ? g_kind_log_n : KIND_LOG_N;
    uint32_t shown = 0;
    for (uint32_t j = 0; j < top && shown < 8u; j++) {
        uint32_t k = (g_kind_log_n - 1u - j) % KIND_LOG_N;
        uint64_t rlo = g_kind_log[k].gpu + g_kind_log[k].lo;
        uint64_t rhi = rlo + g_kind_log[k].n;
        if (page < rhi && rlo < page + O2N_VMAP_PAGE) {
            O2N_ERR("NVN:   page kind 0x%x given to +0x%lx..+0x%lx of pool %u's depth mapping at 0x%lx "
                    "(its depth texture at +0x%lx, 0x%lx bytes), %lu submits before",
                    g_kind_log[k].kind,
                    (unsigned long)g_kind_log[k].lo,
                    (unsigned long)(g_kind_log[k].lo + g_kind_log[k].n),
                    g_kind_log[k].slot,
                    (unsigned long)g_kind_log[k].gpu,
                    (unsigned long)g_kind_log[k].off,
                    (unsigned long)g_kind_log[k].size,
                    (unsigned long)(now - g_kind_log[k].submits));
            shown++;
        }
    }
    if (!shown)
        O2N_ERR("NVN:   the last %u changes of page kinds did not touch that page", top);
}

bool o2n_nvn_ximg_tex(DkImage *img, const DkImageLayout *l, uint32_t slot,
                      struct NvnXImg *x, uint64_t pitch_gpu, uint64_t off) {
    uint64_t size = dkImageLayoutGetSize(l);
    uint8_t kind = 0u;
    if (!x || off >= x->size || size > x->size - off || !carrier_image(img, l, &kind))
        return false;
    uint64_t gpu = 0u;
    if (kind == KIND_PITCH) {
        gpu = off + pitch_gpu; /* linear: the pool's own mapping will do */
    } else if (kind == KIND_GENERIC) {
        if (x->generic == 0u) {
            iova_t at = 0;
            Result rc = nvAddressSpaceMap(g_as, x->handle, x->gpu_cached,
                                          NvKind_Generic_16BX2, &at);
            if (R_FAILED(rc)) {
                ONCE("NVN: memory pool %u: could not map 0x%lx bytes for tiled images: 0x%x",
                     slot, (unsigned long)x->size, rc);
                o2n_nv_out_of_memory("mapping a block for block-linear images");
                return false;
            }
            x->generic = at;
            o2n_nvn_space_note(O2N_SPACE_XGENERIC, slot, at, x->size);
        }
        gpu = off + x->generic;
    } else {
        if (g_nvn_vp_rekind == 2u) {
            ONCE("NVN: a depth texture not drawn: its page kind 0x%x cannot be set in memory pool "
                 "%u, which the test at boot showed", kind, slot);
            return false;
        }
        int d;
        for (d = 0; d < XIMG_DEPTH_N; d++) {
            if (!x->depth[d] || x->depth_kind[d] == kind)
                break;
        }
        if (d == XIMG_DEPTH_N) {
            ONCE("NVN: memory pool %u: draws go without a depth texture: its page kind 0x%x is one "
                 "more than the %d that a block can have",
                 slot, kind, XIMG_DEPTH_N);
            return false;
        }
        if (x->depth[d] == 0u) { /* this kind's first texture */
            iova_t iova = 0;
            Result rc = nvAddressSpaceMap(g_as, x->handle, x->gpu_cached,
                                          NvKind_Generic_16BX2, &iova);
            if (R_FAILED(rc)) {
                ONCE("NVN: memory pool %u: could not map 0x%lx bytes for depth images: 0x%x",
                     slot, (unsigned long)x->size, rc);
                o2n_nv_out_of_memory("mapping a block for depth images");
                return false;
            }
            x->depth[d] = iova;
            x->depth_kind[d] = kind;
            o2n_nvn_space_note(O2N_SPACE_XDEPTH, slot, iova, x->size);
            if (d == 1 && !g_ximg_kinds2++) {
                O2N_INFO("NVN: memory pool %u: one block holds depth textures of page kind 0x%x "
                         "and of 0x%x, so there is a depth mapping for each",
                         slot, x->depth_kind[0], kind);
            }
        }
        uint64_t lo = off & ~(O2N_VMAP_PAGE - 1u);
        uint64_t n = align_up(off + size - lo, O2N_VMAP_PAGE);
        if (n > x->size - lo)
            n = x->size - lo;
        if (lo != off) {
            ONCE_INFO("NVN: memory pool %u: a depth texture begins at 0x%lx, inside a 64 KiB page; "
                      "in the depth mapping its kind goes to every page it touches",
                      slot, (unsigned long)off);
        }
        Result rc = nvAddressSpaceModify(g_as, x->depth[d], lo, n, (NvKind)kind);
        if (R_FAILED(rc)) {
            ONCE("NVN: memory pool %u: could not set the kind of 0x%lx bytes at 0x%lx to 0x%x: "
                 "0x%x; draws go without the depth texture",
                 slot, (unsigned long)n, (unsigned long)lo, kind, rc);
            return false;
        }
        if (!g_ximg_depth++) {
            O2N_INFO("NVN: memory pool %u: the runtime's image mappings hold a depth texture (+ "
                     "0x%lx, page kind 0x%x)",
                     slot, (unsigned long)off, kind);
        }
        kind_note(slot, x->depth[d], lo, n, off, size, kind);
        static uint32_t kinds_noted = 0;
        if (kinds_noted < 1024u) {
            kinds_noted++;
            O2N_INFO("NVN: memory pool %u: depth mapping at 0x%lx (0x%lx bytes): +0x%lx..+0x%lx got page kind 0x%x "
                     "for a depth texture at +0x%lx (0x%lx bytes), submit %lu",
                     slot, (unsigned long)x->depth[d], (unsigned long)x->size,
                     (unsigned long)lo, (unsigned long)(lo + n), kind,
                     (unsigned long)off, (unsigned long)size,
                     (unsigned long)o2n_nvn_submits_all());
        }
        gpu = x->depth[d] + off;
    }
    return carrier_place(img, gpu, kind);
}
