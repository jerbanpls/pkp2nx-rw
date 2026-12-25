/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Virtual memory pools, and the runtime's own image mappings.
 *
 * A virtual pool is a range of GPU addresses the game fills with pages of its
 * physical pools (MapVirtual). On a Switch 2 a page brings its kind along (how
 * the GPU reads it: linear, tiled, a depth format); here the kind belongs to
 * the mapping. So a virtual pool has up to three views, each a range of its
 * size: linear, tiled, and depth, whose pages get the kind of the texture on
 * them. The first is there from the start, the others from the first texture
 * that needs them. What is mapped is a list of runs; a run is in every view.
 *
 * deko3d knows none of this. An image is made on a small block of its own (the
 * carrier) and then told its real address. The same way textures of ordinary
 * pools can be put in mappings made here (struct NvnXImg).
 *
 * All on the service thread. Game threads look at virt.pending and g_nvn_vp_runs. */

#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "nvn_priv.h"
#include "o2n/gfx.h"
#include "o2n/log.h"
#include "o2n/nvn_vmap.h"

#define UL(v) ((unsigned long)(v))
#define PAGE_REST (O2N_VMAP_PAGE - 1)

#define ONCE(...) ONCE_WITH(O2N_ERR, __VA_ARGS__)       /* something is wrong */
#define ONCE_INFO(...) ONCE_WITH(O2N_INFO, __VA_ARGS__) /* good to know */

/* The result of what cannot be done: the caller logs it, and the line here
   before it says why. */
enum { REFUSED = MAKERESULT(Module_Libnx, LibnxError_BadInput) };

/* An nvmap handle's size has 32 bits; the most in whole pages. */
#define HANDLE_MAX 0xFFFF0000ull

/* --- what is known of deko3d 0.5.0's insides ----------------------------------- */

/* dk_device.h: how a device begins. */
typedef struct {
    DkDeviceMaker maker;
    NvAddressSpace space;
} DeviceHead;

/* dk_memblock.h: how a memory block begins. */
typedef struct {
    DkDevice dev;
    NvMap map;
} BlockHead;

/* dk_image.h: ImageLayout::m_memKind, and Image::m_iova behind the layout. */
enum { LAYOUT_KIND = 37, IMAGE_IOVA = 64 };
_Static_assert(LAYOUT_KIND < sizeof(DkImageLayout), "the page kind is in the layout");
_Static_assert(IMAGE_IOVA + sizeof(uint64_t) <= sizeof(DkImage), "the address is in the image");

#define KIND_PITCH 0x00
#define KIND_GENERIC 0xFE

static uint8_t layout_kind(const DkImageLayout *l)
{
    return ((const uint8_t *)l)[LAYOUT_KIND];
}

/* A page kind of a depth or stencil format. */
static bool kind_is_depth(uint8_t kind)
{
    return kind != KIND_PITCH && kind != KIND_GENERIC;
}

/* --- pools and their views ------------------------------------------------------- */

enum { VIEW_LINEAR, VIEW_TILED, VIEW_DEPTH, VIEWS };
static const char *const k_view_name[VIEWS] = {"linear", "block-linear", "depth"};

/* Physical pages at their place in a virtual pool. */
typedef struct VpRun {
    O2nVmapRun r;
    NvMap map; /* over the physical pages */
    /* A bit for each view that shows it. 0: it waits. Its pages have no memory
       yet and are mapped when something needs them (o2n_nvn_vpool_ensure). */
    uint8_t views;
} VpRun;

struct NvnVPool {
    uint64_t span;      /* the pool's size in whole pages */
    uint64_t at[VIEWS]; /* where the views are on the GPU, 0 for none */
    bool sparse;        /* the linear one: pages without memory read zero */
    VpRun *run;
    uint32_t n, cap;    /* runs; room for so many */
    uint32_t textures, rekinded; /* how many it had; whose pages got their kind */
    uint8_t *kinds; /* the kind of each page in the depth view, 0: generic or none. NULL: all 0 */
};

/* What a texture or buffer needs of a waiting run is mapped in these steps. */
#define VP_WINDOW (2ull << 20)

/* The runtime's own image mappings of a block: a tiled one, then one for each
   depth kind. */
#define XVIEWS 7
struct NvnXImg {
    NvMap map; /* own: made here, else the block's handle is used */
    uint32_t handle;
    bool own, gpu_cached;
    uint64_t size;
    struct {
        uint64_t gpu; /* 0: not mapped */
        uint8_t kind;
    } view[XVIEWS];
};

NvnTested g_nvn_tested;

static struct {
    bool looked;
    NvAddressSpace *as;
} g_space;
static DkMemBlock g_carrier; /* what images are made on (carrier_image) */

/* deko3d's GPU address space, NULL if it is not to be found. */
static NvAddressSpace *gpu_space(void)
{
    if (g_space.looked || !g_nvn.dev) {
        return g_space.as;
    }
    g_space.looked = true;
    NvAddressSpace *const as = &((DeviceHead *)g_nvn.dev)->space;
    nvioctl_va_region r[2] = {0};
    const bool like_one = as->has_init && as->page_size == O2N_VMAP_PAGE && as->fd != UINT32_MAX;
    if (like_one && R_SUCCEEDED(nvioctlNvhostAsGpu_GetVARegions(as->fd, r))) {
        g_space.as = as;
        ONCE_INFO("NVN: virtual memory pools get their ranges from the GPU address space: 0x%lx "
                  "pages of 0x%x at 0x%lx, 0x%lx pages of 0x%x at 0x%lx",
                  UL(r[0].pages), (unsigned)r[0].page_size, UL(r[0].offset), UL(r[1].pages),
                  (unsigned)r[1].page_size, UL(r[1].offset));
    } else {
        O2N_ERR("NVN: the GPU address space cannot be found in deko3d where version 0.5.0 has it "
                "(init %d, page 0x%x); virtual memory pools go without a GPU range",
                as->has_init, (unsigned)as->page_size);
    }
    return g_space.as;
}

/* deko3d's device goes. */
void o2n_nvn_vpool_device_reset(void)
{
    const DkMemBlock carrier = g_carrier;
    g_carrier = NULL;
    memset(&g_space, 0, sizeof(g_space)); /* the next device has its own */
    if (carrier) {
        dkMemBlockDestroy(carrier);
    }
}

/* Reserves size bytes of GPU addresses, sparse if the driver has that. rc: what
   it said to sparse and to plain. False: neither. */
static bool space_reserve(uint64_t size, iova_t *at, Result rc[2])
{
    rc[0] = nvAddressSpaceAlloc(g_space.as, true, size, at);
    rc[1] = R_FAILED(rc[0]) ? nvAddressSpaceAlloc(g_space.as, false, size, at) : 0;
    return R_SUCCEEDED(rc[1]);
}

static void space_unmap(uint64_t gpu)
{
    const Result rc = nvAddressSpaceUnmap(g_space.as, gpu);
    if (R_FAILED(rc)) {
        O2N_ERR("NVN: the GPU pages at 0x%lx could not be unmapped: 0x%x", UL(gpu), rc);
    }
}

