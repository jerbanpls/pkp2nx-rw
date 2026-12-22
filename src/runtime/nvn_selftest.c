/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>

#include "nvn_priv.h"
#include "o2n/commit_boot.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/giveback.h"
#include "o2n/log.h"
#include "o2n/nvn_vmap.h"

#define POOL_SIZE      (1u << 20)
#define FINI_TEX_OFF   (64u << 10)
#define DLSS_IN_OFF    (128u << 10)
#define DLSS_OUT_OFF   (192u << 10)
#define TEXEL_OFF      (256u << 10)
#define VP_REF_OFF     TEXEL_OFF
#define CMD_OFF        (512u << 10)
#define CMD_SIZE       (64u << 10)
#define FINI_CMD_OFF   (CMD_OFF + CMD_SIZE)
#define FINI_CMD_SIZE  (16u << 10)
#define VP_RB_OFF      (768u << 10)
#define VP_RB_SIZE     0x2000u
#define VP_CMD_OFF     (832u << 10)
#define VP_CMD_SIZE    0x4000u

#define CTL_SIZE       4096u
#define TEX_W          64
#define TEX_H          64
#define TEXEL_W        16
#define CSTEST_RPC_MS  120000u
#define SYNC_WAIT_NS   2000000000ull

#define VP_PAGE        0x10000u
#define VP_SIZE        (2u * VP_PAGE)
#define VP_TEX_W       16
#define VP_REF_BYTES   (VP_TEX_W * VP_TEX_W * 4u)

#define GBT_SIZE       (4u << 20)
#define GBT_TEX        (3u << 20)
#define GBT_WIN        (2u << 20)

#define OP_DEP_OFF     0x8000u
#define OP_LAST_OFF    0x1C000u

#define SP_SIZE        0x10000u
#define SP_OFF         0x2000u
#define SP_BYTES       0x400u

#define CUT_W          128
#define CUT_POOL       0x10000u
#define CUT_L1_BYTES   ((CUT_W / 2 / 4) * (CUT_W / 2 / 4) * 8u)

#define REMAKE_W       64
#define REMAKE_BYTES   ((REMAKE_W / 4) * (REMAKE_W / 4) * 8u)

#define SLICE_POOL     (1u << 20)
#define SLICE_TEX      (SLICE_POOL / 2u)
#define SLICE_W        8
#define SLICE_D        4
#define SLICE_MARK     0xA5u

#define DLSS_IN_W      8
#define DLSS_OUT_W     16

#define FMT_DEPTH24_STENCIL8 0x35u
#define FMT_RG11B10F         0x3Fu
#define FMT_BC1_RGBA         0x42u
#define SCLASS_DEPTH         0x105