/* Waits for the GPU: memory it may be using is about to go. */
void o2n_nvn_queues_wait(void)
{
    for (NvnQueueHost *q = g_nvn.queues; q < g_nvn.queues + NVN_MAX_QUEUES; q++) {
        if (q->q) {
            dkQueueWaitIdle(q->q);
        }
    }
}

/* --- runs ----------------------------------------------------------------------- */

/* Writes down that the pages of [lo, hi) in the depth view have this kind now.
   A page that is only partly in there counts for 0 alone. */
static void kinds_note(struct NvnVPool *vp, uint64_t lo, uint64_t hi, uint8_t kind)
{
    const uint64_t pages = vp->span / O2N_VMAP_PAGE;
    if (!vp->kinds) {
        if (!kind || !(vp->kinds = calloc(pages, 1))) {
            return;
        }
    }
    const uint64_t first = (kind ? lo + PAGE_REST : lo) / O2N_VMAP_PAGE;
    uint64_t end = (kind ? hi : hi + PAGE_REST) / O2N_VMAP_PAGE;
    end = end < pages ? end : pages;
    if (first < end) {
        memset(vp->kinds + first, kind, end - first);
    }
}

/* The part of r in [lo, hi), which it overlaps. */
static O2nVmapRun run_part(const O2nVmapRun *r, uint64_t lo, uint64_t hi)
{
    O2nVmapRun part = *r;
    if (lo > r->voff) {
        part.voff = lo;
        part.poff += lo - r->voff;
        part.size -= lo - r->voff;
    }
    if (part.voff + part.size > hi) {
        part.size = hi - part.voff;
    }
    return part;
}

/* Room in the list for one run more. False: no memory for that. */
static bool runs_room(struct NvnVPool *vp)
{
    if (vp->n < vp->cap) {
        return true;
    }
    const uint32_t cap = vp->cap ? 2 * vp->cap : 8;
    VpRun *const more = realloc(vp->run, cap * sizeof(*more));
    if (more) {
        vp->run = more;
        vp->cap = cap;
    }
    return more != NULL;
}

/* Puts e in the list, which has room, and counts it for the game's threads. */
static void run_add(NvnPoolHost *v, struct NvnVPool *vp, const VpRun *e)
{
    vp->run[vp->n++] = *e;
    if (!e->views) {
        __atomic_add_fetch(&v->virt.pending, 1, __ATOMIC_RELEASE);
    }
    __atomic_add_fetch(&g_nvn_vp_runs, 1, __ATOMIC_RELAXED);
}

/* Shows e in a view, where it stays until run_drop. */
static Result run_show(const NvnPoolHost *v, const struct NvnVPool *vp, VpRun *e, uint32_t view)
{
    const NvKind kind = view == VIEW_LINEAR ? NvKind_Pitch : NvKind_Generic_16BX2;
    const Result rc = nvAddressSpaceMapFixed(g_space.as, nvMapGetHandle(&e->map),
                                             !o2n_nvn_pool_gpu_uncached(v->flags), kind,
                                             vp->at[view] + e->r.voff);
    if (R_SUCCEEDED(rc)) {
        e->views |= 1u << view;
    }
    return rc;
}

/* The same for a view that images want: without it their pages are missing. */
static void run_show_image(uint32_t slot, const NvnPoolHost *v, const struct NvnVPool *vp, VpRun *e,
                           uint32_t view)
{
    const Result rc = run_show(v, vp, e, view);
    if (R_FAILED(rc)) {
        O2N_ERR("NVN: virtual memory pool %u: 0x%lx bytes are missing from its %s range, as "
                "mapping gave 0x%x",
                slot, UL(e->r.size), k_view_name[view], rc);
    }
}

/* Adds r as a run that waits. */
static uint32_t run_wait(NvnPoolHost *v, struct NvnVPool *vp, const O2nVmapRun *r)
{
    const bool room = runs_room(vp);
    if (room) {
        run_add(v, vp, &(VpRun){.r = *r});
    }
    return room ? 0 : REFUSED;
}

/* Gives the pages of e memory, and e the nvmap handle over them. The CPU's
   lines go to memory first, as the GPU does not look in its cache. slot: of the
   virtual pool, for the log. */
static uint32_t run_handle(uint32_t slot, VpRun *e)
{
    const uint32_t from = e->r.pslot;
    NvnPoolHost *const p = &g_nvn.pools[from - 1];
    uint8_t *const cpu = p->cpu + e->r.poff;
    const uint32_t refused = o2n_nvn_commit(p, from, (uintptr_t)cpu, e->r.size);
    if (refused) {
        return refused;
    }
    armDCacheFlush(cpu, e->r.size);
    const Result rc = nvMapCreate(&e->map, cpu, (u32)e->r.size, (u32)O2N_VMAP_PAGE, NvKind_Pitch,
                                  o2n_nvn_pool_cpu_cached(p->flags));
    if (R_SUCCEEDED(rc)) {
        return 0;
    }
    O2N_ERR("NVN: virtual memory pool %u: nvmap gave no handle for 0x%lx bytes of pool %u: "
            "0x%x",
            slot, UL(e->r.size), from, rc);
    return REFUSED;
}

/* Maps r, pages of a physical pool, into every view there is. The place in the
   list comes first: nothing can fail once it is mapped. */
static uint32_t run_map(uint32_t slot, NvnPoolHost *v, struct NvnVPool *vp, const O2nVmapRun *r)
{
    const bool space = gpu_space(), fits = r->size <= HANDLE_MAX;
    if (space && !fits) {
        ONCE("NVN: virtual memory pool %u: 0x%lx bytes in one mapping are more than an nvmap "
             "handle can hold; not done",
             slot, UL(r->size));
    }
    if (!space || !fits || !runs_room(vp)) {
        return REFUSED;
    }
    VpRun e = {.r = *r};
    const uint32_t refused = run_handle(slot, &e);
    if (refused) {
        return refused;
    }
    const Result rc = run_show(v, vp, &e, VIEW_LINEAR);
    if (R_FAILED(rc)) {
        O2N_ERR("NVN: virtual memory pool %u: could not map 0x%lx bytes of pool %u to GPU 0x%lx: "
                "0x%x",
                slot, UL(r->size), r->pslot, UL(vp->at[VIEW_LINEAR] + r->voff), rc);
        nvMapClose(&e.map);
        return REFUSED;
    }
    for (uint32_t view = VIEW_TILED; view < VIEWS; view++) {
        if (vp->at[view]) {
            run_show_image(slot, v, vp, &e, view);
        }
    }
    kinds_note(vp, r->voff, r->voff + r->size, 0);
    run_add(v, vp, &e);
    return 0;
}

/* Takes run i out of all views and off the list; the last run gets its place. */
static void run_drop(NvnPoolHost *v, struct NvnVPool *vp, uint32_t i)
{
    VpRun e = vp->run[i];
    vp->run[i] = vp->run[--vp->n];
    kinds_note(vp, e.r.voff, e.r.voff + e.r.size, 0);
    if (e.views) {
        for (uint32_t view = 0; view < VIEWS && g_space.as; view++) {
            if (e.views >> view & 1) {
                space_unmap(vp->at[view] + e.r.voff);
            }
        }
        nvMapClose(&e.map);
    } else {
        __atomic_sub_fetch(&v->virt.pending, 1, __ATOMIC_RELEASE);
    }
    __atomic_sub_fetch(&g_nvn_vp_runs, 1, __ATOMIC_RELAXED);
}

/* Gives the pages of [lo, hi) in the depth view, which shows them, a kind. */
static bool pages_rekind(uint32_t slot, struct NvnVPool *vp, uint64_t lo, uint64_t hi, uint8_t kind)
{
    for (const VpRun *e = vp->run, *const last = e + vp->n; e < last; e++) {
        const O2nVmapRun *const r = &e->r;
        if (!o2n_vmap_overlaps(r, lo, hi)) {
            continue;
        }
        /* The driver wants the mapping, and the place in it. */
        const O2nVmapRun part = run_part(r, lo, hi);
        const Result rc = nvAddressSpaceModify(g_space.as, vp->at[VIEW_DEPTH] + r->voff,
                                               part.voff - r->voff, part.size, (NvKind)kind);
        kinds_note(vp, part.voff, part.voff + part.size, R_SUCCEEDED(rc) ? kind : 0);
        if (R_FAILED(rc)) {
            O2N_ERR("NVN: virtual memory pool %u: could not set the kind of 0x%lx bytes at 0x%lx "
                    "to 0x%x: 0x%x",
                    slot, UL(part.size), UL(part.voff), kind, rc);
            return false;
        }
    }
    if (!vp->rekinded) {
        O2N_INFO("NVN: virtual memory pool %u: in the depth range, 0x%lx..0x%lx now has the page "
                 "kind of its depth texture, 0x%x",
                 slot, UL(lo), UL(hi), kind);
    }
    vp->rekinded++;
    return true;
}

/* The page kinds of run r in the depth view, a copy; NULL: they are all
   generic. */
static uint8_t *kinds_copy(uint32_t slot, const struct NvnVPool *vp, const O2nVmapRun *r)
{
    const uint64_t first = r->voff / O2N_VMAP_PAGE, n = r->size / O2N_VMAP_PAGE;
    bool any = false;
    for (uint64_t i = 0; vp->kinds && !any && i < n; i++) {
        any = vp->kinds[first + i];
    }
    uint8_t *const copy = any ? malloc(n) : NULL;
    if (copy) {
        memcpy(copy, vp->kinds + first, n);
    } else if (any) {
        O2N_ERR("NVN: virtual memory pool %u: no memory to keep the page kinds of 0x%lx bytes; "
                "depth textures there have generic pages now",
                slot, UL(r->size));
    }
    return copy;
}

/* The driver refused a deko3d block over this memory. deko3d does not say which
   step failed or why, so for the log the steps are tried once more by hand;
   cached for the CPU, which leaves the pages as they are. */
void o2n_nvn_space_explain(void *cpu, uint32_t size)
{
    static uint32_t told;
    if (!cpu || !g_space.as || __atomic_fetch_add(&told, 1, __ATOMIC_RELAXED) >= 4) {
        return;
    }
    NvMap map;
    iova_t at = 0;
    const Result made = nvMapCreate(&map, cpu, size, (u32)O2N_VMAP_PAGE, NvKind_Pitch, true);
    Result shown = 0;
    if (R_SUCCEEDED(made)) {
        shown = nvAddressSpaceMap(g_space.as, nvMapGetHandle(&map), true, NvKind_Pitch, &at);
        if (R_SUCCEEDED(shown)) {
            nvAddressSpaceUnmap(g_space.as, at);
        }
        nvMapClose(&map);
    }
    O2N_ERR("NVN: the refused block, 0x%x bytes at 0x%lx, by hand: nvMapCreate 0x%x, "
            "nvAddressSpaceMap 0x%x%s",
            size, UL((uintptr_t)cpu), made, shown, R_FAILED(made) ? " (not tried)" : "");
}

/* Gives run r, a part of `whole` that was mapped again, the kinds its pages had
   (kinds_copy of whole): the depth textures on them still count on those. */
static void kinds_restore(uint32_t slot, struct NvnVPool *vp, const O2nVmapRun *r,
                          const O2nVmapRun *whole, const uint8_t *kinds)
{
    const uint8_t *const of = kinds + (r->voff - whole->voff) / O2N_VMAP_PAGE;
    const uint64_t n = r->size / O2N_VMAP_PAGE;
    for (uint64_t i = 0, end; i < n; i = end) {
        for (end = i + 1; end < n && of[end] == of[i]; end++) {
        }
        if (of[i]) {
            (void)pages_rekind(slot, vp, r->voff + i * O2N_VMAP_PAGE,
                               r->voff + end * O2N_VMAP_PAGE, of[i]);
        }
    }
}

/* Takes [lo, hi) out of run i, which goes; what is left of it on either side
   comes back as runs at the end of the list. */
static void run_cut(uint32_t slot, NvnPoolHost *v, struct NvnVPool *vp, uint32_t i, uint64_t lo,
                    uint64_t hi, bool *idle)
{
    const bool waits = !vp->run[i].views;
    const O2nVmapRun whole = vp->run[i].r;
    const O2nVmapRest left = o2n_vmap_cut(&whole, lo, hi);
    uint8_t *const kinds = left.n && !waits ? kinds_copy(slot, vp, &whole) : NULL;
    /* The GPU may be using what is left, and that is unmapped for a moment. */
    if (left.n && !waits && !*idle) {
        o2n_nvn_queues_wait();
        *idle = true;
    }
    run_drop(v, vp, i);
    for (const O2nVmapRun *r = left.run; r < left.run + left.n; r++) {
        if (waits) {
            (void)run_wait(v, vp, r);
        } else if (run_map(slot, v, vp, r)) {
            O2N_ERR("NVN: virtual memory pool %u: a smaller request cut into a mapping, and what "
                    "was left of it, 0x%lx bytes at 0x%lx, could not be put back",
                    slot, UL(r->size), UL(r->voff));
        } else if (kinds) {
            kinds_restore(slot, vp, r, &whole, kinds);
        }
    }
    free(kinds);
}

/* While runs are replaced, the counts game threads look at must not reach 0. */
static void counts_hold(NvnPoolHost *v)
{
    __atomic_add_fetch(&v->virt.pending, 1, __ATOMIC_ACQ_REL);
    __atomic_add_fetch(&g_nvn_vp_runs, 1, __ATOMIC_RELAXED);
}

static void counts_release(NvnPoolHost *v)
{
    __atomic_sub_fetch(&g_nvn_vp_runs, 1, __ATOMIC_RELAXED);
    __atomic_sub_fetch(&v->virt.pending, 1, __ATOMIC_RELEASE);
}

/* Maps what waits in the windows [lo, hi) touches. An error leaves the rest
   waiting, for the next use. */