#define FN(name, ret, ...)                                                  \
    ret (*name)(__VA_ARGS__) = (ret (*)(__VA_ARGS__))o2n_nvn_lookup(#name); \
    if (!name) {                                                            \
        O2N_ERR("NVN self-test: %s missing", #name);                        \
        return false;                                                       \
    }

typedef struct {
    _Alignas(16) uint8_t b[256];
} Blob;

typedef struct {
    void *queue;
    void *sync;
    void *pool;
    void *cmd;
    uint8_t *mem;
    uint32_t recordings;
    void (*add_cmd)(void *, void *, ptrdiff_t, size_t);
    void (*begin)(void *);
    uint64_t (*end)(void *);
    void (*submit)(void *, int, const uint64_t *);
    void (*fence)(void *, void *);
    void (*flush)(void *);
    int (*wait)(void *, uint64_t);
    void (*invalidate)(const void *, ptrdiff_t, size_t);
} VpRec;

typedef struct {
    uint32_t n;
    char text[200];
} NvSteps;

typedef void (*SliceReadFn)(const void *, const void *, const NvnCopyRegion *, void *);
typedef void (*SliceFinishFn)(void *);

typedef struct {
    uint32_t fmt;
    uint32_t red, blue, green;
    uint8_t rs, rb, gs, gb, bs, bb;
    bool fl;
} DlssFmt;

static const DlssFmt k_dlss_fmt[2] = {
    { NVN_FORMAT_RGBA8, 0xFF0000FFu, 0xFFFF0000u, 0xFF00FF00u, 0, 8, 8, 8, 16, 8, false },
    { FMT_RG11B10F, 0x3C0u, 0x1E0u << 22, 0x3C0u << 11, 0, 11, 11, 11, 22, 10, true },
};

/* Static NVN object storage so launcher stack stays small */
static Blob g_dev, g_q, g_sync, g_pool, g_tex, g_cmd;
static Blob g_ftex, g_fcmd, g_tb;
static Blob g_vp_p, g_vp_v, g_vp_cmd, g_vp_t, g_vp_r, g_vp_dt, g_vp_dr;
static Blob g_gb_p, g_gb_v, g_gb_t, g_gb_r, g_gb_cmd;
static Blob g_xi_p, g_xi_t, g_xi_r, g_xi_dt, g_xi_dr, g_xi_cmd;
static Blob g_op_p, g_op_c0, g_op_c1, g_op_ref, g_op_d, g_op_refd, g_op_cmd;
static Blob g_sp_p, g_sp_cmd;
static Blob g_ct_pa, g_ct_pb, g_ct_tw, g_ct_tc, g_ct_cmd;
static Blob g_rm_pa, g_rm_pb, g_rm_ta, g_rm_tb, g_rm_cmd;
static Blob g_sl_p, g_sl_t2, g_sl_t3, g_sl_cmd;
static Blob g_dl_in, g_dl_out, g_dl_cmd;
static _Alignas(16) uint8_t g_dl_builder[0x108];
static _Alignas(16) uint8_t g_dl_net[0x800];
static _Alignas(16) uint8_t g_dl_params[128];

static void vp_begin(VpRec *r) {
    memset(r->mem + VP_RB_OFF, 0, VP_RB_SIZE);
    armDCacheFlush(r->mem + VP_RB_OFF, VP_RB_SIZE);
    r->add_cmd(r->cmd, r->pool, (ptrdiff_t)(VP_CMD_OFF + r->recordings * VP_CMD_SIZE), VP_CMD_SIZE);
    r->recordings++;
    r->begin(r->cmd);
}

static bool vp_same(const VpRec *r, uint32_t a, uint32_t b, uint32_t n, uint32_t *got) {
    const uint32_t *pa = (const uint32_t *)(r->mem + VP_RB_OFF + a);
    const uint32_t *pb = (const uint32_t *)(r->mem + VP_RB_OFF + b);
    for (uint32_t i = 0; i < n / 4u; i++) {
        if (pa[i] != pb[i]) {
            if (got) *got = pa[i];
            return false;
        }
    }
    return true;
}

static bool vp_run(VpRec *r, uint32_t off, uint32_t n, uint32_t w,
                   uint32_t step, uint32_t mask, uint32_t *got) {
    uint64_t h = r->end(r->cmd);
    if (!h) {
        if (got) *got = 0;
        return false;
    }
    r->submit(r->queue, 1, &h);
    r->fence(r->queue, r->sync);
    r->flush(r->queue);
    int wr = r->wait(r->sync, SYNC_WAIT_NS);
    r->invalidate(r->pool, (ptrdiff_t)VP_RB_OFF, VP_RB_SIZE);
    const uint32_t *p = (const uint32_t *)(r->mem + VP_RB_OFF + off);
    if (got) *got = p[0];
    if (wr != NVN_SYNC_ALREADY_SIGNALED && wr != NVN_SYNC_CONDITION_SATISFIED)
        return false;
    if (mask) {
        for (uint32_t i = 0; i < n / 4u; i++) {
            if ((p[i] & mask) != (w + i * step)) {
                if (got) *got = p[i];
                return false;
            }
        }
    }
    return true;
}

static void nv_step(NvSteps *s, const char *name) {
    uint32_t sz[4] = { 0, 0, 0, 0 };
    uint32_t err = 0;
    uint32_t rc = o2n_nv_status(sz, &err);
    if (s->n >= sizeof(s->text) - 8u) return;
    int w;
    if (rc) {
        w = snprintf(s->text + s->n, sizeof(s->text) - s->n,
                     s->n ? ", %s ?" : "%s ?", name);
    } else {
        w = snprintf(s->text + s->n, sizeof(s->text) - s->n,
                     s->n ? ", %s %u/%u/%u/%u" : "%s %u/%u/%u/%u",
                     name, sz[0] >> 10, sz[1] >> 10, sz[2] >> 10, sz[3] >> 10);
    }
    if (w > 0 && s->n + (uint32_t)w < sizeof(s->text)) s->n += (uint32_t)w;
}

static uint32_t remake_word(uint32_t *x) {
    uint32_t v = *x;
    v ^= v << 13;
    v ^= v >> 17;
    v ^= v << 5;
    *x = v;
    return v | 0x01010101u;
}

static void flat_fill(uint8_t *f, uint32_t n, uint32_t unit,
                      uint32_t fill, uint32_t wa, uint32_t wb) {
    uint32_t *p = (uint32_t *)f;
    for (uint32_t i = 0; i < n / 4u; i++) p[i] = fill;
    for (uint32_t off = unit; off + 96u <= n; off += unit) {
        for (uint32_t j = 0; j < 8u; j++) p[(off + 32u) / 4u + j] = wa;
        for (uint32_t j = 0; j < 8u; j++) p[(off + 64u) / 4u + j] = wb;
    }
    armDCacheFlush(f, n);
}

static bool slice_check(const uint32_t *px, uint32_t w, uint32_t h, uint32_t d,
                        const uint32_t *want_in, const uint32_t *want_out,
                        uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1,
                        uint32_t in_z, uint32_t *at) {
    for (uint32_t z = 0; z < d; z++) {
        for (uint32_t y = 0; y < h; y++) {
            for (uint32_t x = 0; x < w; x++) {
                uint32_t idx = (z * h + y) * w + x;
                bool in = (z == in_z && x >= x0 && x < x1 && y >= y0 && y < y1);
                uint32_t want = in ? want_in[z] : want_out[z];
                if (px[idx] != want) {
                    if (at) *at = idx;
                    return false;
                }
            }
        }
    }
    return true;
}

static uint32_t slice_where(const char *when, const uint8_t *m, uint32_t flat_end,
                            uint32_t vol_size, const uint32_t *col, uint32_t n,
                            int32_t *first) {
    uint32_t changed = 0;
    uint32_t blo = SLICE_POOL, bhi = 0;
    for (uint32_t i = flat_end; i < SLICE_POOL; i++) {
        if (i >= SLICE_TEX && i < SLICE_TEX + vol_size) continue;
        if (m[i] != SLICE_MARK) {
            if (i < blo) blo = i;
            if (i > bhi) bhi = i;
            changed++;
        }
    }
    if (first) *first = changed ? (int32_t)(blo - SLICE_TEX) : 0;
    if (changed) {
        O2N_INFO("NVN self-test: 3D texture's memory after %s: %u byte(s) outside the textures changed, from %+d to %+d of the volume's start",
                 when, changed, (int32_t)(blo - SLICE_TEX), (int32_t)(bhi - SLICE_TEX));
    } else {
        O2N_INFO("NVN self-test: 3D texture's memory after %s: no byte outside the textures changed", when);
    }
    const uint32_t *wm = (const uint32_t *)m;
    for (uint32_t c = 0; c < n; c++) {
        uint32_t cnt = 0, wlo = SLICE_POOL, whi = 0;
        for (uint32_t i = 0; i < SLICE_POOL / 4u; i++) {
            if (wm[i] == col[c]) {
                uint32_t off = i * 4u;
                if (off < wlo) wlo = off;
                if (off > whi) whi = off;
                cnt++;
            }
        }
        if (cnt) {
            O2N_INFO("NVN self-test:   0x%08x: %u word(s), %+d to %+d of the volume's start (%u bytes)",
                     col[c], cnt, (int32_t)(wlo - SLICE_TEX), (int32_t)(whi - SLICE_TEX), cnt * 4u);
        } else {
            O2N_INFO("NVN self-test:   0x%08x: nowhere in the pool", col[c]);
        }
    }
    return changed;
}

static bool slice_read(SliceReadFn rd, SliceFinishFn fin, void *queue, const void *tex,
                       uint32_t *px, const char *when, const uint32_t *want,
                       bool *late, uint32_t *at) {
    NvnCopyRegion r = { 0, 0, 0, SLICE_W, SLICE_W, SLICE_D };
    uint32_t n = SLICE_W * SLICE_W * SLICE_D;
    memset(px, 0, n * 4u);
    rd(tex, NULL, &r, px);
    uint32_t s0[4] = { px[0], px[SLICE_W * SLICE_W], px[2 * SLICE_W * SLICE_W], px[3 * SLICE_W * SLICE_W] };
    uint32_t bad = 0;
    bool ok = slice_check(px, SLICE_W, SLICE_W, SLICE_D, want, want, 0, 0, 0, 0, 0, &bad);
    O2N_INFO("NVN self-test: 3D slices after %s: 0x%08x 0x%08x 0x%08x 0x%08x%s",
             when, s0[0], s0[1], s0[2], s0[3], ok ? " (right)" : "");
    if (!ok) {
        if (at) *at = bad;
        O2N_INFO("NVN self-test:   wanted 0x%08x 0x%08x 0x%08x 0x%08x; texel %u (slice %u) is off",
                 want[0], want[1], want[2], want[3], bad, bad / (SLICE_W * SLICE_W));
        fin(queue);
        svcSleepThread(100000000ll);
        memset(px, 0, n * 4u);
        rd(tex, NULL, &r, px);
        bool ok2 = slice_check(px, SLICE_W, SLICE_W, SLICE_D, want, want, 0, 0, 0, 0, 0, NULL);
        if (late) *late = ok2;
        O2N_INFO("NVN self-test:   read again after the queue finished and 100 ms: 0x%08x 0x%08x 0x%08x 0x%08x (%s)",
                 px[0], px[SLICE_W * SLICE_W], px[2 * SLICE_W * SLICE_W], px[3 * SLICE_W * SLICE_W],
                 ok2 ? "right now: the write landed late" : "still off");
    }
    return ok;
}

static uint32_t dlss_ch(uint32_t c, uint32_t shift, uint32_t bits) {
    return (c >> shift) & ((1u << bits) - 1u);
}

static float dlss_val(uint32_t c, uint32_t shift, uint32_t bits, bool fl) {
    uint32_t v = dlss_ch(c, shift, bits);
    if (!fl) return (float)v / (float)((1u << bits) - 1u);
    uint32_t mb = bits - 5u;
    uint32_t e = v >> mb;
    uint32_t m = v & ((1u << mb) - 1u);
    float f = (float)m / (float)(1u << mb);
    return e ? ldexpf(1.0f + f, (int)e - 15) : ldexpf(f, -14);
}

static bool vpool_test(void *dev, void *queue, void *sync, void *pool, uint8_t *mem,
                       const char **step, uint32_t *got, bool *rk_ok, const char **rk_step,
                       uint32_t *rk_got, bool *alias_ok, bool *dsame, uint32_t *dgot) {
    *step = "memory";
    *rk_ok = false;
    *rk_step = "not reached";
    *rk_got = 0;
    *alias_ok = false;
    *dsame = false;
    *dgot = 0;
    FN(nvnMemoryPoolBuilderSetDevice, void, void *, void *);
    FN(nvnMemoryPoolBuilderSetDefaults, void, void *);
    FN(nvnMemoryPoolBuilderSetStorage, void, void *, void *, size_t);
    FN(nvnMemoryPoolBuilderSetFlags, void, void *, uint32_t);
    FN(nvnMemoryPoolInitialize, bool, void *, const void *);
    FN(nvnMemoryPoolFinalize, void, void *);
    FN(nvnMemoryPoolGetBufferAddress, uint64_t, const void *);
    FN(nvnMemoryPoolMapVirtual, bool, void *, int, const void *);
    FN(nvnMemoryPoolInvalidateMappedRange, void, const void *, ptrdiff_t, size_t);
    FN(nvnTextureBuilderSetDevice, void, void *, void *);
    FN(nvnTextureBuilderSetDefaults, void, void *);
    FN(nvnTextureBuilderSetTarget, void, void *, uint32_t);
    FN(nvnTextureBuilderSetFormat, void, void *, uint32_t);
    FN(nvnTextureBuilderSetSize2D, void, void *, int, int);
    FN(nvnTextureBuilderSetStorage, void, void *, void *, ptrdiff_t);
    FN(nvnTextureBuilderGetStorageSize, size_t, const void *);
    FN(nvnTextureBuilderGetStorageClass, int32_t, const void *);
    FN(nvnTextureInitialize, bool, void *, const void *);
    FN(nvnTextureFinalize, void, void *);
    FN(nvnCommandBufferInitialize, bool, void *, void *);
    FN(nvnCommandBufferFinalize, void, void *);
    FN(nvnCommandBufferAddCommandMemory, void, void *, void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferBeginRecording, void, void *);
    FN(nvnCommandBufferEndRecording, uint64_t, void *);
    FN(nvnCommandBufferCopyBufferToBuffer, void, void *, uint64_t, uint64_t, size_t, int);
    FN(nvnCommandBufferCopyTextureToBuffer, void, void *, const void *, const void *,
       const NvnCopyRegion *, uint64_t, int);
    FN(nvnQueueSubmitCommands, void, void *, int, const uint64_t *);
    FN(nvnQueueFenceSync, void, void *, void *);
    FN(nvnQueueFlush, void, void *);
    FN(nvnSyncWait, int, void *, uint64_t);

    uint8_t *pm = (uint8_t *)memalign(VP_PAGE, VP_SIZE);
    if (!pm) return false;
    uint32_t *w = (uint32_t *)pm;
    for (uint32_t i = 0; i < VP_SIZE / 4u; i++) {
        uint32_t pg = i / (VP_PAGE / 4u);
        w[i] = (pg ? 0x22000000u : 0x11000000u) | (i & 0x3FFFu);
    }
    armDCacheFlush(pm, VP_SIZE);
    memcpy(mem + VP_REF_OFF, pm, VP_REF_BYTES);
    memcpy(mem + VP_REF_OFF + VP_PAGE, pm, VP_REF_BYTES);
    armDCacheFlush(mem + VP_REF_OFF, VP_PAGE + VP_REF_BYTES);

    Blob pb;
    bool ok = false, p_ok = false, v_ok = false, c_ok = false;
    bool t_ok = false, r_ok = false, dt_ok = false, dr_ok = false;

    *step = "physical pool";
    nvnMemoryPoolBuilderSetDevice(&pb, dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, pm, VP_SIZE);
    nvnMemoryPoolBuilderSetFlags(&pb, NVN_POOL_PHYSICAL | NVN_POOL_CPU_NO_ACCESS |
                                     NVN_POOL_GPU_NO_ACCESS | NVN_POOL_COMPRESSIBLE);
    if (!nvnMemoryPoolInitialize(&g_vp_p, &pb)) goto done;
    p_ok = true;

    *step = "virtual pool";
    nvnMemoryPoolBuilderSetDevice(&pb, dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, NULL, VP_SIZE);
    nvnMemoryPoolBuilderSetFlags(&pb, NVN_POOL_VIRTUAL | NVN_POOL_CPU_NO_ACCESS |
                                     NVN_POOL_GPU_CACHED | NVN_POOL_COMPRESSIBLE);
    if (!nvnMemoryPoolInitialize(&g_vp_v, &pb)) goto done;
    v_ok = true;

    *step = "GPU range";
    uint64_t va = nvnMemoryPoolGetBufferAddress(&g_vp_v);
    uint64_t rba = nvnMemoryPoolGetBufferAddress(pool) + VP_RB_OFF;
    if (!va || !rba) goto done;

    *step = "command buffer";
    if (!nvnCommandBufferInitialize(&g_vp_cmd, dev)) goto done;
    c_ok = true;
    VpRec rec = { queue, sync, pool, &g_vp_cmd, mem, 0,
                  nvnCommandBufferAddCommandMemory, nvnCommandBufferBeginRecording,
                  nvnCommandBufferEndRecording, nvnQueueSubmitCommands, nvnQueueFenceSync,
                  nvnQueueFlush, nvnSyncWait, nvnMemoryPoolInvalidateMappedRange };

    *step = "map";
    NvnMapRequest req = { (const NvnPool *)&g_vp_p, 0, (int64_t)VP_PAGE, 0, VP_PAGE, O2N_NVN_CLASS_DEFAULT };
    if (!nvnMemoryPoolMapVirtual(&g_vp_v, 1, &req)) goto done;

    *step = "GPU copy from the mapped page";
    vp_begin(&rec);
    nvnCommandBufferCopyBufferToBuffer(&g_vp_cmd, va, rba, 256u, 0);
    if (!vp_run(&rec, 0, 256u, 0x22000000u, 1u, 0xFFFFFFFFu, got)) goto done;

    *step = "remap";
    NvnMapRequest rem[2] = {
        { NULL, 0, 0, 0, VP_PAGE, 0 },
        { (const NvnPool *)&g_vp_p, 0, 0, (int64_t)VP_PAGE, VP_PAGE, O2N_NVN_CLASS_DEFAULT },
    };
    if (!nvnMemoryPoolMapVirtual(&g_vp_v, 2, rem)) goto done;

    *step = "GPU copy from the remapped page";
    vp_begin(&rec);
    nvnCommandBufferCopyBufferToBuffer(&g_vp_cmd, va + VP_PAGE, rba + 0x800u, 256u, 0);
    if (!vp_run(&rec, 0x800u, 256u, 0x11000000u, 1u, 0xFFFFFFFFu, got)) goto done;

    *step = "texture in the virtual pool";
    nvnTextureBuilderSetDevice(&g_tb, dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, NVN_FORMAT_RGBA8);
    nvnTextureBuilderSetSize2D(&g_tb, VP_TEX_W, VP_TEX_W);
    nvnTextureBuilderSetStorage(&g_tb, &g_vp_v, (ptrdiff_t)VP_PAGE);
    if (nvnTextureBuilderGetStorageSize(&g_tb) > VP_PAGE) goto done;
    if (nvnTextureBuilderGetStorageClass(&g_tb) != O2N_NVN_CLASS_DEFAULT) goto done;
    if (!nvnTextureInitialize(&g_vp_t, &g_tb)) goto done;
    t_ok = true;

    *step = "reference texture in the self-test's pool";
    nvnTextureBuilderSetStorage(&g_tb, pool, (ptrdiff_t)VP_REF_OFF);
    if (!nvnTextureInitialize(&g_vp_r, &g_tb)) goto done;
    r_ok = true;

    *step = "GPU copy from the texture";
    NvnCopyRegion cr = { 0, 0, 0, VP_TEX_W, VP_TEX_W, 1 };
    vp_begin(&rec);
    nvnCommandBufferCopyTextureToBuffer(&g_vp_cmd, &g_vp_t, NULL, &cr, rba + 0x1000u, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_vp_cmd, &g_vp_r, NULL, &cr, rba + 0x1800u, 0);
    if (!vp_run(&rec, 0x1000u, VP_REF_BYTES, 0x11000000u, 0, 0xFF000000u, got)) goto done;

    *step = "texture reads as the same texture in a normal pool";
    if (!vp_same(&rec, 0x1000u, 0x1800u, VP_REF_BYTES, got)) goto done;
    *step = "done";
    ok = true;

    /* Depth re-kind probe */
    g_nvn_vp_rekind = 3;
    *rk_step = "depth texture";
    nvnTextureBuilderSetDevice(&g_tb, dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, FMT_DEPTH24_STENCIL8);
    nvnTextureBuilderSetSize2D(&g_tb, VP_TEX_W, VP_TEX_W);
    nvnTextureBuilderSetStorage(&g_tb, &g_vp_v, (ptrdiff_t)VP_PAGE);
    if (nvnTextureBuilderGetStorageSize(&g_tb) > VP_PAGE) goto done;
    if (nvnTextureBuilderGetStorageClass(&g_tb) != SCLASS_DEPTH) goto done;
    if (!nvnTextureInitialize(&g_vp_dt, &g_tb)) goto done;
    dt_ok = true;

    *rk_step = "reference depth texture in the self-test's pool";
    nvnTextureBuilderSetStorage(&g_tb, pool, (ptrdiff_t)(VP_REF_OFF + VP_PAGE));
    if (!nvnTextureInitialize(&g_vp_dr, &g_tb)) goto done;
    dr_ok = true;

    *rk_step = "GPU copy from the depth texture";
    vp_begin(&rec);
    nvnCommandBufferCopyTextureToBuffer(&g_vp_cmd, &g_vp_dt, NULL, &cr, rba + 0x1000u, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_vp_cmd, &g_vp_dr, NULL, &cr, rba + 0x1800u, 0);
    if (!vp_run(&rec, 0x1000u, VP_REF_BYTES, 0, 0, 0, rk_got)) goto done;
    *dsame = vp_same(&rec, 0x1000u, 0x1800u, VP_REF_BYTES, dgot);
    *rk_step = "done";
    *rk_ok = true;

    /* Verify aliasing color texture still reads back identically */
    vp_begin(&rec);
    nvnCommandBufferCopyTextureToBuffer(&g_vp_cmd, &g_vp_t, NULL, &cr, rba + 0x1000u, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_vp_cmd, &g_vp_r, NULL, &cr, rba + 0x1800u, 0);
    uint32_t ag = 0;
    *alias_ok = vp_run(&rec, 0x1000u, VP_REF_BYTES, 0x11000000u, 0, 0xFF000000u, &ag) &&
                vp_same(&rec, 0x1000u, 0x1800u, VP_REF_BYTES, &ag);

done:
    if (dr_ok) nvnTextureFinalize(&g_vp_dr);
    if (dt_ok) nvnTextureFinalize(&g_vp_dt);
    if (r_ok) nvnTextureFinalize(&g_vp_r);
    if (t_ok) nvnTextureFinalize(&g_vp_t);
    if (c_ok) nvnCommandBufferFinalize(&g_vp_cmd);
    if (v_ok) nvnMemoryPoolFinalize(&g_vp_v);
    if (p_ok) nvnMemoryPoolFinalize(&g_vp_p);
    free(pm);
    return ok;
}

static bool gb_test(void *dev, void *queue, void *sync, void *pool, uint8_t *mem,
                    const char **step, uint32_t *got) {
    *step = "side range";
    *got = 0;
    if (!g_o2n_gate.lazy_side) return false;
    uint64_t a = g_o2n_gate.lazy_side + O2N_SIDE_SIZE - GBT_SIZE;
    if (R_FAILED(o2n_commit_svc_map(a, GBT_SIZE))) return false;

    FN(nvnMemoryPoolBuilderSetDevice, void, void *, void *);
    FN(nvnMemoryPoolBuilderSetDefaults, void, void *);
    FN(nvnMemoryPoolBuilderSetStorage, void, void *, void *, size_t);
    FN(nvnMemoryPoolBuilderSetFlags, void, void *, uint32_t);
    FN(nvnMemoryPoolInitialize, bool, void *, const void *);
    FN(nvnMemoryPoolFinalize, void, void *);
    FN(nvnMemoryPoolGetBufferAddress, uint64_t, const void *);
    FN(nvnMemoryPoolMapVirtual, bool, void *, int, const void *);
    FN(nvnMemoryPoolInvalidateMappedRange, void, const void *, ptrdiff_t, size_t);
    FN(nvnTextureBuilderSetDevice, void, void *, void *);
    FN(nvnTextureBuilderSetDefaults, void, void *);
    FN(nvnTextureBuilderSetTarget, void, void *, uint32_t);
    FN(nvnTextureBuilderSetFormat, void, void *, uint32_t);
    FN(nvnTextureBuilderSetSize2D, void, void *, int, int);
    FN(nvnTextureBuilderSetStorage, void, void *, void *, ptrdiff_t);
    FN(nvnTextureInitialize, bool, void *, const void *);
    FN(nvnTextureFinalize, void, void *);
    FN(nvnCommandBufferInitialize, bool, void *, void *);
    FN(nvnCommandBufferFinalize, void, void *);
    FN(nvnCommandBufferAddCommandMemory, void, void *, void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferBeginRecording, void, void *);
    FN(nvnCommandBufferEndRecording, uint64_t, void *);
    FN(nvnCommandBufferCopyBufferToBuffer, void, void *, uint64_t, uint64_t, size_t, int);
    FN(nvnCommandBufferCopyTextureToBuffer, void, void *, const void *, const void *,
       const NvnCopyRegion *, uint64_t, int);
    FN(nvnQueueSubmitCommands, void, void *, int, const uint64_t *);
    FN(nvnQueueFenceSync, void, void *, void *);
    FN(nvnQueueFlush, void, void *);
    FN(nvnSyncWait, int, void *, uint64_t);

    bool ok = false, p_ok = false, v_ok = false, c_ok = false, t_ok = false, r_ok = false;
    uint8_t *pm = (uint8_t *)(uintptr_t)a;
    memset(pm, 0, GBT_SIZE);
    uint32_t *w0 = (uint32_t *)pm;
    uint32_t *w3 = (uint32_t *)(pm + GBT_TEX);
    for (uint32_t i = 0; i < VP_PAGE / 4u; i++) {
        w0[i] = 0x33000000u | i;
        w3[i] = 0x11000000u | i;
    }
    armDCacheFlush(pm, GBT_SIZE);
    memcpy(mem + VP_REF_OFF, pm + GBT_TEX, VP_REF_BYTES);
    armDCacheFlush(mem + VP_REF_OFF, VP_REF_BYTES);

    Blob pb;
    *step = "physical pool give-back";
    nvnMemoryPoolBuilderSetDevice(&pb, dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, pm, GBT_SIZE);
    nvnMemoryPoolBuilderSetFlags(&pb, NVN_POOL_PHYSICAL | NVN_POOL_CPU_NO_ACCESS |
                                     NVN_POOL_GPU_NO_ACCESS | NVN_POOL_COMPRESSIBLE);
    if (!nvnMemoryPoolInitialize(&g_gb_p, &pb)) goto done;
    p_ok = true;
    const NvnPoolHost *ph = &g_nvn.pools[((const NvnPool *)&g_gb_p)->slot - 1u];
    if (ph->gb_bytes != GBT_SIZE - 2u * VP_PAGE) goto done;
    if (!o2n_gb_is_out(&g_o2n_gb, a + VP_PAGE) || o2n_gb_is_out(&g_o2n_gb, a) || o2n_gb_is_out(&g_o2n_gb, a + GBT_TEX))
        goto done;

    *step = "virtual pool defer";
    nvnMemoryPoolBuilderSetDevice(&pb, dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, NULL, GBT_SIZE);
    nvnMemoryPoolBuilderSetFlags(&pb, NVN_POOL_VIRTUAL | NVN_POOL_CPU_NO_ACCESS |
                                     NVN_POOL_GPU_CACHED | NVN_POOL_COMPRESSIBLE);
    if (!nvnMemoryPoolInitialize(&g_gb_v, &pb)) goto done;
    v_ok = true;
    NvnMapRequest req = { (const NvnPool *)&g_gb_p, 0, 0, 0, GBT_SIZE, O2N_NVN_CLASS_DEFAULT };
    if (!nvnMemoryPoolMapVirtual(&g_gb_v, 1, &req)) goto done;
    const NvnPoolHost *vh = &g_nvn.pools[((const NvnPool *)&g_gb_v)->slot - 1u];
    if (vh->vpend != 1) goto done;

    *step = "texture maps upper window";
    if (!nvnCommandBufferInitialize(&g_gb_cmd, dev)) goto done;
    c_ok = true;
    VpRec rec = { queue, sync, pool, &g_gb_cmd, mem, 0,
                  nvnCommandBufferAddCommandMemory, nvnCommandBufferBeginRecording,
                  nvnCommandBufferEndRecording, nvnQueueSubmitCommands, nvnQueueFenceSync,
                  nvnQueueFlush, nvnSyncWait, nvnMemoryPoolInvalidateMappedRange };
    nvnTextureBuilderSetDevice(&g_tb, dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, NVN_FORMAT_RGBA8);
    nvnTextureBuilderSetSize2D(&g_tb, VP_TEX_W, VP_TEX_W);
    nvnTextureBuilderSetStorage(&g_tb, &g_gb_v, (ptrdiff_t)GBT_TEX);
    if (!nvnTextureInitialize(&g_gb_t, &g_tb)) goto done;
    t_ok = true;
    nvnTextureBuilderSetStorage(&g_tb, pool, (ptrdiff_t)VP_REF_OFF);
    if (!nvnTextureInitialize(&g_gb_r, &g_tb)) goto done;
    r_ok = true;

    if (vh->vpend != 1 || o2n_gb_out(&g_o2n_gb, a + GBT_WIN, GBT_WIN) != 0 ||
        o2n_gb_out(&g_o2n_gb, a, GBT_WIN) != GBT_WIN - VP_PAGE)
        goto done;

    uint64_t rba = nvnMemoryPoolGetBufferAddress(pool) + VP_RB_OFF;
    NvnCopyRegion cr = { 0, 0, 0, VP_TEX_W, VP_TEX_W, 1 };
    vp_begin(&rec);
    nvnCommandBufferCopyTextureToBuffer(&g_gb_cmd, &g_gb_t, NULL, &cr, rba + 0x1000u, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_gb_cmd, &g_gb_r, NULL, &cr, rba + 0x1800u, 0);
    if (!vp_run(&rec, 0x1000u, VP_REF_BYTES, 0x11000000u, 0, 0xFF000000u, got) ||
        !vp_same(&rec, 0x1000u, 0x1800u, VP_REF_BYTES, got))
        goto done;

    *step = "fault brings page back";
    uint64_t f0 = __atomic_load_n(&g_o2n_gb.faults, __ATOMIC_RELAXED);
    volatile uint32_t *probe = (volatile uint32_t *)(uintptr_t)(a + VP_PAGE + 0x40u);
    if (*probe != 0u) goto done;
    if (__atomic_load_n(&g_o2n_gb.faults, __ATOMIC_RELAXED) != f0 + 1u) goto done;
    if (o2n_gb_is_out(&g_o2n_gb, a + VP_PAGE)) goto done;

    *step = "buffer address maps rest";
    uint64_t va = nvnMemoryPoolGetBufferAddress(&g_gb_v);
    if (!va || vh->vpend != 0 || o2n_gb_out(&g_o2n_gb, a, GBT_SIZE) != 0) goto done;
    vp_begin(&rec);
    nvnCommandBufferCopyBufferToBuffer(&g_gb_cmd, va, rba, 256u, 0);
    if (!vp_run(&rec, 0, 256u, 0x33000000u, 1u, 0xFFFFFFFFu, got)) goto done;

    *step = "done";
    ok = true;

done:
    if (r_ok) nvnTextureFinalize(&g_gb_r);
    if (t_ok) nvnTextureFinalize(&g_gb_t);
    if (c_ok) nvnCommandBufferFinalize(&g_gb_cmd);
    if (v_ok) nvnMemoryPoolFinalize(&g_gb_v);
    if (p_ok) nvnMemoryPoolFinalize(&g_gb_p);
    if (R_FAILED(o2n_commit_svc_unmap(a, GBT_SIZE)))
        O2N_ERR("NVN self-test: giving the side range's 4 MiB back failed");
    o2n_gb_forget(&g_o2n_gb, a, GBT_SIZE);
    return ok;
}

static bool ximg_test(void *dev, void *queue, void *sync, void *pool, uint8_t *mem,
                      const char **step, uint32_t *got, bool *dsame, uint32_t *dgot) {
    *step = "memory";
    *got = 0;
    *dsame = false;
    *dgot = 0;
    NvSteps nvs = { 0, "" };
    nv_step(&nvs, "before");

    FN(nvnMemoryPoolBuilderSetDevice, void, void *, void *);
    FN(nvnMemoryPoolBuilderSetDefaults, void, void *);
    FN(nvnMemoryPoolBuilderSetStorage, void, void *, void *, size_t);
    FN(nvnMemoryPoolBuilderSetFlags, void, void *, uint32_t);
    FN(nvnMemoryPoolInitialize, bool, void *, const void *);
    FN(nvnMemoryPoolFinalize, void, void *);
    FN(nvnMemoryPoolGetBufferAddress, uint64_t, const void *);
    FN(nvnMemoryPoolInvalidateMappedRange, void, const void *, ptrdiff_t, size_t);
    FN(nvnTextureBuilderSetDevice, void, void *, void *);
    FN(nvnTextureBuilderSetDefaults, void, void *);
    FN(nvnTextureBuilderSetTarget, void, void *, uint32_t);
    FN(nvnTextureBuilderSetFormat, void, void *, uint32_t);
    FN(nvnTextureBuilderSetSize2D, void, void *, int, int);
    FN(nvnTextureBuilderSetStorage, void, void *, void *, ptrdiff_t);
    FN(nvnTextureInitialize, bool, void *, const void *);
    FN(nvnTextureFinalize, void, void *);
    FN(nvnCommandBufferInitialize, bool, void *, void *);
    FN(nvnCommandBufferFinalize, void, void *);
    FN(nvnCommandBufferAddCommandMemory, void, void *, void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferBeginRecording, void, void *);
    FN(nvnCommandBufferEndRecording, uint64_t, void *);
    FN(nvnCommandBufferCopyTextureToBuffer, void, void *, const void *, const void *,
       const NvnCopyRegion *, uint64_t, int);
    FN(nvnQueueSubmitCommands, void, void *, int, const uint64_t *);
    FN(nvnQueueFenceSync, void, void *, void *);
    FN(nvnQueueFlush, void, void *);
    FN(nvnSyncWait, int, void *, uint64_t);

    uint8_t *xm = (uint8_t *)memalign(VP_PAGE, VP_SIZE);
    if (!xm) return false;
    memcpy(xm, mem + VP_REF_OFF, VP_REF_BYTES);
    memcpy(xm + VP_PAGE, mem + VP_REF_OFF, VP_REF_BYTES);
    armDCacheFlush(xm, VP_SIZE);

    bool ok = false, p_ok = false, c_ok = false, t_ok = false, r_ok = false;
    bool dt_ok = false, dr_ok = false;
    Blob pb;

    *step = "pool";
    nvnMemoryPoolBuilderSetDevice(&pb, dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, xm, VP_SIZE);
    nvnMemoryPoolBuilderSetFlags(&pb, NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED);
    g_nvn_force_noimage = 1;
    if (!nvnMemoryPoolInitialize(&g_xi_p, &pb)) goto done;
    p_ok = true;

    *step = "color texture";
    nvnTextureBuilderSetDevice(&g_tb, dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, NVN_FORMAT_RGBA8);
    nvnTextureBuilderSetSize2D(&g_tb, VP_TEX_W, VP_TEX_W);
    nvnTextureBuilderSetStorage(&g_tb, &g_xi_p, 0);
    t_ok = nvnTextureInitialize(&g_xi_t, &g_tb);
    g_nvn_force_noimage = 0;

    uint32_t slot = ((const NvnPool *)&g_xi_p)->slot;
    const NvnPoolHost *xh = &g_nvn.pools[slot - 1u];
    bool custom = (xh->ximg != NULL) || (xh->ranges && xh->ranges->ximg != NULL);
    O2N_INFO("NVN self-test: ximg pool %u early=%u taken=%u noimage=%u init=%u custom=%u",
             slot, (unsigned)xh->premap, (unsigned)xh->mb, (unsigned)xh->noimage,
             (unsigned)t_ok, (unsigned)custom);
    nv_step(&nvs, "color");
    if (!t_ok || !custom) goto done;

    *step = "ref color";
    nvnTextureBuilderSetStorage(&g_tb, pool, (ptrdiff_t)VP_REF_OFF);
    if (!nvnTextureInitialize(&g_xi_r, &g_tb)) goto done;
    r_ok = true;

    if (!nvnCommandBufferInitialize(&g_xi_cmd, dev)) goto done;
    c_ok = true;
    VpRec rec = { queue, sync, pool, &g_xi_cmd, mem, 0,
                  nvnCommandBufferAddCommandMemory, nvnCommandBufferBeginRecording,
                  nvnCommandBufferEndRecording, nvnQueueSubmitCommands, nvnQueueFenceSync,
                  nvnQueueFlush, nvnSyncWait, nvnMemoryPoolInvalidateMappedRange };
    uint64_t rba = nvnMemoryPoolGetBufferAddress(pool) + VP_RB_OFF;
    NvnCopyRegion cr = { 0, 0, 0, VP_TEX_W, VP_TEX_W, 1 };
    vp_begin(&rec);
    nvnCommandBufferCopyTextureToBuffer(&g_xi_cmd, &g_xi_t, NULL, &cr, rba + 0x1000u, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_xi_cmd, &g_xi_r, NULL, &cr, rba + 0x1800u, 0);
    if (!vp_run(&rec, 0x1000u, VP_REF_BYTES, 0x11000000u, 0, 0xFF000000u, got) ||
        !vp_same(&rec, 0x1000u, 0x1800u, VP_REF_BYTES, got))
        goto done;

    if (g_nvn_vp_rekind != 1) {
        *step = "done (no depth texture: depth kinds failed the virtual pool test)";
        ok = true;
        goto done;
    }

    *step = "depth texture";
    nvnTextureBuilderSetFormat(&g_tb, FMT_DEPTH24_STENCIL8);
    nvnTextureBuilderSetStorage(&g_tb, &g_xi_p, (ptrdiff_t)VP_PAGE);
    if (!nvnTextureInitialize(&g_xi_dt, &g_tb)) goto done;
    dt_ok = true;
    nv_step(&nvs, "depth");
    nvnTextureBuilderSetStorage(&g_tb, pool, (ptrdiff_t)(VP_REF_OFF + VP_PAGE));
    if (!nvnTextureInitialize(&g_xi_dr, &g_tb)) goto done;
    dr_ok = true;

    vp_begin(&rec);
    nvnCommandBufferCopyTextureToBuffer(&g_xi_cmd, &g_xi_dt, NULL, &cr, rba + 0x1000u, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_xi_cmd, &g_xi_dr, NULL, &cr, rba + 0x1800u, 0);
    if (!vp_run(&rec, 0x1000u, VP_REF_BYTES, 0, 0, 0, dgot)) goto done;
    *dsame = vp_same(&rec, 0x1000u, 0x1800u, VP_REF_BYTES, dgot);
    *step = "done";
    ok = true;

done:
    g_nvn_force_noimage = 0;
    if (dr_ok) nvnTextureFinalize(&g_xi_dr);
    if (dt_ok) nvnTextureFinalize(&g_xi_dt);
    if (r_ok) nvnTextureFinalize(&g_xi_r);
    if (t_ok) nvnTextureFinalize(&g_xi_t);
    if (c_ok) nvnCommandBufferFinalize(&g_xi_cmd);
    if (p_ok) nvnMemoryPoolFinalize(&g_xi_p);
    nv_step(&nvs, "after");
    O2N_INFO_LONG("NVN self-test: GPU driver memory (GetStatus, KiB) for image mappings of the runtime's own over 128 KiB: %s",
                  nvs.text);
    free(xm);
    return ok;
}

static bool ximg_offpage_test(void *dev, void *queue, void *sync, void *pool, uint8_t *mem,
                              const char **step, uint32_t *got) {
    *step = "memory";
    *got = 0;
    FN(nvnMemoryPoolBuilderSetDevice, void, void *, void *);
    FN(nvnMemoryPoolBuilderSetDefaults, void, void *);
    FN(nvnMemoryPoolBuilderSetStorage, void, void *, void *, size_t);
    FN(nvnMemoryPoolBuilderSetFlags, void, void *, uint32_t);
    FN(nvnMemoryPoolInitialize, bool, void *, const void *);
    FN(nvnMemoryPoolFinalize, void, void *);
    FN(nvnMemoryPoolGetBufferAddress, uint64_t, const void *);
    FN(nvnMemoryPoolInvalidateMappedRange, void, const void *, ptrdiff_t, size_t);
    FN(nvnTextureBuilderSetDevice, void, void *, void *);
    FN(nvnTextureBuilderSetDefaults, void, void *);
    FN(nvnTextureBuilderSetTarget, void, void *, uint32_t);
    FN(nvnTextureBuilderSetFormat, void, void *, uint32_t);
    FN(nvnTextureBuilderSetSize2D, void, void *, int, int);
    FN(nvnTextureBuilderSetStorage, void, void *, void *, ptrdiff_t);
    FN(nvnTextureInitialize, bool, void *, const void *);
    FN(nvnTextureFinalize, void, void *);
    FN(nvnCommandBufferInitialize, bool, void *, void *);
    FN(nvnCommandBufferFinalize, void, void *);
    FN(nvnCommandBufferAddCommandMemory, void, void *, void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferBeginRecording, void, void *);
    FN(nvnCommandBufferEndRecording, uint64_t, void *);
    FN(nvnCommandBufferSetRenderTargets, void, void *, int, const void *const *,
       const void *const *, const void *, const void *);
    FN(nvnCommandBufferClearDepthStencil, void, void *, float, bool, int, int);
    FN(nvnCommandBufferCopyTextureToBuffer, void, void *, const void *, const void *,
       const NvnCopyRegion *, uint64_t, int);
    FN(nvnQueueSubmitCommands, void, void *, int, const uint64_t *);
    FN(nvnQueueFenceSync, void, void *, void *);
    FN(nvnQueueFlush, void, void *);
    FN(nvnSyncWait, int, void *, uint64_t);

    uint8_t *om = (uint8_t *)memalign(VP_PAGE, VP_SIZE);
    if (!om) return false;
    memset(om, 0, VP_SIZE);
    memcpy(om, mem + VP_REF_OFF, VP_REF_BYTES);
    memcpy(om + OP_LAST_OFF, mem + VP_REF_OFF, VP_REF_BYTES);
    armDCacheFlush(om, VP_SIZE);

    bool ok = false, p_ok = false, c0_ok = false, c1_ok = false;
    bool ref_ok = false, d_ok = false, refd_ok = false, cmd_ok = false;
    Blob pb;

    *step = "pool";
    nvnMemoryPoolBuilderSetDevice(&pb, dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, om, VP_SIZE);
    nvnMemoryPoolBuilderSetFlags(&pb, NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED);
    g_nvn_force_noimage = 1;
    if (!nvnMemoryPoolInitialize(&g_op_p, &pb)) goto done;
    p_ok = true;

    nvnTextureBuilderSetDevice(&g_tb, dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, NVN_FORMAT_RGBA8);
    nvnTextureBuilderSetSize2D(&g_tb, VP_TEX_W, VP_TEX_W);
    nvnTextureBuilderSetStorage(&g_tb, &g_op_p, 0);
    c0_ok = nvnTextureInitialize(&g_op_c0, &g_tb);
    nvnTextureBuilderSetStorage(&g_tb, &g_op_p, (ptrdiff_t)OP_LAST_OFF);
    c1_ok = nvnTextureInitialize(&g_op_c1, &g_tb);
    g_nvn_force_noimage = 0;

    uint32_t slot = ((const NvnPool *)&g_op_p)->slot;
    const NvnPoolHost *xh = &g_nvn.pools[slot - 1u];
    bool custom = (xh->ximg != NULL) || (xh->ranges && xh->ranges->ximg != NULL);
    O2N_INFO("NVN self-test: off-page pool %u early=%u taken=%u init=%u/%u custom=%u",
             slot, (unsigned)xh->premap, (unsigned)xh->mb,
             (unsigned)c0_ok, (unsigned)c1_ok, (unsigned)custom);
    if (!c0_ok || !c1_ok || !custom) goto done;

    nvnTextureBuilderSetStorage(&g_tb, pool, (ptrdiff_t)VP_REF_OFF);
    if (!nvnTextureInitialize(&g_op_ref, &g_tb)) goto done;
    ref_ok = true;
    nvnTextureBuilderSetFormat(&g_tb, FMT_DEPTH24_STENCIL8);
    nvnTextureBuilderSetStorage(&g_tb, &g_op_p, (ptrdiff_t)OP_DEP_OFF);
    if (!nvnTextureInitialize(&g_op_d, &g_tb)) goto done;
    d_ok = true;
    nvnTextureBuilderSetStorage(&g_tb, pool, (ptrdiff_t)(VP_REF_OFF + VP_PAGE));
    if (!nvnTextureInitialize(&g_op_refd, &g_tb)) goto done;
    refd_ok = true;
    if (!nvnCommandBufferInitialize(&g_op_cmd, dev)) goto done;
    cmd_ok = true;

    VpRec rec = { queue, sync, pool, &g_op_cmd, mem, 0,
                  nvnCommandBufferAddCommandMemory, nvnCommandBufferBeginRecording,
                  nvnCommandBufferEndRecording, nvnQueueSubmitCommands, nvnQueueFenceSync,
                  nvnQueueFlush, nvnSyncWait, nvnMemoryPoolInvalidateMappedRange };
    uint64_t rba = nvnMemoryPoolGetBufferAddress(pool) + VP_RB_OFF;

    *step = "clear depth";
    vp_begin(&rec);
    const void *dt = &g_op_d;
    nvnCommandBufferSetRenderTargets(&g_op_cmd, 0, NULL, NULL, dt, NULL);
    nvnCommandBufferClearDepthStencil(&g_op_cmd, 1.0f, true, 0x5A, 0xFF);
    dt = &g_op_refd;
    nvnCommandBufferSetRenderTargets(&g_op_cmd, 0, NULL, NULL, dt, NULL);
    nvnCommandBufferClearDepthStencil(&g_op_cmd, 1.0f, true, 0x5A, 0xFF);
    if (!vp_run(&rec, 0, 0, 0, 0, 0, got)) goto done;

    *step = "copy and compare";
    NvnCopyRegion cr = { 0, 0, 0, VP_TEX_W, VP_TEX_W, 1 };
    vp_begin(&rec);
    nvnCommandBufferCopyTextureToBuffer(&g_op_cmd, &g_op_ref, NULL, &cr, rba, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_op_cmd, &g_op_d, NULL, &cr, rba + 0x1000u, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_op_cmd, &g_op_refd, NULL, &cr, rba + 0x1400u, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_op_cmd, &g_op_c0, NULL, &cr, rba + 0x1800u, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_op_cmd, &g_op_c1, NULL, &cr, rba + 0x1C00u, 0);
    if (!vp_run(&rec, 0, VP_REF_BYTES, 0x11000000u, 0, 0xFF000000u, got)) goto done;
    if (*(const uint32_t *)(mem + VP_RB_OFF + 0x1000u) == 0u) goto done;
    if (!vp_same(&rec, 0x1000u, 0x1400u, VP_REF_BYTES, got)) goto done;
    if (!vp_same(&rec, 0x1800u, 0, VP_REF_BYTES, got)) goto done;
    if (!vp_same(&rec, 0x1C00u, 0, VP_REF_BYTES, got)) goto done;
    *step = "done";
    ok = true;

done:
    g_nvn_force_noimage = 0;
    if (cmd_ok) nvnCommandBufferFinalize(&g_op_cmd);
    if (refd_ok) nvnTextureFinalize(&g_op_refd);
    if (d_ok) nvnTextureFinalize(&g_op_d);
    if (ref_ok) nvnTextureFinalize(&g_op_ref);
    if (c1_ok) nvnTextureFinalize(&g_op_c1);
    if (c0_ok) nvnTextureFinalize(&g_op_c0);
    if (p_ok) nvnMemoryPoolFinalize(&g_op_p);
    free(om);
    return ok;
}

static bool shader_pool_test(void *dev, void *queue, void *sync, void *pool, uint8_t *mem,
                             const char **step, uint32_t *got) {
    *step = "memory";
    *got = 0;
    FN(nvnMemoryPoolBuilderSetDevice, void, void *, void *);
    FN(nvnMemoryPoolBuilderSetDefaults, void, void *);
    FN(nvnMemoryPoolBuilderSetStorage, void, void *, void *, size_t);
    FN(nvnMemoryPoolBuilderSetFlags, void, void *, uint32_t);
    FN(nvnMemoryPoolInitialize, bool, void *, const void *);
    FN(nvnMemoryPoolFinalize, void, void *);
    FN(nvnMemoryPoolGetBufferAddress, uint64_t, const void *);
    FN(nvnMemoryPoolInvalidateMappedRange, void, const void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferInitialize, bool, void *, void *);
    FN(nvnCommandBufferFinalize, void, void *);
    FN(nvnCommandBufferAddCommandMemory, void, void *, void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferBeginRecording, void, void *);
    FN(nvnCommandBufferEndRecording, uint64_t, void *);
    FN(nvnCommandBufferCopyBufferToBuffer, void, void *, uint64_t, uint64_t, size_t, int);
    FN(nvnQueueSubmitCommands, void, void *, int, const uint64_t *);
    FN(nvnQueueFenceSync, void, void *, void *);
    FN(nvnQueueFlush, void, void *);
    FN(nvnSyncWait, int, void *, uint64_t);

    uint8_t *sm = (uint8_t *)memalign(0x1000u, SP_SIZE);
    if (!sm) return false;
    uint32_t *w = (uint32_t *)(sm + SP_OFF);
    for (uint32_t i = 0; i < SP_BYTES / 4u; i++) w[i] = 0x5C000000u + i;
    armDCacheFlush(sm, SP_SIZE);

    bool ok = false, p_ok = false, c_ok = false;
    Blob pb;
    *step = "pool";
    nvnMemoryPoolBuilderSetDevice(&pb, dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, sm, SP_SIZE);
    nvnMemoryPoolBuilderSetFlags(&pb, NVN_POOL_SHADER_CODE | NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED);
    if (!nvnMemoryPoolInitialize(&g_sp_p, &pb)) goto done;
    p_ok = true;
    uint64_t sa = nvnMemoryPoolGetBufferAddress(&g_sp_p);
    if (sa < NVN_SHADER_POOL_LO || sa >= NVN_SHADER_POOL_HI) goto done;

    if (!nvnCommandBufferInitialize(&g_sp_cmd, dev)) goto done;
    c_ok = true;
    VpRec rec = { queue, sync, pool, &g_sp_cmd, mem, 0,
                  nvnCommandBufferAddCommandMemory, nvnCommandBufferBeginRecording,
                  nvnCommandBufferEndRecording, nvnQueueSubmitCommands, nvnQueueFenceSync,
                  nvnQueueFlush, nvnSyncWait, nvnMemoryPoolInvalidateMappedRange };
    uint64_t rba = nvnMemoryPoolGetBufferAddress(pool) + VP_RB_OFF;
    *step = "copy";
    vp_begin(&rec);
    nvnCommandBufferCopyBufferToBuffer(&g_sp_cmd, sa + SP_OFF, rba + 0x1000u, SP_BYTES, 0);
    if (!vp_run(&rec, 0x1000u, SP_BYTES, 0x5C000000u, 1u, 0xFFFFFFFFu, got)) goto done;
    *step = "done";
    ok = true;

done:
    if (c_ok) nvnCommandBufferFinalize(&g_sp_cmd);
    if (p_ok) nvnMemoryPoolFinalize(&g_sp_p);
    free(sm);
    return ok;
}

static bool cut_test(void *dev, void *queue, void *sync, void *pool, uint8_t *mem,
                     bool cpu, const char **step, uint32_t *got) {
    *step = "memory";
    *got = 0;
    uint32_t keep = o2n_nvn_texture_size();
    FN(nvnMemoryPoolBuilderSetDevice, void, void *, void *);
    FN(nvnMemoryPoolBuilderSetDefaults, void, void *);
    FN(nvnMemoryPoolBuilderSetStorage, void, void *, void *, size_t);
    FN(nvnMemoryPoolBuilderSetFlags, void, void *, uint32_t);
    FN(nvnMemoryPoolInitialize, bool, void *, const void *);
    FN(nvnMemoryPoolFinalize, void, void *);
    FN(nvnMemoryPoolGetBufferAddress, uint64_t, const void *);
    FN(nvnMemoryPoolInvalidateMappedRange, void, const void *, ptrdiff_t, size_t);
    FN(nvnTextureBuilderSetDevice, void, void *, void *);
    FN(nvnTextureBuilderSetDefaults, void, void *);
    FN(nvnTextureBuilderSetTarget, void, void *, uint32_t);
    FN(nvnTextureBuilderSetFormat, void, void *, uint32_t);
    FN(nvnTextureBuilderSetSize2D, void, void *, int, int);
    FN(nvnTextureBuilderSetLevels, void, void *, int);
    FN(nvnTextureBuilderSetStorage, void, void *, void *, ptrdiff_t);
    FN(nvnTextureInitialize, bool, void *, const void *);
    FN(nvnTextureFinalize, void, void *);
    FN(nvnTextureViewSetDefaults, void, void *);
    FN(nvnTextureViewSetLevels, void, void *, int, int);
    FN(nvnCommandBufferInitialize, bool, void *, void *);
    FN(nvnCommandBufferFinalize, void, void *);
    FN(nvnCommandBufferAddCommandMemory, void, void *, void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferBeginRecording, void, void *);
    FN(nvnCommandBufferEndRecording, uint64_t, void *);
    FN(nvnCommandBufferCopyTextureToBuffer, void, void *, const void *, const void *,
       const NvnCopyRegion *, uint64_t, int);
    FN(nvnQueueSubmitCommands, void, void *, int, const uint64_t *);
    FN(nvnQueueFenceSync, void, void *, void *);
    FN(nvnQueueFlush, void, void *);
    FN(nvnSyncWait, int, void *, uint64_t);

    uint8_t *ma = (uint8_t *)memalign(VP_PAGE, CUT_POOL);
    uint8_t *mb = (uint8_t *)memalign(VP_PAGE, CUT_POOL);
    if (!ma || !mb) { free(ma); free(mb); return false; }
    uint32_t seed = 0x9E3779B9u;
    for (uint32_t i = 0; i < CUT_POOL / 4u; i++) ((uint32_t *)ma)[i] = remake_word(&seed);
    memcpy(mb, ma, CUT_POOL);
    armDCacheFlush(ma, CUT_POOL);
    armDCacheFlush(mb, CUT_POOL);

    bool ok = false, pa_ok = false, pb_ok = false, tw_ok = false, tc_ok = false, c_ok = false;
    uint32_t flags = cpu ? (NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED | NVN_POOL_SHADER_CODE)
                         : (NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_CACHED);
    Blob pb;
    *step = "pools";
    nvnMemoryPoolBuilderSetDevice(&pb, dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, ma, CUT_POOL);
    nvnMemoryPoolBuilderSetFlags(&pb, flags);
    if (!nvnMemoryPoolInitialize(&g_ct_pa, &pb)) goto done;
    pa_ok = true;
    nvnMemoryPoolBuilderSetStorage(&pb, mb, CUT_POOL);
    if (!nvnMemoryPoolInitialize(&g_ct_pb, &pb)) goto done;
    pb_ok = true;

    *step = "whole texture";
    o2n_nvn_set_texture_size(0);
    nvnTextureBuilderSetDevice(&g_tb, dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, FMT_BC1_RGBA);
    nvnTextureBuilderSetSize2D(&g_tb, CUT_W, CUT_W);
    nvnTextureBuilderSetLevels(&g_tb, 2);
    nvnTextureBuilderSetStorage(&g_tb, &g_ct_pa, 0);
    if (!nvnTextureInitialize(&g_ct_tw, &g_tb)) goto done;
    tw_ok = true;

    *step = "cut texture";
    o2n_nvn_set_texture_size(CUT_W / 2);
    g_nvn_cut_test = 3;
    nvnTextureBuilderSetStorage(&g_tb, &g_ct_pb, 0);
    tc_ok = nvnTextureInitialize(&g_ct_tc, &g_tb);
    g_nvn_cut_test = 0;
    o2n_nvn_set_texture_size(keep);
    if (!tc_ok || ((const NvnTex *)&g_ct_tc)->cut != 1) goto done;

    if (!nvnCommandBufferInitialize(&g_ct_cmd, dev)) goto done;
    c_ok = true;
    VpRec rec = { queue, sync, pool, &g_ct_cmd, mem, 0,
                  nvnCommandBufferAddCommandMemory, nvnCommandBufferBeginRecording,
                  nvnCommandBufferEndRecording, nvnQueueSubmitCommands, nvnQueueFenceSync,
                  nvnQueueFlush, nvnSyncWait, nvnMemoryPoolInvalidateMappedRange };
    uint64_t rba = nvnMemoryPoolGetBufferAddress(pool) + VP_RB_OFF;
    Blob vw;
    nvnTextureViewSetDefaults(&vw);
    nvnTextureViewSetLevels(&vw, 1, 1);
    NvnCopyRegion cr = { 0, 0, 0, CUT_W / 2, CUT_W / 2, 1 };
    *step = "compare level 1";
    vp_begin(&rec);
    nvnCommandBufferCopyTextureToBuffer(&g_ct_cmd, &g_ct_tw, &vw, &cr, rba, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_ct_cmd, &g_ct_tc, &vw, &cr, rba + 0x1000u, 0);
    if (!vp_run(&rec, 0, CUT_L1_BYTES, 0, 0, 0, got)) goto done;
    if (*(const uint32_t *)(mem + VP_RB_OFF) == 0u) goto done;
    if (!vp_same(&rec, 0, 0x1000u, CUT_L1_BYTES, got)) goto done;
    *step = "done";
    ok = true;

done:
    g_nvn_cut_test = 0;
    o2n_nvn_set_texture_size(keep);
    if (c_ok) nvnCommandBufferFinalize(&g_ct_cmd);
    if (tc_ok) nvnTextureFinalize(&g_ct_tc);
    if (tw_ok) nvnTextureFinalize(&g_ct_tw);
    if (pb_ok) nvnMemoryPoolFinalize(&g_ct_pb);
    if (pa_ok) nvnMemoryPoolFinalize(&g_ct_pa);
    free(mb);
    free(ma);
    return ok;
}

static bool remake_test(void *dev, void *queue, void *sync, void *pool, uint8_t *mem,
                        const char **step, uint32_t *got) {
    *step = "memory";
    *got = 0;
    uint32_t keep = o2n_nvn_texture_size();
    FN(nvnMemoryPoolBuilderSetDevice, void, void *, void *);
    FN(nvnMemoryPoolBuilderSetDefaults, void, void *);
    FN(nvnMemoryPoolBuilderSetStorage, void, void *, void *, size_t);
    FN(nvnMemoryPoolBuilderSetFlags, void, void *, uint32_t);
    FN(nvnMemoryPoolInitialize, bool, void *, const void *);
    FN(nvnMemoryPoolFinalize, void, void *);
    FN(nvnMemoryPoolGetBufferAddress, uint64_t, const void *);
    FN(nvnMemoryPoolInvalidateMappedRange, void, const void *, ptrdiff_t, size_t);
    FN(nvnTextureBuilderSetDevice, void, void *, void *);
    FN(nvnTextureBuilderSetDefaults, void, void *);
    FN(nvnTextureBuilderSetTarget, void, void *, uint32_t);
    FN(nvnTextureBuilderSetFormat, void, void *, uint32_t);
    FN(nvnTextureBuilderSetSize2D, void, void *, int, int);
    FN(nvnTextureBuilderSetLevels, void, void *, int);
    FN(nvnTextureBuilderSetStorage, void, void *, void *, ptrdiff_t);
    FN(nvnTextureInitialize, bool, void *, const void *);
    FN(nvnTextureFinalize, void, void *);
    FN(nvnCommandBufferInitialize, bool, void *, void *);
    FN(nvnCommandBufferFinalize, void, void *);
    FN(nvnCommandBufferAddCommandMemory, void, void *, void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferBeginRecording, void, void *);
    FN(nvnCommandBufferEndRecording, uint64_t, void *);
    FN(nvnCommandBufferCopyTextureToBuffer, void, void *, const void *, const void *,
       const NvnCopyRegion *, uint64_t, int);
    FN(nvnQueueSubmitCommands, void, void *, int, const uint64_t *);
    FN(nvnQueueFenceSync, void, void *, void *);
    FN(nvnQueueFlush, void, void *);
    FN(nvnSyncWait, int, void *, uint64_t);

    uint8_t *m = (uint8_t *)memalign(VP_PAGE, CUT_POOL * 2u);
    if (!m) return false;
    uint32_t seed = 0x7F4A7C15u;
    for (uint32_t i = 0; i < CUT_POOL / 4u; i++) ((uint32_t *)m)[i] = remake_word(&seed);
    memcpy(m + CUT_POOL, m, CUT_POOL);
    armDCacheFlush(m, CUT_POOL * 2u);

    bool ok = false, pa_ok = false, pb_ok = false, ta_ok = false, tb_ok = false, c_ok = false;
    Blob pb;
    o2n_nvn_set_texture_size(0);
    nvnMemoryPoolBuilderSetDevice(&pb, dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, m, CUT_POOL);
    nvnMemoryPoolBuilderSetFlags(&pb, NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_CACHED);
    if (!nvnMemoryPoolInitialize(&g_rm_pa, &pb)) goto done;
    pa_ok = true;
    nvnTextureBuilderSetDevice(&g_tb, dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, FMT_BC1_RGBA);
    nvnTextureBuilderSetSize2D(&g_tb, REMAKE_W, REMAKE_W);
    nvnTextureBuilderSetLevels(&g_tb, 1);
    nvnTextureBuilderSetStorage(&g_tb, &g_rm_pa, 0);
    if (!nvnTextureInitialize(&g_rm_ta, &g_tb)) goto done;
    ta_ok = true;
    if (memcmp(m, m + CUT_POOL, REMAKE_BYTES) == 0) {
        *step = "init did not convert";
        goto done;
    }
    nvnTextureFinalize(&g_rm_ta); ta_ok = false;
    nvnMemoryPoolFinalize(&g_rm_pa); pa_ok = false;
    if (memcmp(m, m + CUT_POOL, REMAKE_BYTES) != 0) {
        *step = "finalize did not restore";
        goto done;
    }
    *step = "recreate";
    nvnMemoryPoolBuilderSetStorage(&pb, m, CUT_POOL);
    if (!nvnMemoryPoolInitialize(&g_rm_pa, &pb)) goto done;
    pa_ok = true;
    nvnMemoryPoolBuilderSetStorage(&pb, m + CUT_POOL, CUT_POOL);
    if (!nvnMemoryPoolInitialize(&g_rm_pb, &pb)) goto done;
    pb_ok = true;
    nvnTextureBuilderSetStorage(&g_tb, &g_rm_pa, 0);
    if (!nvnTextureInitialize(&g_rm_ta, &g_tb)) goto done;
    ta_ok = true;
    nvnTextureBuilderSetStorage(&g_tb, &g_rm_pb, 0);
    if (!nvnTextureInitialize(&g_rm_tb, &g_tb)) goto done;
    tb_ok = true;
    if (!nvnCommandBufferInitialize(&g_rm_cmd, dev)) goto done;
    c_ok = true;

    VpRec rec = { queue, sync, pool, &g_rm_cmd, mem, 0,
                  nvnCommandBufferAddCommandMemory, nvnCommandBufferBeginRecording,
                  nvnCommandBufferEndRecording, nvnQueueSubmitCommands, nvnQueueFenceSync,
                  nvnQueueFlush, nvnSyncWait, nvnMemoryPoolInvalidateMappedRange };
    uint64_t rba = nvnMemoryPoolGetBufferAddress(pool) + VP_RB_OFF;
    NvnCopyRegion cr = { 0, 0, 0, REMAKE_W, REMAKE_W, 1 };
    vp_begin(&rec);
    nvnCommandBufferCopyTextureToBuffer(&g_rm_cmd, &g_rm_ta, NULL, &cr, rba, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_rm_cmd, &g_rm_tb, NULL, &cr, rba + 0x1000u, 0);
    if (!vp_run(&rec, 0, REMAKE_BYTES, 0, 0, 0, got)) goto done;
    if (*(const uint32_t *)(mem + VP_RB_OFF) == 0u) goto done;
    if (!vp_same(&rec, 0, 0x1000u, REMAKE_BYTES, got)) goto done;
    *step = "done";
    ok = true;

done:
    o2n_nvn_set_texture_size(keep);
    if (c_ok) nvnCommandBufferFinalize(&g_rm_cmd);
    if (tb_ok) nvnTextureFinalize(&g_rm_tb);
    if (ta_ok) nvnTextureFinalize(&g_rm_ta);
    if (pb_ok) nvnMemoryPoolFinalize(&g_rm_pb);
    if (pa_ok) nvnMemoryPoolFinalize(&g_rm_pa);
    free(m);
    return ok;
}

static bool rawinit_test(void *dev, void *queue, void *sync, void *pool, uint8_t *mem,
                         const char **step, uint32_t *got) {
    *step = "memory";
    *got = 0;
    uint32_t keep = o2n_nvn_texture_size();
    FN(nvnMemoryPoolBuilderSetDevice, void, void *, void *);
    FN(nvnMemoryPoolBuilderSetDefaults, void, void *);
    FN(nvnMemoryPoolBuilderSetStorage, void, void *, void *, size_t);
    FN(nvnMemoryPoolBuilderSetFlags, void, void *, uint32_t);
    FN(nvnMemoryPoolInitialize, bool, void *, const void *);
    FN(nvnMemoryPoolFinalize, void, void *);
    FN(nvnMemoryPoolFlushMappedRange, void, const void *, ptrdiff_t, size_t);
    FN(nvnMemoryPoolGetBufferAddress, uint64_t, const void *);
    FN(nvnMemoryPoolInvalidateMappedRange, void, const void *, ptrdiff_t, size_t);
    FN(nvnTextureBuilderSetDevice, void, void *, void *);
    FN(nvnTextureBuilderSetDefaults, void, void *);
    FN(nvnTextureBuilderSetTarget, void, void *, uint32_t);
    FN(nvnTextureBuilderSetFormat, void, void *, uint32_t);
    FN(nvnTextureBuilderSetSize2D, void, void *, int, int);
    FN(nvnTextureBuilderSetLevels, void, void *, int);
    FN(nvnTextureBuilderSetStorage, void, void *, void *, ptrdiff_t);
    FN(nvnTextureInitialize, bool, void *, const void *);
    FN(nvnTextureFinalize, void, void *);
    FN(nvnCommandBufferInitialize, bool, void *, void *);
    FN(nvnCommandBufferFinalize, void, void *);
    FN(nvnCommandBufferAddCommandMemory, void, void *, void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferBeginRecording, void, void *);
    FN(nvnCommandBufferEndRecording, uint64_t, void *);
    FN(nvnCommandBufferCopyTextureToBuffer, void, void *, const void *, const void *,
       const NvnCopyRegion *, uint64_t, int);
    FN(nvnQueueSubmitCommands, void, void *, int, const uint64_t *);
    FN(nvnQueueFenceSync, void, void *, void *);
    FN(nvnQueueFlush, void, void *);
    FN(nvnSyncWait, int, void *, uint64_t);

    uint8_t *pa = (uint8_t *)memalign(VP_PAGE, CUT_POOL);
    uint8_t *pf = (uint8_t *)memalign(VP_PAGE, CUT_POOL);
    uint8_t *orig = (uint8_t *)malloc(CUT_POOL);
    if (!pa || !pf || !orig) { free(pa); free(pf); free(orig); return false; }
    uint32_t seed = 0x2545F491u;
    for (uint32_t i = 0; i < CUT_POOL / 4u; i++) ((uint32_t *)orig)[i] = remake_word(&seed);
    memcpy(pa, orig, CUT_POOL);
    memset(pf, 0, CUT_POOL);
    armDCacheFlush(pa, CUT_POOL);
    armDCacheFlush(pf, CUT_POOL);

    bool ok = false, pa_ok = false, pf_ok = false, ta_ok = false, tf_ok = false, c_ok = false;
    Blob pb;
    o2n_nvn_set_texture_size(0);
    nvnMemoryPoolBuilderSetDevice(&pb, dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, pa, CUT_POOL);
    nvnMemoryPoolBuilderSetFlags(&pb, NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED);
    if (!nvnMemoryPoolInitialize(&g_rm_pa, &pb)) goto done;
    pa_ok = true;
    nvnMemoryPoolBuilderSetStorage(&pb, pf, CUT_POOL);
    if (!nvnMemoryPoolInitialize(&g_rm_pb, &pb)) goto done;
    pf_ok = true;

    nvnTextureBuilderSetDevice(&g_tb, dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, FMT_BC1_RGBA);
    nvnTextureBuilderSetSize2D(&g_tb, REMAKE_W, REMAKE_W);
    nvnTextureBuilderSetLevels(&g_tb, 1);
    nvnTextureBuilderSetStorage(&g_tb, &g_rm_pa, 0);
    if (!nvnTextureInitialize(&g_rm_ta, &g_tb)) goto done;
    ta_ok = true;
    if (memcmp(pa, orig, REMAKE_BYTES) == 0) {
        *step = "init did not convert";
        goto done;
    }

    *step = "write after init and flush";
    nvnTextureBuilderSetStorage(&g_tb, &g_rm_pb, 0);
    if (!nvnTextureInitialize(&g_rm_tb, &g_tb)) goto done;
    tf_ok = true;
    memcpy(pf, orig, CUT_POOL);
    armDCacheFlush(pf, CUT_POOL);
    nvnMemoryPoolFlushMappedRange(&g_rm_pb, 0, CUT_POOL);
    if (memcmp(pa, pf, REMAKE_BYTES) != 0) goto done;

    *step = "flat reinit";
    uint8_t *flat = pa + CUT_POOL / 2u;
    flat_fill(flat, CUT_POOL / 2u, 1024u, 0x6DB6DB6Du, 0x11111111u, 0x22222222u);
    Blob tf;
    nvnTextureBuilderSetSize2D(&g_tb, 256, 256);
    nvnTextureBuilderSetStorage(&g_tb, &g_rm_pa, (ptrdiff_t)(CUT_POOL / 2u));
    if (nvnTextureInitialize(&tf, &g_tb)) nvnTextureFinalize(&tf);

    *step = "GPU copy compare";
    if (!nvnCommandBufferInitialize(&g_rm_cmd, dev)) goto done;
    c_ok = true;
    VpRec rec = { queue, sync, pool, &g_rm_cmd, mem, 0,
                  nvnCommandBufferAddCommandMemory, nvnCommandBufferBeginRecording,
                  nvnCommandBufferEndRecording, nvnQueueSubmitCommands, nvnQueueFenceSync,
                  nvnQueueFlush, nvnSyncWait, nvnMemoryPoolInvalidateMappedRange };
    uint64_t rba = nvnMemoryPoolGetBufferAddress(pool) + VP_RB_OFF;
    NvnCopyRegion cr = { 0, 0, 0, REMAKE_W, REMAKE_W, 1 };
    vp_begin(&rec);
    nvnCommandBufferCopyTextureToBuffer(&g_rm_cmd, &g_rm_ta, NULL, &cr, rba, 0);
    nvnCommandBufferCopyTextureToBuffer(&g_rm_cmd, &g_rm_tb, NULL, &cr, rba + 0x1000u, 0);
    if (!vp_run(&rec, 0, REMAKE_BYTES, 0, 0, 0, got)) goto done;
    if (*(const uint32_t *)(mem + VP_RB_OFF) == 0u) goto done;
    if (!vp_same(&rec, 0, 0x1000u, REMAKE_BYTES, got)) goto done;
    *step = "done";
    ok = true;

done:
    o2n_nvn_set_texture_size(keep);
    if (c_ok) nvnCommandBufferFinalize(&g_rm_cmd);
    if (tf_ok) nvnTextureFinalize(&g_rm_tb);
    if (ta_ok) nvnTextureFinalize(&g_rm_ta);
    if (pf_ok) nvnMemoryPoolFinalize(&g_rm_pb);
    if (pa_ok) nvnMemoryPoolFinalize(&g_rm_pa);
    free(orig);
    free(pf);
    free(pa);
    return ok;
}

static bool slice_test(void *dev, void *queue, void *sync, void *pool, uint8_t *mem,
                       const char **step, uint32_t *got) {
    (void)sync;
    (void)pool;
    (void)mem;
    *step = "memory";
    *got = 0;
    FN(nvnMemoryPoolBuilderSetDevice, void, void *, void *);
    FN(nvnMemoryPoolBuilderSetDefaults, void, void *);
    FN(nvnMemoryPoolBuilderSetStorage, void, void *, void *, size_t);
    FN(nvnMemoryPoolBuilderSetFlags, void, void *, uint32_t);
    FN(nvnMemoryPoolInitialize, bool, void *, const void *);
    FN(nvnMemoryPoolFinalize, void, void *);
    FN(nvnTextureBuilderSetDevice, void, void *, void *);
    FN(nvnTextureBuilderSetDefaults, void, void *);
    FN(nvnTextureBuilderSetTarget, void, void *, uint32_t);
    FN(nvnTextureBuilderSetFormat, void, void *, uint32_t);
    FN(nvnTextureBuilderSetSize2D, void, void *, int, int);
    FN(nvnTextureBuilderSetSize3D, void, void *, int, int, int);
    FN(nvnTextureBuilderSetStorage, void, void *, void *, ptrdiff_t);
    FN(nvnTextureBuilderGetStorageSize, size_t, const void *);
    FN(nvnTextureInitialize, bool, void *, const void *);
    FN(nvnTextureFinalize, void, void *);
    FN(nvnTextureWriteTexels, void, const void *, const void *, const NvnCopyRegion *, const void *);
    FN(nvnTextureReadTexels, void, const void *, const void *, const NvnCopyRegion *, void *);
    FN(nvnTextureViewSetDefaults, void, void *);
    FN(nvnTextureViewSetLayers, void, void *, int, int);
    FN(nvnCommandBufferInitialize, bool, void *, void *);
    FN(nvnCommandBufferFinalize, void, void *);
    FN(nvnCommandBufferAddCommandMemory, void, void *, void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferBeginRecording, void, void *);
    FN(nvnCommandBufferEndRecording, uint64_t, void *);
    FN(nvnCommandBufferSetRenderTargets, void, void *, int, const void *const *,
       const void *const *, const void *, const void *);
    FN(nvnCommandBufferSetScissor, void, void *, int, int, int, int);
    FN(nvnCommandBufferClearColor, void, void *, int, const float *, int);
    FN(nvnCommandBufferClearTexture, void, void *, const void *, const void *,
       const NvnCopyRegion *, const float *, int);
    FN(nvnCommandBufferCopyTextureToTexture, void, void *, const void *, const void *,
       const NvnCopyRegion *, const void *, const void *, const NvnCopyRegion *, int);
    FN(nvnQueueSubmitCommands, void, void *, int, const uint64_t *);
    FN(nvnQueueFinish, void, void *);

    uint8_t *sm = (uint8_t *)memalign(VP_PAGE, SLICE_POOL);
    if (!sm) return false;
    memset(sm, SLICE_MARK, SLICE_POOL);
    armDCacheFlush(sm, SLICE_POOL);

    bool ok = true, p_ok = false, t2_ok = false, t3_ok = false, c_ok = false;
    const char *fail = NULL;
    uint32_t fail_got = 0;
    uint32_t at = 0;
#define SLICE_FAIL(what, val)                                                                    \
    do {                                                                                         \
        O2N_INFO("NVN self-test: 3D slices: \"%s\" failed (texel %u reads 0x%08x)",             \
                 (what), at, (val));                                                             \
        if (!fail) { fail = (what); fail_got = (val); }                                         \
        ok = false;                                                                              \
    } while (0)

    Blob pb;
    nvnMemoryPoolBuilderSetDevice(&pb, dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, sm, SLICE_POOL);
    nvnMemoryPoolBuilderSetFlags(&pb, NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED);
    if (!nvnMemoryPoolInitialize(&g_sl_p, &pb)) { ok = false; goto done; }
    p_ok = true;

    nvnTextureBuilderSetDevice(&g_tb, dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, NVN_FORMAT_RGBA8);
    nvnTextureBuilderSetSize2D(&g_tb, SLICE_W, SLICE_W);
    nvnTextureBuilderSetStorage(&g_tb, &g_sl_p, 0);
    uint32_t flat_end = (uint32_t)nvnTextureBuilderGetStorageSize(&g_tb);
    if (!nvnTextureInitialize(&g_sl_t2, &g_tb)) { ok = false; goto done; }
    t2_ok = true;

    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_3D);
    nvnTextureBuilderSetSize3D(&g_tb, SLICE_W, SLICE_W, SLICE_D);
    nvnTextureBuilderSetStorage(&g_tb, &g_sl_p, (ptrdiff_t)SLICE_TEX);
    uint32_t vol_size = (uint32_t)nvnTextureBuilderGetStorageSize(&g_tb);
    if (!nvnTextureInitialize(&g_sl_t3, &g_tb)) { ok = false; goto done; }
    t3_ok = true;

    if (!nvnCommandBufferInitialize(&g_sl_cmd, dev)) { ok = false; goto done; }
    c_ok = true;

    uint32_t start[SLICE_D], px[SLICE_W * SLICE_W * SLICE_D];
    for (uint32_t z = 0; z < SLICE_D; z++) {
        start[z] = 0xFF00FF00u | ((z * 0x40u) << 16);
        for (uint32_t i = 0; i < SLICE_W * SLICE_W; i++) px[z * SLICE_W * SLICE_W + i] = start[z];
    }
    NvnCopyRegion full = { 0, 0, 0, SLICE_W, SLICE_W, SLICE_D };
    nvnTextureWriteTexels(&g_sl_t3, NULL, &full, px);
    uint32_t cols[2] = { 0xFF0000FFu, 0xFFFF0000u };
    int32_t first = 0;
    slice_where("the texel write", sm, flat_end, vol_size, cols, 2, &first);

    /* 1. Two clears of 2D texture in one list */
    nvnCommandBufferAddCommandMemory(&g_sl_cmd, &g_sl_p, (ptrdiff_t)(SLICE_POOL - 0x4000u), 0x4000u);
    nvnCommandBufferBeginRecording(&g_sl_cmd);
    const void *rt = &g_sl_t2;
    nvnCommandBufferSetRenderTargets(&g_sl_cmd, 1, &rt, NULL, NULL, NULL);
    float red[4] = { 1, 0, 0, 1 }, blue[4] = { 0, 0, 1, 1 }, green[4] = { 0, 1, 0, 1 };
    nvnCommandBufferSetScissor(&g_sl_cmd, 0, 0, SLICE_W / 2, SLICE_W);
    nvnCommandBufferClearColor(&g_sl_cmd, 0, red, 0xF);
    nvnCommandBufferSetScissor(&g_sl_cmd, SLICE_W / 2, 0, SLICE_W / 2, SLICE_W);
    nvnCommandBufferClearColor(&g_sl_cmd, 0, blue, 0xF);
    uint64_t ch = nvnCommandBufferEndRecording(&g_sl_cmd);
    nvnQueueSubmitCommands(queue, 1, &ch);
    nvnQueueFinish(queue);
    NvnCopyRegion r2 = { 0, 0, 0, SLICE_W, SLICE_W, 1 };
    nvnTextureReadTexels(&g_sl_t2, NULL, &r2, px);
    bool lr_ok = (px[0] == 0xFF0000FFu && px[SLICE_W - 1] == 0xFFFF0000u);
    O2N_INFO("NVN self-test: two clears of a 2D texture in one list: left 0x%08x, right 0x%08x (%s)",
             px[0], px[SLICE_W - 1], lr_ok ? "right" : "wrong");
    if (!lr_ok) SLICE_FAIL("two clears of 2D texture", px[0]);

    /* 2. Clear slice 3 red via region */
    uint32_t want[SLICE_D] = { start[0], start[1], start[2], 0xFF0000FFu };
    NvnCopyRegion rs3 = { 0, 0, 3, SLICE_W, SLICE_W, 1 };
    nvnCommandBufferAddCommandMemory(&g_sl_cmd, &g_sl_p, (ptrdiff_t)(SLICE_POOL - 0x8000u), 0x4000u);
    nvnCommandBufferBeginRecording(&g_sl_cmd);
    nvnCommandBufferClearTexture(&g_sl_cmd, &g_sl_t3, NULL, &rs3, red, 0xF);
    ch = nvnCommandBufferEndRecording(&g_sl_cmd);
    nvnQueueSubmitCommands(queue, 1, &ch);
    nvnQueueFinish(queue);
    bool late = false;
    if (!slice_read(nvnTextureReadTexels, nvnQueueFinish, queue, &g_sl_t3, px,
                    "clear slice 3", want, &late, &at))
        SLICE_FAIL("clear slice 3", px[at]);

    /* 3. Clear slice 1 R-mask and slice 2 via view */
    want[1] = 0xFF40FFFFu;
    want[2] = 0xFF0000FFu;
    NvnCopyRegion rs1 = { 0, 0, 1, SLICE_W, SLICE_W, 1 };
    Blob vw;
    nvnTextureViewSetDefaults(&vw);
    nvnTextureViewSetLayers(&vw, 2, 1);
    nvnCommandBufferAddCommandMemory(&g_sl_cmd, &g_sl_p, (ptrdiff_t)(SLICE_POOL - 0xC000u), 0x4000u);
    nvnCommandBufferBeginRecording(&g_sl_cmd);
    nvnCommandBufferClearTexture(&g_sl_cmd, &g_sl_t3, NULL, &rs1, red, 0x1);
    nvnCommandBufferClearTexture(&g_sl_cmd, &g_sl_t3, &vw, &r2, red, 0xF);
    ch = nvnCommandBufferEndRecording(&g_sl_cmd);
    nvnQueueSubmitCommands(queue, 1, &ch);
    nvnQueueFinish(queue);
    if (!slice_read(nvnTextureReadTexels, nvnQueueFinish, queue, &g_sl_t3, px,
                    "clear slice 1+2", want, &late, &at))
        SLICE_FAIL("clear slice 1+2", px[at]);
    slice_where("the clears", sm, flat_end, vol_size, cols, 2, &first);

    /* 4. Render target clear to slice 1 via view */
    nvnTextureViewSetDefaults(&vw);
    nvnTextureViewSetLayers(&vw, 1, 1);
    want[1] = 0xFF00FF00u;
    nvnCommandBufferAddCommandMemory(&g_sl_cmd, &g_sl_p, (ptrdiff_t)(SLICE_POOL - 0x10000u), 0x4000u);
    nvnCommandBufferBeginRecording(&g_sl_cmd);
    rt = &g_sl_t3;
    const void *rv = &vw;
    nvnCommandBufferSetRenderTargets(&g_sl_cmd, 1, &rt, &rv, NULL, NULL);
    nvnCommandBufferSetScissor(&g_sl_cmd, 0, 0, SLICE_W, SLICE_W);
    nvnCommandBufferClearColor(&g_sl_cmd, 0, green, 0xF);
    ch = nvnCommandBufferEndRecording(&g_sl_cmd);
    nvnQueueSubmitCommands(queue, 1, &ch);
    nvnQueueFinish(queue);
    if (!slice_read(nvnTextureReadTexels, nvnQueueFinish, queue, &g_sl_t3, px,
                    "RT clear slice 1", want, &late, &at))
        SLICE_FAIL("RT clear slice 1", px[at]);
    slice_where("the copies and blits", sm, flat_end, vol_size, cols, 2, &first);

    (void)nvnCommandBufferCopyTextureToTexture;
#undef SLICE_FAIL
done:
    *step = ok ? "done" : (fail ? fail : "setup");
    *got = fail_got;
    if (c_ok) nvnCommandBufferFinalize(&g_sl_cmd);
    if (t3_ok) nvnTextureFinalize(&g_sl_t3);
    if (t2_ok) nvnTextureFinalize(&g_sl_t2);
    if (p_ok) nvnMemoryPoolFinalize(&g_sl_p);
    free(sm);
    return ok;
}

static bool dlss_test(void *dev, void *queue, void *sync, void *pool, uint8_t *mem,
                      const DlssFmt *df, const char **step, uint32_t *got) {
    *step = "lookup";
    *got = 0;
    FN(nvnTextureBuilderSetDevice, void, void *, void *);
    FN(nvnTextureBuilderSetDefaults, void, void *);
    FN(nvnTextureBuilderSetTarget, void, void *, uint32_t);
    FN(nvnTextureBuilderSetFormat, void, void *, uint32_t);
    FN(nvnTextureBuilderSetSize2D, void, void *, int, int);
    FN(nvnTextureBuilderSetStorage, void, void *, void *, ptrdiff_t);
    FN(nvnTextureInitialize, bool, void *, const void *);
    FN(nvnTextureFinalize, void, void *);
    FN(nvnTextureWriteTexels, void, const void *, const void *, const NvnCopyRegion *, const void *);
    FN(nvnTextureReadTexels, void, const void *, const void *, const NvnCopyRegion *, void *);
    FN(nvnCommandBufferInitialize, bool, void *, void *);
    FN(nvnCommandBufferFinalize, void, void *);
    FN(nvnCommandBufferAddCommandMemory, void, void *, void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferBeginRecording, void, void *);
    FN(nvnCommandBufferEndRecording, uint64_t, void *);
    FN(nvnCommandBufferEvaluateDlss, void, void *, const void *, const void *);
    FN(nvnQueueSubmitCommands, void, void *, int, const uint64_t *);
    FN(nvnQueueFenceSync, void, void *, void *);
    FN(nvnQueueFlush, void, void *);
    FN(nvnSyncWait, int, void *, uint64_t);
    FN(nvnDlssNetworkBuilderSetDefaults, void, void *);
    FN(nvnDlssNetworkBuilderSetDevice, void, void *, void *);
    FN(nvnDlssNetworkBuilderSetOutputResolution, void, void *, int, int);
    FN(nvnDlssNetworkBuilderSetMethod, void, void *, int);
    FN(nvnDlssNetworkBuilderGetOptimalSettings, void, const void *, int *, int *,
       int *, int *, int *, int *);
    FN(nvnDlssNetworkBuilderGetStorageSize, size_t, const void *);
    FN(nvnDlssNetworkBuilderSetStorage, void, void *, void *, size_t);
    FN(nvnDlssNetworkInitialize, bool, void *, const void *);
    FN(nvnDlssNetworkFinalize, void, void *);
    FN(nvnDlssParametersSetDefaults, void, void *);
    FN(nvnDlssParametersSetInputColor, void, void *, const void *);
    FN(nvnDlssParametersSetOutputColor, void, void *, const void *);

    bool ok = false, in_ok = false, out_ok = false, net_ok = false, cmd_ok = false;
    void *storage = NULL;

    *step = "textures";
    nvnTextureBuilderSetDevice(&g_tb, dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, df->fmt);
    nvnTextureBuilderSetSize2D(&g_tb, DLSS_IN_W, DLSS_IN_W);
    nvnTextureBuilderSetStorage(&g_tb, pool, (ptrdiff_t)DLSS_IN_OFF);
    if (!nvnTextureInitialize(&g_dl_in, &g_tb)) goto done;
    in_ok = true;
    nvnTextureBuilderSetSize2D(&g_tb, DLSS_OUT_W, DLSS_OUT_W);
    nvnTextureBuilderSetStorage(&g_tb, pool, (ptrdiff_t)DLSS_OUT_OFF);
    if (!nvnTextureInitialize(&g_dl_out, &g_tb)) goto done;
    out_ok = true;

    uint32_t in_px[DLSS_IN_W * DLSS_IN_W];
    for (int y = 0; y < DLSS_IN_W; y++) {
        for (int x = 0; x < DLSS_IN_W; x++) {
            bool red = ((x < DLSS_IN_W / 2) == (y < DLSS_IN_W / 2));
            in_px[y * DLSS_IN_W + x] = red ? df->red : df->blue;
        }
    }
    NvnCopyRegion ir = { 0, 0, 0, DLSS_IN_W, DLSS_IN_W, 1 };
    nvnTextureWriteTexels(&g_dl_in, NULL, &ir, in_px);

    uint32_t out_px[DLSS_OUT_W * DLSS_OUT_W];
    for (int i = 0; i < DLSS_OUT_W * DLSS_OUT_W; i++) out_px[i] = df->green;
    NvnCopyRegion orr = { 0, 0, 0, DLSS_OUT_W, DLSS_OUT_W, 1 };
    nvnTextureWriteTexels(&g_dl_out, NULL, &orr, out_px);

    *step = "network";
    nvnDlssNetworkBuilderSetDefaults(g_dl_builder);
    nvnDlssNetworkBuilderSetDevice(g_dl_builder, dev);
    nvnDlssNetworkBuilderSetOutputResolution(g_dl_builder, DLSS_OUT_W, DLSS_OUT_W);
    nvnDlssNetworkBuilderSetMethod(g_dl_builder, 0);
    int ow = 0, oh = 0, minw = 0, minh = 0, maxw = 0, maxh = 0;
    nvnDlssNetworkBuilderGetOptimalSettings(g_dl_builder, &ow, &oh, &minw, &minh, &maxw, &maxh);
    if (ow != DLSS_IN_W || oh != DLSS_IN_W) goto done;
    size_t need = nvnDlssNetworkBuilderGetStorageSize(g_dl_builder);
    storage = memalign(0x1000u, need ? need : 0x1000u);
    if (!storage) goto done;
    nvnDlssNetworkBuilderSetStorage(g_dl_builder, storage, need);
    if (!nvnDlssNetworkInitialize(g_dl_net, g_dl_builder)) goto done;
    net_ok = true;

    nvnDlssParametersSetDefaults(g_dl_params);
    nvnDlssParametersSetInputColor(g_dl_params, &g_dl_in);
    nvnDlssParametersSetOutputColor(g_dl_params, &g_dl_out);

    *step = "evaluate";
    if (!nvnCommandBufferInitialize(&g_dl_cmd, dev)) goto done;
    cmd_ok = true;
    nvnCommandBufferAddCommandMemory(&g_dl_cmd, pool, (ptrdiff_t)VP_CMD_OFF, VP_CMD_SIZE);
    nvnCommandBufferBeginRecording(&g_dl_cmd);
    nvnCommandBufferEvaluateDlss(&g_dl_cmd, g_dl_net, g_dl_params);
    uint64_t ch = nvnCommandBufferEndRecording(&g_dl_cmd);
    nvnQueueSubmitCommands(queue, 1, &ch);
    nvnQueueFenceSync(queue, sync);
    nvnQueueFlush(queue);
    if (nvnSyncWait(sync, SYNC_WAIT_NS) != NVN_SYNC_CONDITION_SATISFIED &&
        nvnSyncWait(sync, SYNC_WAIT_NS) != NVN_SYNC_ALREADY_SIGNALED)
        goto done;

    *step = "verify";
    memset(out_px, 0, sizeof(out_px));
    nvnTextureReadTexels(&g_dl_out, NULL, &orr, out_px);
    float rmax = dlss_val(df->red, df->rs, df->rb, df->fl);
    float bmax = dlss_val(df->blue, df->bs, df->bb, df->fl);
    for (int y = 0; y < DLSS_OUT_W; y++) {
        for (int x = 0; x < DLSS_OUT_W; x++) {
            uint32_t c = out_px[y * DLSS_OUT_W + x];
            float cr = dlss_val(c, df->rs, df->rb, df->fl);
            float cg = dlss_val(c, df->gs, df->gb, df->fl);
            float cb = dlss_val(c, df->bs, df->bb, df->fl);
            if (cg > 0.01f || (cr == 0.0f && cb == 0.0f)) { *got = c; goto done; }
            if (y < 6 || y > 9) {
                bool expect_r = ((x < DLSS_OUT_W / 2) == (y < DLSS_OUT_W / 2));
                if (x < 6 || x > 9) {
                    float er = expect_r ? rmax : 0.0f;
                    float eb = expect_r ? 0.0f : bmax;
                    if (fabsf(cr - er) > (1.0f / 16.0f) || fabsf(cb - eb) > (1.0f / 16.0f)) {
                        *got = c;
                        goto done;
                    }
                }
            }
        }
    }
    *step = "done";
    ok = true;
    (void)mem;

done:
    if (cmd_ok) nvnCommandBufferFinalize(&g_dl_cmd);
    if (net_ok) nvnDlssNetworkFinalize(g_dl_net);
    free(storage);
    if (out_ok) nvnTextureFinalize(&g_dl_out);
    if (in_ok) nvnTextureFinalize(&g_dl_in);
    return ok;
}

static bool run(uint32_t *pixel) {
    FN(nvnDeviceBuilderSetDefaults, void, void *);
    FN(nvnDeviceInitialize, bool, void *, const void *);
    FN(nvnDeviceFinalize, void, void *);
    FN(nvnMemoryPoolBuilderSetDevice, void, void *, void *);
    FN(nvnMemoryPoolBuilderSetDefaults, void, void *);
    FN(nvnMemoryPoolBuilderSetStorage, void, void *, void *, size_t);
    FN(nvnMemoryPoolBuilderSetFlags, void, void *, uint32_t);
    FN(nvnMemoryPoolInitialize, bool, void *, const void *);
    FN(nvnMemoryPoolFinalize, void, void *);
    FN(nvnMemoryPoolInvalidateMappedRange, void, const void *, ptrdiff_t, size_t);
    FN(nvnQueueBuilderSetDevice, void, void *, void *);
    FN(nvnQueueBuilderSetDefaults, void, void *);
    FN(nvnQueueBuilderSetControlMemory, void, void *, void *, size_t);
    FN(nvnQueueInitialize, bool, void *, const void *);
    FN(nvnQueueFinalize, void, void *);
    FN(nvnQueueSubmitCommands, void, void *, int, const uint64_t *);
    FN(nvnQueueFenceSync, void, void *, void *);
    FN(nvnQueueFlush, void, void *);
    FN(nvnSyncInitialize, bool, void *, void *);
    FN(nvnSyncFinalize, void, void *);
    FN(nvnSyncWait, int, void *, uint64_t);
    FN(nvnTextureBuilderSetDevice, void, void *, void *);
    FN(nvnTextureBuilderSetDefaults, void, void *);
    FN(nvnTextureBuilderSetTarget, void, void *, uint32_t);
    FN(nvnTextureBuilderSetFormat, void, void *, uint32_t);
    FN(nvnTextureBuilderSetSize2D, void, void *, int, int);
    FN(nvnTextureBuilderSetFlags, void, void *, uint32_t);
    FN(nvnTextureBuilderSetStorage, void, void *, void *, ptrdiff_t);
    FN(nvnTextureBuilderGetStorageSize, size_t, const void *);
    FN(nvnTextureInitialize, bool, void *, const void *);
    FN(nvnTextureFinalize, void, void *);
    FN(nvnTextureWriteTexels, void, const void *, const void *, const NvnCopyRegion *, const void *);
    FN(nvnTextureReadTexels, void, const void *, const void *, const NvnCopyRegion *, void *);
    FN(nvnCommandBufferInitialize, bool, void *, void *);
    FN(nvnCommandBufferFinalize, void, void *);
    FN(nvnCommandBufferAddCommandMemory, void, void *, void *, ptrdiff_t, size_t);
    FN(nvnCommandBufferBeginRecording, void, void *);
    FN(nvnCommandBufferEndRecording, uint64_t, void *);
    FN(nvnCommandBufferSetRenderTargets, void, void *, int, const void *const *,
       const void *const *, const void *, const void *);
    FN(nvnCommandBufferSetScissor, void, void *, int, int, int, int);
    FN(nvnCommandBufferClearColor, void, void *, int, const float *, int);

    uint8_t *mem = (uint8_t *)memalign(0x1000u, POOL_SIZE);
    uint8_t *ctl = (uint8_t *)memalign(0x1000u, CTL_SIZE);
    if (!mem || !ctl) { free(mem); free(ctl); return false; }
    memset(mem, 0, POOL_SIZE);
    memset(ctl, 0, CTL_SIZE);
    armDCacheFlush(mem, POOL_SIZE);

    bool ok = false;
    Blob db, pb, qb;
    nvnDeviceBuilderSetDefaults(&db);
    if (!nvnDeviceInitialize(&g_dev, &db)) goto cleanup_mem;

    nvnMemoryPoolBuilderSetDevice(&pb, &g_dev);
    nvnMemoryPoolBuilderSetDefaults(&pb);
    nvnMemoryPoolBuilderSetStorage(&pb, mem, POOL_SIZE);
    nvnMemoryPoolBuilderSetFlags(&pb, NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED);
    if (!nvnMemoryPoolInitialize(&g_pool, &pb)) goto cleanup_dev;

    nvnQueueBuilderSetDevice(&qb, &g_dev);
    nvnQueueBuilderSetDefaults(&qb);
    nvnQueueBuilderSetControlMemory(&qb, ctl, CTL_SIZE);
    if (!nvnQueueInitialize(&g_q, &qb)) goto cleanup_pool;
    if (!nvnSyncInitialize(&g_sync, &g_dev)) goto cleanup_q;

    nvnTextureBuilderSetDevice(&g_tb, &g_dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, NVN_FORMAT_RGBA8);
    nvnTextureBuilderSetSize2D(&g_tb, TEX_W, TEX_H);
    nvnTextureBuilderSetFlags(&g_tb, NVN_TEX_LINEAR_RENDER_TARGET);
    nvnTextureBuilderSetStorage(&g_tb, &g_pool, 0);
    size_t rt_sz = nvnTextureBuilderGetStorageSize(&g_tb);
    O2N_INFO("NVN self-test: 64x64 linear RGBA8 render target needs 0x%lx bytes",
             (unsigned long)rt_sz);
    if (!nvnTextureInitialize(&g_tex, &g_tb)) goto cleanup_sync;
    if (!nvnCommandBufferInitialize(&g_cmd, &g_dev)) goto cleanup_tex;

    nvnCommandBufferAddCommandMemory(&g_cmd, &g_pool, (ptrdiff_t)CMD_OFF, CMD_SIZE);
    nvnCommandBufferBeginRecording(&g_cmd);
    const void *rt = &g_tex;
    nvnCommandBufferSetRenderTargets(&g_cmd, 1, &rt, NULL, NULL, NULL);
    nvnCommandBufferSetScissor(&g_cmd, 0, 0, TEX_W, TEX_H);
    float col[4] = { 1.0f, 0.5f, 0.25f, 1.0f };
    nvnCommandBufferClearColor(&g_cmd, 0, col, 0xF);
    uint64_t h = nvnCommandBufferEndRecording(&g_cmd);
    nvnQueueSubmitCommands(&g_q, 1, &h);
    nvnQueueFenceSync(&g_q, &g_sync);
    nvnQueueFlush(&g_q);
    int wr = nvnSyncWait(&g_sync, SYNC_WAIT_NS);
    nvnMemoryPoolInvalidateMappedRange(&g_pool, 0, POOL_SIZE);
    *pixel = *(const uint32_t *)mem;
    O2N_INFO("NVN self-test: sync wait %d, pixel 0x%08x (expected about 0xff4080ff)", wr, *pixel);

    uint32_t r = *pixel & 0xFFu;
    uint32_t g = (*pixel >> 8) & 0xFFu;
    uint32_t b = (*pixel >> 16) & 0xFFu;
    uint32_t a = (*pixel >> 24) & 0xFFu;
    ok = (wr == NVN_SYNC_ALREADY_SIGNALED || wr == NVN_SYNC_CONDITION_SATISFIED) &&
         r == 0xFFu && a == 0xFFu && (g == 0x7Fu || g == 0x80u) && (b == 0x3Fu || b == 0x40u);

    /* Block-linear texel write/read */
    uint32_t pat[TEXEL_W * TEXEL_W], out[TEXEL_W * TEXEL_W];
    for (uint32_t i = 0; i < TEXEL_W * TEXEL_W; i++) pat[i] = 0xFF000000u | (i * 0x00010203u);
    Blob tb_bl;
    nvnTextureBuilderSetDevice(&g_tb, &g_dev);
    nvnTextureBuilderSetDefaults(&g_tb);
    nvnTextureBuilderSetTarget(&g_tb, NVN_TARGET_2D);
    nvnTextureBuilderSetFormat(&g_tb, NVN_FORMAT_RGBA8);
    nvnTextureBuilderSetSize2D(&g_tb, TEXEL_W, TEXEL_W);
    nvnTextureBuilderSetStorage(&g_tb, &g_pool, (ptrdiff_t)TEXEL_OFF);
    if (nvnTextureInitialize(&tb_bl, &g_tb)) {
        NvnCopyRegion cr = { 0, 0, 0, TEXEL_W, TEXEL_W, 1 };
        nvnTextureWriteTexels(&tb_bl, NULL, &cr, pat);
        memset(out, 0, sizeof(out));
        nvnTextureReadTexels(&tb_bl, NULL, &cr, out);
        bool tok = (memcmp(pat, out, sizeof(pat)) == 0);
        const char *st = (*(const uint32_t *)(mem + TEXEL_OFF) == 0u) ? "not in memory yet (GPU cache)"
                         : (memcmp(mem + TEXEL_OFF, pat, sizeof(pat)) == 0 ? "in linear order" : "tiled");
        O2N_INFO("NVN self-test: block-linear texel write/read %s (texel 17 0x%08x, expected 0x%08x; storage %s)",
                 tok ? "PASSED" : "FAILED", out[17], pat[17], st);
        ok = ok && tok;
        nvnTextureFinalize(&tb_bl);
    } else {
        ok = false;
    }

    if (!g_o2n_gfx.diagnostics) {
        O2N_INFO("NVN self-test: the checks that decide nothing run only with Diagnostics on");
    } else {
        /* Finalized-before-submit check */
        nvnTextureBuilderSetFlags(&g_tb, NVN_TEX_LINEAR_RENDER_TARGET);
        nvnTextureBuilderSetSize2D(&g_tb, TEX_W, TEX_H);
        nvnTextureBuilderSetStorage(&g_tb, &g_pool, (ptrdiff_t)FINI_TEX_OFF);
        if (nvnTextureInitialize(&g_ftex, &g_tb) && nvnCommandBufferInitialize(&g_fcmd, &g_dev)) {
            nvnCommandBufferAddCommandMemory(&g_fcmd, &g_pool, (ptrdiff_t)FINI_CMD_OFF, FINI_CMD_SIZE);
            nvnCommandBufferBeginRecording(&g_fcmd);
            const void *frt = &g_ftex;
            nvnCommandBufferSetRenderTargets(&g_fcmd, 1, &frt, NULL, NULL, NULL);
            float fcol[4] = { 0.25f, 1.0f, 0.5f, 1.0f };
            nvnCommandBufferClearColor(&g_fcmd, 0, fcol, 0xF);
            uint64_t fh = nvnCommandBufferEndRecording(&g_fcmd);
            nvnTextureFinalize(&g_ftex);
            nvnQueueSubmitCommands(&g_q, 1, &fh);
            nvnQueueFenceSync(&g_q, &g_sync);
            nvnQueueFlush(&g_q);
            nvnSyncWait(&g_sync, SYNC_WAIT_NS);
            nvnCommandBufferFinalize(&g_fcmd);
        }
        NvnCall gc;
        memset(&gc, 0, sizeof(gc));
        gc.op = NC_GUARD_TEST;
        Result grc = o2n_gfx_run(o2n_nvn_service, &gc, NVN_RPC_MS);
        bool gok = R_SUCCEEDED(grc) && gc.result == 0;
        O2N_INFO("NVN self-test: guard test %s (rc 0x%x, result 0x%x)",
                 gok ? "PASSED" : "FAILED", grc, gc.result);
        ok = ok && gok;
    }

    /* Always-on capability probes */
    const char *step = NULL, *rk_step = NULL;
    uint32_t got = 0, rk_got = 0, dgot = 0;
    bool rk_ok = false, alias_ok = false, dsame = false;
    bool vok = vpool_test(&g_dev, &g_q, &g_sync, &g_pool, mem,
                          &step, &got, &rk_ok, &rk_step, &rk_got, &alias_ok, &dsame, &dgot);
    g_nvn_vp_mode = vok ? 1 : 2;
    g_nvn_vp_rekind = rk_ok ? 1 : 2;
    O2N_INFO("NVN self-test: virtual pool %s (step: %s, got 0x%08x; depth re-kind %s, step: %s, alias %s)",
             vok ? "PASSED" : "FAILED", step, got,
             rk_ok ? "PASSED" : "FAILED", rk_step, alias_ok ? "ok" : "off");

    if (vok) {
        g_nvn_gb_test = 3;
        bool gbok = gb_test(&g_dev, &g_q, &g_sync, &g_pool, mem, &step, &got);
        g_nvn_gb_test = gbok ? 1 : 2;
        O2N_INFO("NVN self-test: give-back %s (step: %s, got 0x%08x)",
                 gbok ? "PASSED" : "FAILED", step, got);
    } else {
        g_nvn_gb_test = 2;
    }

    g_nvn_ximg_test = 3;
    bool xok = ximg_test(&g_dev, &g_q, &g_sync, &g_pool, mem, &step, &got, &dsame, &dgot);
    g_nvn_ximg_test = xok ? 1 : 2;
    O2N_INFO("NVN self-test: own image mappings %s (step: %s, got 0x%08x)",
             xok ? "PASSED" : "FAILED", step, got);

    if (xok && g_nvn_vp_rekind == 1) {
        g_nvn_ximg_offpage = 3;
        bool opok = ximg_offpage_test(&g_dev, &g_q, &g_sync, &g_pool, mem, &step, &got);
        g_nvn_ximg_offpage = opok ? 1 : 2;
        O2N_INFO("NVN self-test: off-page depth %s (step: %s, got 0x%08x)",
                 opok ? "PASSED" : "FAILED", step, got);
    } else {
        g_nvn_ximg_offpage = 0;
    }

    bool cok = cut_test(&g_dev, &g_q, &g_sync, &g_pool, mem, false, &step, &got);
    bool ccok = cok ? cut_test(&g_dev, &g_q, &g_sync, &g_pool, mem, true, &step, &got) : false;
    g_nvn_cut_cpu_test = ccok ? 1 : 2;
    g_nvn_cut_test = cok ? 1 : 2;
    O2N_INFO("NVN self-test: texture level cuts %s (cpu %s)",
             cok ? "PASSED" : "FAILED", ccok ? "PASSED" : "FAILED");

    if (g_o2n_gfx.diagnostics) {
        bool sok = shader_pool_test(&g_dev, &g_q, &g_sync, &g_pool, mem, &step, &got);
        O2N_INFO("NVN self-test: shader pool %s (step: %s, got 0x%08x)",
                 sok ? "PASSED" : "FAILED", step, got);
        bool rok = remake_test(&g_dev, &g_q, &g_sync, &g_pool, mem, &step, &got);
        O2N_INFO("NVN self-test: texture remake %s (step: %s, got 0x%08x)",
                 rok ? "PASSED" : "FAILED", step, got);
        bool rawok = rawinit_test(&g_dev, &g_q, &g_sync, &g_pool, mem, &step, &got);
        O2N_INFO("NVN self-test: raw init %s (step: %s, got 0x%08x)",
                 rawok ? "PASSED" : "FAILED", step, got);
        for (int i = 0; i < 2; i++) {
            bool dok = dlss_test(&g_dev, &g_q, &g_sync, &g_pool, mem, &k_dlss_fmt[i], &step, &got);
            O2N_INFO("NVN self-test: DLSS fmt 0x%x %s (step: %s, got 0x%08x)",
                     k_dlss_fmt[i].fmt, dok ? "PASSED" : "FAILED", step, got);
        }
        bool slok = slice_test(&g_dev, &g_q, &g_sync, &g_pool, mem, &step, &got);
        O2N_INFO("NVN self-test: 3D slices %s (step: %s, got 0x%08x)",
                 slok ? "PASSED" : "FAILED", step, got);

        NvnCall cc;
        memset(&cc, 0, sizeof(cc));
        cc.op = NC_CS_TEST;
        o2n_gfx_run(o2n_nvn_service, &cc, CSTEST_RPC_MS);
    }

    if (g_o2n_gfx.diagnostics || o2n_nvn_passthrough_test()) {
        NvnCall bc;
        memset(&bc, 0, sizeof(bc));
        bc.op = NC_GPU_BENCH;
        o2n_gfx_run(o2n_nvn_service, &bc, CSTEST_RPC_MS);
    } else if (o2n_nvn_gs_fold_wanted()) {
        NvnCall bc;
        memset(&bc, 0, sizeof(bc));
        bc.op = NC_GPU_BENCH;
        bc.a[0] = 1;
        o2n_gfx_run(o2n_nvn_service, &bc, CSTEST_RPC_MS);
    }

    nvnCommandBufferFinalize(&g_cmd);
cleanup_tex:
    nvnTextureFinalize(&g_tex);
cleanup_sync:
    nvnSyncFinalize(&g_sync);
cleanup_q:
    nvnQueueFinalize(&g_q);
cleanup_pool:
    nvnMemoryPoolFinalize(&g_pool);
cleanup_dev:
    nvnDeviceFinalize(&g_dev);
    NvnCall rc_call;
    memset(&rc_call, 0, sizeof(rc_call));
    rc_call.op = NC_DEVICE_RESET;
    Result rrc = o2n_gfx_run(o2n_nvn_service, &rc_call, NVN_RPC_MS);
    if (R_FAILED(rrc) || rc_call.result)
        O2N_ERR("NVN self-test: closing the deko3d device: 0x%x / 0x%x", rrc, rc_call.result);
cleanup_mem:
    free(ctl);
    free(mem);
    return ok;
}

void o2n_nvn_selftest(void) {
    uint64_t t0 = armGetSystemTick();
    uint32_t pixel = 0;
    bool ok = run(&pixel);
    uint64_t ms = armTicksToNs(armGetSystemTick() - t0) / 1000000ull;
    O2N_INFO("NVN self-test: %s (%lu ms)",
             ok ? "PASSED: record -> deko3d replay -> GPU clear -> sync -> CPU read back"
                : "FAILED (see above)",
             (unsigned long)ms);
}