static uint32_t runs_fill(uint32_t slot, NvnPoolHost *v, struct NvnVPool *vp, uint64_t lo,
                          uint64_t hi)
{
    lo -= lo % VP_WINDOW;
    hi = (hi + VP_WINDOW - 1) / VP_WINDOW * VP_WINDOW;
    hi = hi < vp->span ? hi : vp->span;
    bool idle = false; /* never needed: the GPU has no page of a run that waits */
    uint32_t i = 0;
    for (;;) {
        const VpRun *e = vp->run + i, *const end = vp->run + vp->n;
        while (e < end && (e->views || !o2n_vmap_overlaps(&e->r, lo, hi))) {
            e++;
        }
        if (e == end) {
            return 0;
        }
        i = (uint32_t)(e - vp->run);
        const O2nVmapRun part = run_part(&vp->run[i].r, lo, hi);
        run_cut(slot, v, vp, i, lo, hi, &idle);
        const uint32_t rc = run_map(slot, v, vp, &part);
        if (rc) {
            (void)run_wait(v, vp, &part);
            return rc;
        }
    }
}

uint32_t o2n_nvn_vpool_ensure(uint32_t slot, uint64_t off, uint64_t size)
{
    NvnPoolHost *const v = &g_nvn.pools[slot - 1];
    const uint64_t bytes = size ? size : 1;
    /* For the log: the windows and the largest range ever asked for. */
    const uint64_t last = (off + bytes - 1) / VP_WINDOW;
    for (uint64_t w = off / VP_WINDOW; w <= last && w < 128; w++) {
        v->virt.asked[w / 64] |= 1ull << w % 64;
    }
    v->virt.largest = size > v->virt.largest ? size : v->virt.largest;

    struct NvnVPool *const vp = v->virt.pool;
    if (!vp || off >= vp->span || !__atomic_load_n(&v->virt.pending, __ATOMIC_ACQUIRE)) {
        return 0;
    }
    counts_hold(v);
    const uint32_t rc =
        runs_fill(slot, v, vp, off, bytes < vp->span - off ? off + bytes : vp->span);
    counts_release(v);
    return rc;
}

/* --- MapVirtual ------------------------------------------------------------------ */

/* Logs the first 16 requests, then those whose number is a power of two. */
static void request_log(uint32_t slot, const NvnVmapReq *q)
{
    static uint64_t requests;
    const uint64_t k = ++requests;
    if (k > 16 && __builtin_popcountll(k) != 1) {
        return;
    }
    const unsigned long lo = UL(q->voff), hi = UL(q->voff + q->size);
    if (!q->pslot) {
        O2N_INFO("NVN: MapVirtual %lu: pool %u + 0x%lx..0x%lx unmapped", UL(k), slot, lo, hi);
        return;
    }
    O2N_INFO("NVN: MapVirtual, time %lu: pool %u shows at 0x%lx..0x%lx what pool %u has at 0x%lx "
             "(class 0x%x)",
             UL(k), slot, lo, hi, q->pslot, UL(q->poff), (unsigned)q->storage_class);
}

/* The pool a request takes memory from, NULL if that has none to give. */
static NvnPoolHost *request_source(uint32_t slot, uint32_t from)
{
    static bool told[2]; /* no such pool; not a physical one */
    const bool other = from - 1 < NVN_MAX_POOLS && from != slot;
    NvnPoolHost *const p = other ? &g_nvn.pools[from - 1] : NULL;
    if (p && p->used && p->cpu && !((uintptr_t)p->cpu % 0x1000) && !(p->flags & NVN_POOL_VIRTUAL)) {
        return p;
    }
    if (!told[other]) {
        told[other] = true;
        O2N_ERR("NVN: MapVirtual: pool %u asks for memory of pool %u, but that is not a physical "
                "pool or is empty (flags 0x%x)",
                slot, from, p ? p->flags : 0);
    }
    return NULL;
}

/* Without GPU page mapping a virtual pool can only stand for a stretch of a
   physical one, as large as itself, and stays that. This is a later request to
   such a pool: it may only say the same again. */
static uint32_t alias_again(uint32_t slot, const NvnPoolHost *v, const NvnVmapReq *q)
{
    const bool same = q->pslot == v->virt.alias && q->poff == q->voff + (int64_t)v->virt.alias_off;
    if (same || !q->pslot) {
        return 0;
    }
    ONCE("NVN: virtual memory pool %u already stands for pool %u + 0x%lx; to move it to pool %u + "
         "0x%lx at 0x%lx takes GPU page mapping, which is off; not done",
         slot, v->virt.alias, UL(v->virt.alias_off), q->pslot, UL(q->poff), UL(q->voff));
    return REFUSED;
}

/* The first requests to one: the first that brings memory decides. */
static uint32_t alias_make(uint32_t slot, NvnPoolHost *v, const NvnVmapReq *q, uint32_t n)
{
    const NvnVmapReq *const end = q + n;
    while (q < end && !q->pslot) {
        q++;
    }
    if (q == end) {
        return 0;
    }
    const NvnPoolHost *const p = request_source(slot, q->pslot);
    if (!p) {
        return REFUSED;
    }
    const bool all = !q->voff && q->size == v->size;
    if (!all || q->poff < 0 || q->poff % 0x1000 || (uint64_t)q->poff + q->size > p->size) {
        ONCE("NVN: virtual memory pool %u: GPU page mapping is off, so memory can only be given to "
             "all of it at once, and this mapping has 0x%lx bytes at 0x%lx; not done",
             slot, UL(q->size), UL(q->voff));
        return REFUSED;
    }
    v->virt.alias = q->pslot;
    v->virt.alias_off = (uint64_t)q->poff;
    v->cpu = p->cpu + q->poff;
    /* Last: a game thread takes a pool without the flag for one with memory. */
    __atomic_and_fetch(&v->flags, ~NVN_POOL_VIRTUAL, __ATOMIC_RELEASE);
    O2N_INFO("NVN: virtual memory pool %u now stands for memory pool %u + 0x%lx (GPU page mapping "
             "is off, so this cannot be changed later)",
             slot, q->pslot, UL(q->poff));
    uint32_t rc = 0;
    while (++q < end && !rc) {
        rc = alias_again(slot, v, q);
    }
    return rc;
}

/* One request: what is mapped in its range goes, and unless it only unmaps,
   pages of a physical pool come in its place. */
static uint32_t vmap_one(uint32_t slot, NvnPoolHost *v, struct NvnVPool *vp, const NvnVmapReq *q)
{
    request_log(slot, q);
    const NvnPoolHost *const p = q->pslot ? request_source(slot, q->pslot) : NULL;
    if (q->pslot && !p) {
        return REFUSED;
    }
    const char *const why =
        o2n_vmap_refusal(q->voff, q->size, v->size, p != NULL, q->poff, p ? p->size : 0);
    if (why) {
        ONCE("NVN: MapVirtual, pool %u: a mapping of 0x%lx bytes at 0x%lx (out of pool %u + 0x%lx) "
             "is %s and is not made",
             slot, UL(q->size), UL(q->voff), q->pslot, UL(q->poff), why);
        return REFUSED;
    }
    if (p && !o2n_nvn_class_known(q->storage_class)) {
        ONCE_INFO("NVN: MapVirtual storage class 0x%x is not one the Switch 2 driver gives out; "
                  "its pages are mapped like any others, as textures need them",
                  (unsigned)q->storage_class);
    }
    if (p && vp->rekinded) {
        ONCE_INFO("NVN: virtual memory pool %u gets new memory under depth textures whose pages "
                  "had their own kind; in the depth range the new pages have the generic one",
                  slot);
    }

    const uint64_t lo = (uint64_t)q->voff, hi = lo + q->size;
    bool idle = false;
    counts_hold(v);
    for (uint32_t i = 0; i < vp->n;) {
        if (o2n_vmap_overlaps(&vp->run[i].r, lo, hi)) {
            run_cut(slot, v, vp, i, lo, hi, &idle);
        } else {
            i++;
        }
    }
    counts_release(v);
    if (!p) {
        return 0;
    }
    const O2nVmapRun r = {
        .voff = lo, .size = q->size, .poff = (uint64_t)q->poff, .pslot = q->pslot};
    /* Pages without memory can wait for their first use if the pool they are
       from is one the CPU or the GPU never touches; not if the game has an
       address in v, as nothing here sees what it does with that. */
    const bool can_wait = (p->flags & (NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_NO_ACCESS)) &&
                          g_nvn_tested.giveback != 2 &&
                          !__atomic_load_n(&v->virt.told, __ATOMIC_ACQUIRE);
    const uint64_t without =
        can_wait ? o2n_nvn_uncommitted((uintptr_t)(p->cpu + r.poff), r.size) : 0;
    if (!without) {
        return run_map(slot, v, vp, &r);
    }
    static uint32_t told;
    const uint32_t rc = run_wait(v, vp, &r);
    if (!rc && told < 8) {
        told++;
        O2N_INFO("NVN: virtual memory pool %u + 0x%lx..0x%lx: of pool %u only the pages under "
                 "textures and buffers get mapped, which saves %lu MiB",
                 slot, UL(lo), UL(hi), q->pslot, UL(without >> 20));
    }
    return rc;
}

uint32_t o2n_nvn_vmap(uint32_t slot, const NvnVmapReq *q, uint32_t n)
{
    NvnPoolHost *const v = &g_nvn.pools[slot - 1];
    const bool alias = v->virt.alias;
    if (!alias && !v->virt.pool) {
        if (g_nvn_tested.vpool == 2 && !__atomic_load_n(&v->state, __ATOMIC_ACQUIRE)) {
            return alias_make(slot, v, q, n);
        }
        ONCE("NVN: MapVirtual into pool %u is refused: it has no GPU range", slot);
        return REFUSED;
    }
    uint32_t rc = 0;
    for (uint32_t i = 0; i < n && !rc; i++) {
        if (alias) {
            request_log(slot, &q[i]);
            rc = alias_again(slot, v, &q[i]);
        } else {
            rc = vmap_one(slot, v, v->virt.pool, &q[i]);
        }
    }
    return rc;
}

/* --- a virtual pool comes and goes ------------------------------------------------- */

/* The bookkeeping of pool slot with its linear view, NULL if that fails. */
static struct NvnVPool *vpool_make(uint32_t slot, uint64_t size)
{
    if (!gpu_space() || !size || size > 64ull << 30) {
        return NULL;
    }
    struct NvnVPool *const vp = calloc(1, sizeof(*vp));
    if (!vp) {
        return NULL;
    }
    vp->span = (size + PAGE_REST) & ~PAGE_REST;
    iova_t at = 0;
    Result rc[2];
    if (!space_reserve(vp->span, &at, rc)) {
        O2N_ERR("NVN: virtual memory pool %u: could not reserve 0x%lx bytes of GPU addresses "
                "(sparse 0x%x, plain 0x%x)",
                slot, UL(vp->span), rc[0], rc[1]);
        free(vp);
        return NULL;
    }
    vp->at[VIEW_LINEAR] = at;
    vp->sparse = R_SUCCEEDED(rc[0]);
    if (!vp->sparse) {
        O2N_ERR("NVN: virtual memory pool %u: the driver gives no sparse GPU range (0x%x), so it "
                "has a plain one, where the GPU faults on any page without memory",
                slot, rc[0]);
    }
    return vp;
}

uint32_t o2n_nvn_vpool_reserve(uint32_t slot)
{
    if (g_nvn_tested.vpool == 2) {
        /* No state: o2n_nvn_vmap may yet make an alias of it. */
        ONCE_INFO("NVN: virtual memory pool %u stays without a GPU range, as GPU page mapping "
                  "failed in the self-test at boot: it is usable once one physical pool fills all "
                  "of it",
                  slot);
        return REFUSED;
    }
    NvnPoolHost *const h = &g_nvn.pools[slot - 1];
    struct NvnVPool *const vp = vpool_make(slot, h->size);
    if (vp) {
        h->virt.pool = vp;
        h->mb = NULL;
        h->gpu = vp->at[VIEW_LINEAR];
        o2n_nvn_gpu_span_add(slot, h->gpu, h->size, 0);
    }
    /* Game threads use h from here on, or see that it failed. */
    __atomic_store_n(&h->state, vp ? 1 : 2, __ATOMIC_RELEASE);
    if (!vp) {
        return REFUSED;
    }
    const uint64_t first = vp->at[VIEW_LINEAR];
    O2N_INFO("NVN: virtual memory pool %u: has the GPU addresses 0x%lx..0x%lx (%s), to be filled "
             "by MapVirtual",
             slot, UL(first), UL(first + vp->span), vp->sparse ? "sparse" : "plain");
    return 0;
}

/* Takes the pages of physical pool slot out of all virtual pools. True: it had
   to, and the GPU has nothing to do any more. */
static bool source_gone(uint32_t slot)
{
    bool idle = false;
    const uint32_t top =
        __atomic_load_n(&g_nvn_vp_runs, __ATOMIC_RELAXED) ? nvn_pools_top() : 0;
    for (uint32_t s = 1; s <= top; s++) {
        NvnPoolHost *const v = &g_nvn.pools[s - 1];
        struct NvnVPool *const vp = v->virt.pool;
        uint32_t i = 0;
        while (vp) {
            while (i < vp->n && vp->run[i].r.pslot != slot) {
                i++;
            }
            if (i == vp->n) {
                break;
            }
            if (!idle) {
                idle = true;
                o2n_nvn_queues_wait();
                O2N_INFO("NVN: the game finalized memory pool %u, but virtual memory pool %u still "
                         "shows its pages; these mappings are removed",
                         slot, s);
            }
            run_drop(v, vp, i);
        }
    }
    return idle;
}

/* Gives the pool's ranges back to the GPU address space. */
static void ranges_free(uint32_t slot, const struct NvnVPool *vp)
{
    for (uint32_t view = 0; view < VIEWS && g_space.as; view++) {
        if (!vp->at[view]) {
            continue;
        }
        const Result rc = nvAddressSpaceFree(g_space.as, vp->at[view], vp->span);
        if (R_SUCCEEDED(rc)) {
            continue;
        }
        if (view == VIEW_LINEAR) {
            O2N_ERR("NVN: virtual memory pool %u: could not free its GPU addresses: 0x%x", slot,
                    rc);
        } else {
            O2N_ERR("NVN: virtual memory pool %u: could not free its %s range: 0x%x", slot,
                    k_view_name[view], rc);
        }
    }
}

/* What a virtual pool had. idle: the GPU has been waited for already. */
static void vpool_free(uint32_t slot, NvnPoolHost *h, bool idle)
{
    struct NvnVPool *const vp = h->virt.pool;
    if (vp->n && !idle) {
        o2n_nvn_queues_wait();
    }
    for (uint32_t left = vp->n; left; left--) {
        run_drop(h, vp, left - 1);
    }
    ranges_free(slot, vp);
    h->virt.pool = NULL;
    free(vp->run);
    free(vp->kinds);
    free(vp);
}

void o2n_nvn_vpool_destroy(uint32_t slot)
{
    NvnPoolHost *const h = &g_nvn.pools[slot - 1];
    const bool idle = source_gone(slot);
    if (h->virt.pool) {
        vpool_free(slot, h, idle);
    }
    if (h->virt.alias) { /* it goes back to a virtual pool without memory */
        __atomic_or_fetch(&h->flags, NVN_POOL_VIRTUAL, __ATOMIC_RELEASE);
        h->cpu = NULL;
        h->virt.alias = h->virt.alias_off = 0;
    }
}

/* --- textures in virtual pools ----------------------------------------------------- */

/* Makes sure the pool has the view, with all that is mapped now shown in it. */
static bool view_open(uint32_t slot, const NvnPoolHost *h, struct NvnVPool *vp, uint32_t view)
{
    if (vp->at[view] || !g_space.as) {
        return vp->at[view];
    }
    iova_t at = 0;
    Result rc[2];
    if (!space_reserve(vp->span, &at, rc)) {
        ONCE("NVN: virtual memory pool %u: could not reserve a %s range of 0x%lx bytes (0x%x)",
             slot, k_view_name[view], UL(vp->span), rc[0]);
        return false;
    }
    vp->at[view] = at;
    for (VpRun *e = vp->run; e < vp->run + vp->n; e++) {
        if (e->views) {
            run_show_image(slot, h, vp, e, view);
        }
    }
    static uint32_t told;
    if (told < 8) {
        told++;
        O2N_INFO("NVN: virtual memory pool %u: its pages show a second time in the %s range "
                 "0x%lx..0x%lx, for %s textures",
                 slot, k_view_name[view], UL(at), UL(at + vp->span), k_view_name[view]);
    }
    return true;
}

/* Whether [lo, hi) has pages, and the view shows all runs there. */
static bool view_shows(const struct NvnVPool *vp, uint32_t view, uint64_t lo, uint64_t hi)
{
    uint32_t shown = 0; /* a bit for each view that shows the runs so far */
    for (const VpRun *e = vp->run, *const end = e + vp->n; e < end; e++) {
        if (o2n_vmap_overlaps(&e->r, lo, hi)) {
            shown = shown ? shown & e->views : e->views;
            if (!(shown >> view & 1)) {
                return false;
            }
        }
    }
    return shown;
}

/* Gets the pages of a depth texture ready in the depth view. Returns why that
   did not work, NULL if it did. */
static const char *depth_pages(uint32_t slot, const NvnPoolHost *h, struct NvnVPool *vp,
                               uint64_t off, uint64_t size, uint8_t kind)
{
    const uint64_t end = (off + size + PAGE_REST) & ~PAGE_REST;
    if (g_nvn_tested.rekind == 2) {
        return "it failed in the self-test at boot";
    }
    if (off & PAGE_REST) {
        return "its start is not the start of a page";
    }
    if (!view_open(slot, h, vp, VIEW_DEPTH)) {
        return "the pool has no depth range";
    }
    if (!view_shows(vp, VIEW_DEPTH, off, end)) {
        return "its pages are not mapped (yet)";
    }
    return pages_rekind(slot, vp, off, end, kind) ? NULL : "changing the pages' kind failed";
}

/* Where the texture at off is to be read and written. *good: with pages of the
   kind it needs. */
static uint64_t tex_address(uint32_t slot, const NvnPoolHost *h, struct NvnVPool *vp, uint64_t off,
                            uint64_t size, uint8_t kind, bool *good)
{
    *good = true;
    if (kind == KIND_PITCH) {
        return vp->at[VIEW_LINEAR] + off;
    }
    if (kind_is_depth(kind)) {
        const char *const why = depth_pages(slot, h, vp, off, size, kind);
        if (!why) {
            return vp->at[VIEW_DEPTH] + off;
        }
        *good = false;
        ONCE("NVN: a depth texture wants page kind 0x%x in virtual memory pool %u but has to do "
             "with generic pages (%s): to render depth there makes the GPU fault",
             kind, slot, why);
    }
    if (view_open(slot, h, vp, VIEW_TILED) &&
        view_shows(vp, VIEW_TILED, off, off + (size ? size : 1))) {
        return vp->at[VIEW_TILED] + off;
    }
    *good = false;
    ONCE("NVN: virtual memory pool %u has no generic pages for a tiled texture: it reads the "
         "pool's linear pages, so its texels are in the wrong order",
         slot);
    return vp->at[VIEW_LINEAR] + off;
}

/* Has deko3d make an image of layout l on the carrier. Its page kind, or -1. */
static int carrier_image(DkImage *img, const DkImageLayout *l)
{
    if (!g_carrier) {
        DkMemBlockMaker mk;
        dkMemBlockMakerDefaults(&mk, g_nvn.dev, (uint32_t)O2N_VMAP_PAGE);
        mk.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
        g_carrier = o2n_nvn_memblock(&mk);
    }
    if (!g_carrier) {
        ONCE("NVN: textures in virtual memory pools need a small block of deko3d's to be made on, "
             "and there is no memory for it");
        return -1;
    }
    /* The kind is read from inside the layout: does it go with the alignment? */
    const uint8_t kind = layout_kind(l);
    const uint32_t align = dkImageLayoutGetAlignment(l);
    const bool fits = kind == KIND_PITCH     ? align <= 128
                      : kind == KIND_GENERIC ? align == 512
                                             : align == O2N_VMAP_PAGE;
    if (!fits) {
        ONCE("NVN: this deko3d is not 0.5.0 by the way it lays out images (kind byte 0x%x, "
             "alignment 0x%x); no textures are made in virtual memory pools or in image mappings "
             "of ours",
             kind, align);
        return -1;
    }
    /* deko3d would look for a depth kind's mapping in the carrier. */
    DkImageLayout plain = *l;
    if (kind_is_depth(kind)) {
        ((uint8_t *)&plain)[LAYOUT_KIND] = KIND_GENERIC;
    }
    const uint32_t errors = o2n_nvn_dk_errors();
    dkImageInitialize(img, &plain, g_carrier, 0);
    uint64_t iova;
    memcpy(&iova, (const uint8_t *)img + IMAGE_IOVA, sizeof(iova));
    if (!iova || iova != dkImageGetGpuAddr(img) || o2n_nvn_dk_errors() != errors) {
        ONCE("NVN: this deko3d is not 0.5.0 by its image structure (address 0x%lx); no textures "
             "are made in virtual memory pools or in image mappings of ours",
             UL(iova));
        return -1;
    }
    return kind;
}

/* Moves the image to where its texture is. */
static bool image_place(DkImage *img, uint64_t gpu, uint8_t kind)
{
    uint8_t *const in = (uint8_t *)img;
    memcpy(in + IMAGE_IOVA, &gpu, sizeof(gpu));
    in[LAYOUT_KIND] = kind;
    return dkImageGetGpuAddr(img) == gpu; /* deko3d reads it where we wrote it */
}

bool o2n_nvn_vtex(DkImage *img, const DkImageLayout *l, uint32_t slot, uint64_t off)
{
    NvnPoolHost *const h = &g_nvn.pools[slot - 1];
    struct NvnVPool *const vp = h->virt.pool;
    const int kind = vp ? carrier_image(img, l) : -1;
    if (kind < 0) {
        return false;
    }
    /* What is mapped from now on may be behind a texture: it must not wait. */
    __atomic_store_n(&h->virt.told, 1, __ATOMIC_RELEASE);
    const uint64_t size = dkImageLayoutGetSize(l);
    (void)o2n_nvn_vpool_ensure(slot, off, size); /* what stays unmapped shows in tex_address */
    bool good;
    const uint64_t gpu = tex_address(slot, h, vp, off, size, (uint8_t)kind, &good);
    if ((!good && g_nvn_tested.rekind == 3) || !image_place(img, gpu, (uint8_t)kind)) {
        return false;
    }
    static uint32_t told;
    if (!vp->textures++ && told < 8) {
        told++;
        O2N_INFO("NVN: virtual memory pool %u: its first texture (+ 0x%lx, 0x%lx bytes, page kind "
                 "0x%x) has its image at an address of the pool's GPU range",
                 slot, UL(off), UL(size), kind);
    }
    return true;
}

bool o2n_nvn_vtex_kind_kept(const DkImageLayout *l, uint32_t slot, uint64_t off)
{
    const struct NvnVPool *const vp =
        slot - 1 < NVN_MAX_POOLS ? g_nvn.pools[slot - 1].virt.pool : NULL;
    const uint8_t kind = layout_kind(l);
    if (!vp || !vp->kinds || !kind_is_depth(kind) || (off & PAGE_REST)) {
        return false;
    }
    const uint64_t size = dkImageLayoutGetSize(l);
    if (!size || off >= vp->span || size > vp->span - off) {
        return false;
    }
    const uint64_t end = off + size;
    for (uint64_t at = off; at < end; at += O2N_VMAP_PAGE) {
        if (vp->kinds[at / O2N_VMAP_PAGE] != kind) {
            return false;
        }
    }
    return view_shows(vp, VIEW_DEPTH, off, (end + PAGE_REST) & ~PAGE_REST);
}

/* --- the runtime's own image mappings ------------------------------------------------ */

/* The last page kinds given to such mappings, for the report of a GPU fault. */
#define KIND_LOG_N 128
static struct {
    uint64_t gpu, lo, n;         /* the mapping, and the bytes of it that got the kind */
    uint64_t off, size, submits; /* for this texture, after this many submits */
    uint32_t slot;
    uint8_t kind;
} g_kind_log[KIND_LOG_N];
static uint32_t g_kind_log_n; /* all there ever were */

/* The nvmap handle in deko3d's block over [cpu, cpu + size), 0 if what is there
   does not look like it. */
static uint32_t block_handle(DkMemBlock mb, const void *cpu, uint64_t size)
{
    const NvMap *const m = mb ? &((const BlockHead *)mb)->map : NULL;
    return m && m->has_init && m->cpu_addr == cpu && m->size == size ? m->handle : 0;
}

/* An nvmap handle of the runtime's own over the block's memory. */
static bool own_handle(uint32_t slot, struct NvnXImg *x, uint8_t *cpu, bool cpu_cached)
{
    const Result rc = nvMapCreate(&x->map, cpu, (u32)x->size, (u32)O2N_VMAP_PAGE, NvKind_Pitch,
                                  cpu_cached);
    x->own = R_SUCCEEDED(rc);
    if (x->own) {
        x->handle = nvMapGetHandle(&x->map);
        return true;
    }
    O2N_ERR("NVN: memory pool %u: could not get an nvmap handle to make image mappings "
            "over 0x%lx bytes: 0x%x; draws go without its textures",
            slot, UL(x->size), rc);
    o2n_nv_out_of_memory("making an nvmap handle for image mappings");
    return false;
}

/* The mappings of the memory block mb over [cpu, cpu + size) of a pool, none
   made yet; NULL if there can be none. */
struct NvnXImg *o2n_nvn_ximg_create(uint32_t slot, DkMemBlock mb, uint8_t *cpu, uint64_t size,
                                    uint32_t flags)
{
    const bool space = gpu_space(), broken = g_nvn_tested.ximg == 2;
    if (broken) {
        ONCE("NVN: memory pool %u: draws go without its textures: deko3d made no image mappings "
             "for it, and those of the runtime failed in the self-test at boot",
             slot);
    }
    if (broken || !space || !cpu || !size || size > HANDLE_MAX) {
        return NULL;
    }
    struct NvnXImg *const x = calloc(1, sizeof(*x));
    if (!x) {
        return NULL;
    }
    x->gpu_cached = !o2n_nvn_pool_gpu_uncached(flags);
    x->size = size;
    x->handle = block_handle(mb, cpu, size);
    if (!x->handle && !own_handle(slot, x, cpu, o2n_nvn_pool_cpu_cached(flags))) {
        free(x);
        return NULL;
    }
    ONCE_INFO("NVN: memory pool %u: the runtime makes the image mappings for its 0x%lx bytes, "
              "the generic 16Bx2 one with the first texture that needs it, using %s",
              slot, UL(size),
              x->own ? "a new nvmap handle (that of the block was not to be read)"
                     : "the block's own nvmap handle");
    return x;
}

void o2n_nvn_ximg_destroy(struct NvnXImg *x)
{
    if (!x) {
        return;
    }
    for (uint32_t i = 0; i < XVIEWS && g_space.as; i++) {
        if (x->view[i].gpu) {
            o2n_nvn_space_note(O2N_SPACE_XIMG_GONE, 0, x->view[i].gpu, x->size, 0);
            space_unmap(x->view[i].gpu);
        }
    }
    if (x->own) {
        nvMapClose(&x->map);
    }
    free(x);
}

/* Which of x's mappings has addr, NULL for none; near: else the closest one.
   *off: where in it, or how far from it. */
const char *o2n_nvn_ximg_find(const struct NvnXImg *x, uint64_t addr, uint64_t *off, bool near)
{
    const char *found = NULL;
    uint64_t least = UINT64_MAX;
    for (uint32_t i = 0; x && i < XVIEWS; i++) {
        const uint64_t gpu = x->view[i].gpu;
        if (!gpu) {
            continue;
        }
        const char *const name = k_view_name[i ? VIEW_DEPTH : VIEW_TILED];
        const uint64_t in = addr - gpu;
        if (addr >= gpu && in < x->size) {
            *off = in;
            return name;
        }
        const uint64_t away = addr < gpu ? gpu - addr : in - x->size + 1;
        if (near && away < least) {
            *off = least = away;
            found = name;
        }
    }
    return found;
}

/* Logs what page kinds were given to the page at addr, newest first. */
void o2n_nvn_kind_log(uint64_t addr)
{
    const uint64_t now = o2n_nvn_submits_all(), page = addr & ~PAGE_REST;
    const uint32_t kept = g_kind_log_n < KIND_LOG_N ? g_kind_log_n : KIND_LOG_N;
    uint32_t lines = 0;
    for (uint32_t back = 1; back <= kept && lines < 8; back++) {
        const __typeof__(g_kind_log[0]) *const e = &g_kind_log[(g_kind_log_n - back) % KIND_LOG_N];
        const uint64_t at = e->gpu + e->lo;
        if (at >= page + O2N_VMAP_PAGE || at + e->n <= page) {
            continue;
        }
        lines++;
        O2N_ERR("NVN:   page kind 0x%x given to +0x%lx..+0x%lx of pool %u's depth mapping at 0x%lx "
                "(its depth texture at +0x%lx, 0x%lx bytes), %lu submits before",
                e->kind, UL(e->lo), UL(e->lo + e->n), e->slot, UL(e->gpu), UL(e->off), UL(e->size),
                UL(now - e->submits));
    }
    if (!lines) {
        O2N_ERR("NVN:   the last %u changes of page kinds did not touch that page", kept);
    }
}

/* The mapping of x for textures of a kind, made at the first one. 0: failed. */
static uint64_t ximg_view(uint32_t slot, struct NvnXImg *x, uint8_t kind)
{
    const bool depth = kind_is_depth(kind);
    uint32_t i = depth;
    while (depth && i < XVIEWS && x->view[i].gpu && x->view[i].kind != kind) {
        i++;
    }
    if (i == XVIEWS) {
        ONCE("NVN: memory pool %u: draws go without a depth texture: its page kind 0x%x is one "
             "more than the %d that a block can have",
             slot, kind, XVIEWS - 1);
        return 0;
    }
    if (x->view[i].gpu) {
        return x->view[i].gpu;
    }
    iova_t at = 0;
    const Result rc =
        nvAddressSpaceMap(g_space.as, x->handle, x->gpu_cached, NvKind_Generic_16BX2, &at);
    if (R_FAILED(rc)) {
        if (depth) {
            ONCE("NVN: memory pool %u: could not map 0x%lx bytes for depth images: 0x%x", slot,
                 UL(x->size), rc);
        } else {
            ONCE("NVN: memory pool %u: could not map 0x%lx bytes for tiled images: 0x%x", slot,
                 UL(x->size), rc);
        }
        o2n_nv_out_of_memory(depth ? "mapping a block for depth images"
                                   : "mapping a block for block-linear images");
        return 0;
    }
    x->view[i].gpu = at;
    x->view[i].kind = kind;
    o2n_nvn_space_note(depth ? O2N_SPACE_XDEPTH : O2N_SPACE_XGENERIC, slot, at, x->size, 0);
    if (i == 2) {
        ONCE_INFO("NVN: memory pool %u: one block holds depth textures of page kind 0x%x and of "
                  "0x%x, so there is a depth mapping for each",
                  slot, x->view[1].kind, kind);
    }
    return at;
}

/* Gives the pages under a depth texture their kind in x's mapping at gpu. */
static bool ximg_rekind(uint32_t slot, const struct NvnXImg *x, uint64_t gpu, uint64_t off,
                        uint64_t size, uint8_t kind)
{
    const uint64_t lo = off & ~PAGE_REST, whole = (off + size + PAGE_REST) & ~PAGE_REST;
    const uint64_t n = (whole < x->size ? whole : x->size) - lo;
    if (off & PAGE_REST) {
        ONCE_INFO("NVN: memory pool %u: a depth texture begins at 0x%lx, inside a 64 KiB page; in "
                  "the depth mapping its kind goes to every page it touches",
                  slot, UL(off));
    }
    const Result rc = nvAddressSpaceModify(g_space.as, gpu, lo, n, (NvKind)kind);
    if (R_FAILED(rc)) {
        ONCE("NVN: memory pool %u: could not set the kind of 0x%lx bytes at 0x%lx to 0x%x: 0x%x; "
             "draws go without the depth texture",
             slot, UL(n), UL(lo), kind, rc);
        return false;
    }
    ONCE_INFO("NVN: memory pool %u: the runtime's image mappings hold a depth texture (+ 0x%lx, "
              "page kind 0x%x)",
              slot, UL(off), kind);
    const uint64_t submits = o2n_nvn_submits_all();
    g_kind_log[g_kind_log_n++ % KIND_LOG_N] = (__typeof__(g_kind_log[0])){
        .gpu = gpu, .lo = lo, .n = n, .off = off, .size = size, .submits = submits, .slot = slot,
        .kind = kind};
    static uint32_t told;
    if (told < 1024) {
        told++;
        O2N_INFO("NVN: memory pool %u: depth mapping at 0x%lx (0x%lx bytes): +0x%lx..+0x%lx got "
                 "page kind 0x%x for a depth texture at +0x%lx (0x%lx bytes), submit %lu",
                 slot, UL(gpu), UL(x->size), UL(lo), UL(lo + n), kind, UL(off), UL(size),
                 UL(submits));
    }
    return true;
}

/* Makes the image of the texture at off of x's block. linear: where deko3d has
   that block, which linear textures use as it is. */
bool o2n_nvn_ximg_tex(DkImage *img, const DkImageLayout *l, uint32_t slot, struct NvnXImg *x,
                      uint64_t linear, uint64_t off)
{
    const uint64_t size = dkImageLayoutGetSize(l);
    if (!x || off >= x->size || size > x->size - off) {
        return false;
    }
    const int kind = carrier_image(img, l);
    if (kind < 0) {
        return false;
    }
    const bool depth = kind_is_depth((uint8_t)kind);
    if (depth && g_nvn_tested.rekind == 2) {
        ONCE("NVN: a depth texture not drawn: its page kind 0x%x cannot be set in memory pool %u, "
             "which the test at boot showed",
             kind, slot);
        return false;
    }
    const uint64_t at = kind == KIND_PITCH ? linear : ximg_view(slot, x, (uint8_t)kind);
    if (kind != KIND_PITCH && !at) {
        return false;
    }
    if (depth && !ximg_rekind(slot, x, at, off, size, (uint8_t)kind)) {
        return false;
    }
    return image_place(img, at + off, (uint8_t)kind);
}
