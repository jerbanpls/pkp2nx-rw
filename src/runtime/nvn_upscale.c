/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/*
 * Present, scene, and DLSS stand-in upscalers running on a dedicated deko3d
 * graphics queue on the NVN service thread so the game's queue state is never
 * disturbed.
 */

#include <deko3d.h>
#include <string.h>
#include <switch.h>

#include "nvn_priv.h"
#include "o2n/gfx.h"
#include "o2n/log.h"
#include "o2n/upscale.h"

#include "upeasa_fsh_dksh.h"
#include "upeasatm_fsh_dksh.h"
#include "upeasu_fsh_dksh.h"
#include "upeasutm_fsh_dksh.h"
#include "upfxaa_fsh_dksh.h"
#include "upfxaatm_fsh_dksh.h"
#include "uprcas_fsh_dksh.h"
#include "uprcastm_fsh_dksh.h"
#include "upscale_vsh_dksh.h"
#include "upsharp_fsh_dksh.h"
#include "upsharptm_fsh_dksh.h"

/* Ring slice layout inside g_up.data. */
#define UP_SLICES   4u
#define UP_SLICE    0x3000u
#define UP_O_CMD    0x0u
#define UP_CMD_SIZE 0x2800u
#define UP_O_UBO    0x2800u
#define UP_UBO_FXAA 3u
#define UP_DESC_N   4u
#define UP_DESC_FXAA 3u
#define UP_O_DESC   0x2C00u
#define UP_O_SAMP   0x2C80u
#define UP_O_TS     0x2CA0u
#define UP_O_TEST   (UP_SLICES * UP_SLICE)

/* Self-check staging offsets relative to UP_O_TEST. */
#define UP_T_SRC   0x0u
#define UP_T_FILL  (UP_T_SRC + O2N_UP_TEST_SRC * O2N_UP_TEST_SRC * 4u)
#define UP_T_READ  (UP_T_FILL + O2N_UP_TEST_DST * O2N_UP_TEST_DST * 4u)
#define UP_T_END   (UP_T_READ + O2N_UP_TEST_DST * O2N_UP_TEST_DST * 4u)
#define UP_T_ESRC  0x1000u
#define UP_T_EREAD (UP_T_ESRC + 0x800u)
#define UP_T_HSRC  0x3000u
#define UP_T_HFILL (UP_T_HSRC + 0x500u)
#define UP_T_HREAD (UP_T_HFILL + 0x800u)
#define UP_T_FSRC  0x5000u
#define UP_T_FFILL (UP_T_FSRC + 0x800u)
#define UP_T_FREAD (UP_T_FFILL + 0x800u)
#define UP_DATA_SIZE (UP_O_TEST + 0x7000u)

#define UP_CMD_FILL    0x0BADC0DEu
#define UP_TEST_WAIT_NS 500000000ll

enum {
    SH_VS = 0,
    SH_SHARP,
    SH_EASU,
    SH_RCAS,
    SH_EASA,
    SH_FXAA,
    SH_SHARP_TM,
    SH_EASU_TM,
    SH_RCAS_TM,
    SH_EASA_TM,
    SH_FXAA_TM,
    SH_COUNT
};

#define SH_TM (SH_SHARP_TM - SH_SHARP)

_Static_assert(UP_O_UBO + 4u * 0x100u <= UP_O_DESC, "slice layout");
_Static_assert(UP_O_DESC + UP_DESC_N * 0x20u <= UP_O_SAMP, "slice layout");
_Static_assert(UP_O_TS + 0x20u <= UP_SLICE, "slice layout");
_Static_assert(UP_DATA_SIZE % DK_MEMBLOCK_ALIGNMENT == 0, "data block size");
_Static_assert(O2N_UP_FXAA_N * O2N_UP_FXAA_N * 8u <= 0x800u, "FXAA staging");
_Static_assert(UP_T_FREAD + 0x800u <= UP_DATA_SIZE - UP_O_TEST, "FXAA staging");
_Static_assert(O2N_UP_TEST_SRC * O2N_UP_TEST_SRC * 8u <= UP_T_HFILL - UP_T_HSRC, "float staging");
_Static_assert(O2N_UP_TEST_DST * O2N_UP_TEST_DST * 8u <= UP_T_HREAD - UP_T_HFILL, "float staging");
_Static_assert(UP_T_HREAD + O2N_UP_TEST_DST * O2N_UP_TEST_DST * 8u <= 0x5000u, "float staging");
_Static_assert(UP_T_END <= UP_T_ESRC, "self-check staging");
_Static_assert(O2N_UP_EDGE_SRC * O2N_UP_EDGE_SRC * 4u <= UP_T_EREAD - UP_T_ESRC, "edge staging");
_Static_assert(UP_T_EREAD + O2N_UP_EDGE_DST * O2N_UP_EDGE_DST * 4u <= 0x3000u, "edge staging");
_Static_assert(SH_FXAA_TM - SH_FXAA == SH_SHARP_TM - SH_SHARP, "variants in the same order");

typedef struct Up {
    uint32_t            mode;
    bool                fxaa;
    bool                tried;
    bool                ready;
    bool                stuck;
    bool                flip_window;
    bool                flip_frag;
    DkMemBlock          code;
    DkMemBlock          data;
    DkMemBlock          mid_mem;
    DkShader            sh[SH_COUNT];
    DkQueue             q;
    DkCmdBuf            cb;
    DkImage             mid;
    uint32_t            mid_w;
    uint32_t            mid_h;
    DkImage             ana;
    DkMemBlock          fmid_mem;
    DkImage             fmid;
    DkImage             fana;
    uint32_t            fmid_w;
    uint32_t            fmid_h;
    bool                fmid_failed;
    DkMemBlock          fx_mem;
    DkImage             fx;
    uint32_t            fx_w;
    uint32_t            fx_h;
    bool                fx_fl;
    bool                fx_failed;
    bool                tm;
    bool                hdr_tried;
    bool                hdr_ok;
    DkFence             fence[UP_SLICES];
    bool                armed[UP_SLICES];
    uint32_t            slice;
    uint32_t            cmd_max;
    DkRasterizerState   rs;
    DkColorState        cs;
    DkColorWriteState   cws;
    DkDepthStencilState ds;
    uint64_t            presents;
    uint64_t            ticks;
    uint32_t            timed;
    uint32_t            lines;
    uint64_t            w_n;
    uint64_t            w_sw;
    uint64_t            w_sh;
    uint64_t            w_ticks;
    uint32_t            w_timed;
    uint32_t            w_min_w;
    uint32_t            w_min_h;
    uint32_t            w_max_w;
    uint32_t            w_max_h;
    uint32_t            w_dst_w;
    uint32_t            w_dst_h;
} Up;

static Up g_up;

static uint32_t up_align(uint32_t v, uint32_t a) {
    return (v + a - 1u) & ~(a - 1u);
}

static uint8_t *up_cpu(uint32_t off) {
    return (uint8_t *)dkMemBlockGetCpuAddr(g_up.data) + off;
}

static DkGpuAddr up_gpu(uint32_t off) {
    return dkMemBlockGetGpuAddr(g_up.data) + off;
}

static bool up_format_ok(uint32_t nvn_format) {
    switch (nvn_format) {
    case 0x25u:
    case 0x38u:
    case 0x6Du:
    case 0x37u:
    case 0x9Au:
    case 0x9Cu:
        return true;
    default:
        return false;
    }
}

static bool up_float_format(uint32_t f) {
    return f == 0x29u || f == 0x3Fu;
}

static bool up_byte_format(uint32_t f) {
    return f == 0x25u || f == 0x38u;
}

static uint32_t up_take(void) {
    uint32_t s = g_up.slice;
    if (g_up.armed[s]) {
        dkFenceWait(&g_up.fence[s], -1);
        g_up.armed[s] = false;
    }
    g_up.slice = (s + 1u) % UP_SLICES;
    dkCmdBufClear(g_up.cb);
    dkCmdBufAddMemory(g_up.cb, g_up.data, s * UP_SLICE + UP_O_CMD, UP_CMD_SIZE);
    return s;
}

static void up_cmd_mark(uint32_t s) {
    uint32_t *w = (uint32_t *)up_cpu(s * UP_SLICE + UP_O_CMD);
    uint32_t n = UP_CMD_SIZE / 4u;
    for (uint32_t i = 0; i < n; i++) w[i] = UP_CMD_FILL;
}

static void up_cmd_measure(uint32_t s) {
    const uint32_t *w = (const uint32_t *)up_cpu(s * UP_SLICE + UP_O_CMD);
    uint32_t n = UP_CMD_SIZE / 4u;
    while (n > 0 && w[n - 1u] == UP_CMD_FILL) n--;
    uint32_t used = n * 4u;
    if (used > g_up.cmd_max) g_up.cmd_max = used;
}

static void up_descriptors(uint32_t s, const DkImageView *src, const DkImageView *mid,
                           const DkImageView *ana, const DkImageView *fxin) {
    DkImageDescriptor *id = (DkImageDescriptor *)up_cpu(s * UP_SLICE + UP_O_DESC);
    dkImageDescriptorInitialize(&id[0], src, false, false);
    dkImageDescriptorInitialize(&id[1], mid ? mid : src, false, false);
    dkImageDescriptorInitialize(&id[2], ana ? ana : src, false, false);
    dkImageDescriptorInitialize(&id[UP_DESC_FXAA], fxin ? fxin : src, false, false);

    DkSampler samp;
    dkSamplerDefaults(&samp);
    samp.minFilter = DkFilter_Linear;
    samp.magFilter = DkFilter_Linear;
    samp.wrapMode[0] = DkWrapMode_ClampToEdge;
    samp.wrapMode[1] = DkWrapMode_ClampToEdge;
    samp.wrapMode[2] = DkWrapMode_ClampToEdge;
    DkSamplerDescriptor *sd = (DkSamplerDescriptor *)up_cpu(s * UP_SLICE + UP_O_SAMP);
    dkSamplerDescriptorInitialize(sd, &samp);
}

static void up_pass(uint32_t s, uint32_t ubo, uint32_t fs, uint32_t image, uint32_t image2,
                    const DkImageView *target, uint32_t target_h, O2nUpRect dst,
                    const O2nUpUniforms *u) {
    uint32_t ubo_off = s * UP_SLICE + UP_O_UBO + ubo * 0x100u;
    memcpy(up_cpu(ubo_off), u, sizeof(*u));

    dkCmdBufBindRenderTargets(g_up.cb, &target, 1, NULL);

    O2nUpRect wr = o2n_up_window_rect(dst, target_h, g_up.flip_window);
    DkViewport vp = {
        (float)wr.x, (float)wr.y,
        (float)wr.w, (float)wr.h,
        0.0f, 1.0f
    };
    DkScissor sc = { wr.x, wr.y, wr.w, wr.h };
    dkCmdBufSetViewports(g_up.cb, 0, &vp, 1);
    dkCmdBufSetScissors(g_up.cb, 0, &sc, 1);

    const DkShader *shaders[2] = { &g_up.sh[SH_VS], &g_up.sh[fs] };
    dkCmdBufBindShaders(g_up.cb, DkStageFlag_GraphicsMask, shaders, 2);

    DkBufExtents buf = { up_gpu(ubo_off), 0x100u };
    dkCmdBufBindUniformBuffers(g_up.cb, DkStage_Fragment, 0, &buf, 1);

    DkResHandle h[2];
    h[0] = dkMakeTextureHandle(image, 0);
    if (image2 != ~0u) {
        h[1] = dkMakeTextureHandle(image2, 0);
        dkCmdBufBindTextures(g_up.cb, DkStage_Fragment, 0, h, 2);
    } else {
        dkCmdBufBindTextures(g_up.cb, DkStage_Fragment, 0, h, 1);
    }

    dkCmdBufDraw(g_up.cb, DkPrimitive_Triangles, 3, 1, 0, 0);
}

static void up_begin(uint32_t s) {
    dkCmdBufBarrier(g_up.cb, DkBarrier_Full,
                    DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    dkCmdBufBindImageDescriptorSet(g_up.cb, up_gpu(s * UP_SLICE + UP_O_DESC), UP_DESC_N);
    dkCmdBufBindSamplerDescriptorSet(g_up.cb, up_gpu(s * UP_SLICE + UP_O_SAMP), 1);
    dkCmdBufBindRasterizerState(g_up.cb, &g_up.rs);
    dkCmdBufBindColorState(g_up.cb, &g_up.cs);
    dkCmdBufBindColorWriteState(g_up.cb, &g_up.cws);
    dkCmdBufBindDepthStencilState(g_up.cb, &g_up.ds);
    dkCmdBufBindVtxAttribState(g_up.cb, NULL, 0);
    dkCmdBufBindVtxBufferState(g_up.cb, NULL, 0);
}

static const char *up_label(void) {
    return o2n_up_passes(g_up.mode, g_up.fxaa);
}

static bool up_same(uint32_t mode, bool fxaa) {
    static bool told;
    if (mode == g_up.mode && fxaa == g_up.fxaa) return true;
    if (!told) {
        told = true;
        o2n_log(O2N_LOG_ERROR,
                "NVN: upscale: asked for %s, but the upscaler was set up for %s; "
                "the game's own stretch or copy stays",
                o2n_up_passes(mode, fxaa), up_label());
    }
    return false;
}

static uint32_t up_fs(uint32_t fs) {
    return g_up.tm ? fs + SH_TM : fs;
}

static void up_easu(uint32_t s, uint32_t tex_w, uint32_t tex_h, O2nUpRect crop,
                    const DkImageView *mid, uint32_t mid_h, O2nUpRect m,
                    const DkImageView *ana, uint32_t ana_w, uint32_t ana_h) {
    O2nUpUniforms u;
    O2nUpRect a_dst = { 0, 0, crop.w, crop.h };
    o2n_up_uniforms(&u, crop, tex_w, tex_h, a_dst, ana_h, g_up.flip_frag, 0.0f);
    u.map[2] -= 1.0f;
    u.map[3] -= 1.0f;
    O2nUpRect a_rect = { 0, 0, crop.w + 2u, crop.h + 2u };
    up_pass(s, 2u, up_fs(SH_EASA), 0u, ~0u, ana, ana_h, a_rect, &u);

    dkCmdBufBarrier(g_up.cb, DkBarrier_Fragments, DkInvalidateFlags_Image);

    O2nUpUniforms ue;
    o2n_up_uniforms(&ue, crop, ana_w, ana_h, m, mid_h, g_up.flip_frag, O2N_UP_FSR1_STRENGTH);
    up_pass(s, 0u, up_fs(SH_EASU), 0u, 2u, mid, mid_h, m, &ue);
}

static void up_record(uint32_t s, uint32_t tex_w, uint32_t tex_h, O2nUpRect crop,
                      const DkImageView *target, uint32_t target_h, O2nUpRect dst,
                      const DkImageView *mid, uint32_t mid_w, uint32_t mid_h,
                      const DkImageView *ana, uint32_t ana_w, uint32_t ana_h) {
    up_begin(s);
    if (g_up.mode != O2N_UP_FSR1) {
        float strength = (g_up.mode == O2N_UP_SHARP) ? O2N_UP_SHARP_STRENGTH : 0.0f;
        O2nUpUniforms u;
        o2n_up_uniforms(&u, crop, tex_w, tex_h, dst, target_h, g_up.flip_frag, strength);
        up_pass(s, 0u, up_fs(SH_SHARP), 0u, ~0u, target, target_h, dst, &u);
        return;
    }

    O2nUpRect m = { 0, 0, dst.w, dst.h };
    up_easu(s, tex_w, tex_h, crop, mid, mid_h, m, ana, ana_w, ana_h);
    dkCmdBufBarrier(g_up.cb, DkBarrier_Fragments, DkInvalidateFlags_Image);

    O2nUpUniforms ur;
    o2n_up_uniforms(&ur, m, mid_w, mid_h, dst, target_h, g_up.flip_frag, O2N_UP_FSR1_STRENGTH);
    up_pass(s, 1u, up_fs(SH_RCAS), 1u, ~0u, target, target_h, dst, &ur);
}

static void up_fxaa(uint32_t s, uint32_t tex_w, uint32_t tex_h, O2nUpRect crop,
                    const DkImageView *target, uint32_t target_h, O2nUpRect r) {
    up_begin(s);
    O2nUpUniforms u;
    o2n_up_uniforms(&u, crop, tex_w, tex_h, r, target_h, g_up.flip_frag, 0.0f);
    up_pass(s, UP_UBO_FXAA, up_fs(SH_FXAA), UP_DESC_FXAA, ~0u, target, target_h, r, &u);
}

static bool up_layout(uint32_t w, uint32_t h, uint32_t flags, DkImageFormat format,
                      DkImageLayout *l) {
    uint32_t e0 = o2n_nvn_dk_errors();
    DkImageLayoutMaker m;
    dkImageLayoutMakerDefaults(&m, g_nvn.dev);
    m.flags = flags;
    m.format = format;
    m.dimensions[0] = w;
    m.dimensions[1] = h;
    dkImageLayoutInitialize(l, &m);
    return o2n_nvn_dk_errors() == e0;
}

static uint32_t up_test_once(const DkImageView *src, const DkImageView *dst,
                             const DkImageView *mid, const DkImageView *ana,
                             uint32_t *first) {
    _Static_assert(O2N_UP_TEST_CROP + 2u <= O2N_UP_TEST_DST, "analysis ring");

    uint32_t *fill = (uint32_t *)up_cpu(UP_O_TEST + UP_T_FILL);
    for (uint32_t i = 0; i < O2N_UP_TEST_DST * O2N_UP_TEST_DST; i++) {
        fill[i] = O2N_UP_TEST_MARKER;
    }
    uint32_t *read = (uint32_t *)up_cpu(UP_O_TEST + UP_T_READ);
    memset(read, 0, O2N_UP_TEST_DST * O2N_UP_TEST_DST * 4u);

    uint32_t s = up_take();
    up_cmd_mark(s);

    DkCopyBuf cb_src = { up_gpu(UP_O_TEST + UP_T_SRC), O2N_UP_TEST_SRC * 4u, 0u };
    DkImageRect ir_src = { 0, 0, 0, O2N_UP_TEST_SRC, O2N_UP_TEST_SRC, 1u };
    dkCmdBufCopyBufferToImage(g_up.cb, &cb_src, src, &ir_src, 0);

    DkCopyBuf cb_fill = { up_gpu(UP_O_TEST + UP_T_FILL), O2N_UP_TEST_DST * 4u, 0u };
    DkImageRect ir_dst = { 0, 0, 0, O2N_UP_TEST_DST, O2N_UP_TEST_DST, 1u };
    dkCmdBufCopyBufferToImage(g_up.cb, &cb_fill, dst, &ir_dst, 0);

    up_descriptors(s, src, mid, ana, NULL);

    O2nUpRect crop = { O2N_UP_TEST_CROP_X, O2N_UP_TEST_CROP_Y, O2N_UP_TEST_CROP, O2N_UP_TEST_CROP };
    O2nUpRect rect = { 0, 0, O2N_UP_TEST_RECT, O2N_UP_TEST_RECT };
    up_record(s, O2N_UP_TEST_SRC, O2N_UP_TEST_SRC, crop, dst, O2N_UP_TEST_DST, rect,
              mid, O2N_UP_TEST_DST, O2N_UP_TEST_DST,
              ana, O2N_UP_TEST_DST, O2N_UP_TEST_DST);

    dkCmdBufBarrier(g_up.cb, DkBarrier_Full,
                    DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    DkCopyBuf cb_read = { up_gpu(UP_O_TEST + UP_T_READ), O2N_UP_TEST_DST * 4u, 0u };
    dkCmdBufCopyImageToBuffer(g_up.cb, dst, &ir_dst, &cb_read, 0);
    dkCmdBufBarrier(g_up.cb, DkBarrier_Full, DkInvalidateFlags_L2Cache);

    dkCmdBufSignalFence(g_up.cb, &g_up.fence[s], true);
    g_up.armed[s] = true;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    dkQueueSubmitCommands(g_up.q, dkCmdBufFinishList(g_up.cb));
    dkQueueFlush(g_up.q);
    up_cmd_measure(s);

    if (dkFenceWait(&g_up.fence[s], UP_TEST_WAIT_NS) != DkResult_Success) {
        return UINT32_MAX;
    }
    g_up.armed[s] = false;
    return o2n_up_test_check(read, first);
}

static uint32_t up_edge_once(const DkImageView *src, const DkImageView *mid,
                             const DkImageView *ana, uint32_t *worst) {
    uint32_t *read = (uint32_t *)up_cpu(UP_O_TEST + UP_T_EREAD);
    memset(read, 0, O2N_UP_EDGE_DST * O2N_UP_EDGE_DST * 4u);

    uint32_t s = up_take();
    up_cmd_mark(s);

    DkCopyBuf cb_src = { up_gpu(UP_O_TEST + UP_T_ESRC), O2N_UP_EDGE_SRC * 4u, 0u };
    DkImageRect ir_src = { 0, 0, 0, O2N_UP_EDGE_SRC, O2N_UP_EDGE_SRC, 1u };
    dkCmdBufCopyBufferToImage(g_up.cb, &cb_src, src, &ir_src, 0);

    up_descriptors(s, src, mid, ana, NULL);
    up_begin(s);

    O2nUpRect crop = { O2N_UP_EDGE_CROP_XY, O2N_UP_EDGE_CROP_XY, O2N_UP_EDGE_CROP, O2N_UP_EDGE_CROP };
    O2nUpRect m = { 0, 0, O2N_UP_EDGE_DST, O2N_UP_EDGE_DST };
    up_easu(s, O2N_UP_EDGE_SRC, O2N_UP_EDGE_SRC, crop,
            mid, O2N_UP_EDGE_DST, m,
            ana, O2N_UP_EDGE_DST + 2u, O2N_UP_EDGE_DST + 2u);

    dkCmdBufBarrier(g_up.cb, DkBarrier_Full,
                    DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    DkImageRect ir_mid = { 0, 0, 0, O2N_UP_EDGE_DST, O2N_UP_EDGE_DST, 1u };
    DkCopyBuf cb_read = { up_gpu(UP_O_TEST + UP_T_EREAD), O2N_UP_EDGE_DST * 4u, 0u };
    dkCmdBufCopyImageToBuffer(g_up.cb, mid, &ir_mid, &cb_read, 0);
    dkCmdBufBarrier(g_up.cb, DkBarrier_Full, DkInvalidateFlags_L2Cache);

    dkCmdBufSignalFence(g_up.cb, &g_up.fence[s], true);
    g_up.armed[s] = true;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    dkQueueSubmitCommands(g_up.q, dkCmdBufFinishList(g_up.cb));
    dkQueueFlush(g_up.q);
    up_cmd_measure(s);

    if (dkFenceWait(&g_up.fence[s], UP_TEST_WAIT_NS) != DkResult_Success) {
        return UINT32_MAX;
    }
    g_up.armed[s] = false;
    return o2n_up_edge_check(read, worst);
}

static uint32_t up_fxaa_once(bool fl, uint32_t *blended, uint32_t *first) {
    DkImageFormat fmt = fl ? DkImageFormat_RGBA16_Float : DkImageFormat_RGBA8_Unorm;
    uint32_t bpp = fl ? 8u : 4u;
    DkImageLayout ls, ld;
    if (!up_layout(O2N_UP_FXAA_N, O2N_UP_FXAA_N, 0u, fmt, &ls) ||
        !up_layout(O2N_UP_FXAA_N, O2N_UP_FXAA_N, DkImageFlags_UsageRender, fmt, &ld)) {
        return UINT32_MAX;
    }
    uint32_t o_d = up_align((uint32_t)dkImageLayoutGetSize(&ls),
                            (uint32_t)dkImageLayoutGetAlignment(&ld));
    uint32_t total = up_align(o_d + (uint32_t)dkImageLayoutGetSize(&ld), DK_MEMBLOCK_ALIGNMENT);

    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, total);
    mm.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    DkMemBlock mem = o2n_nvn_memblock(&mm);
    if (!mem) return UINT32_MAX;

    DkImage is, id;
    dkImageInitialize(&is, &ls, mem, 0);
    dkImageInitialize(&id, &ld, mem, o_d);
    DkImageView vs, vd;
    dkImageViewDefaults(&vs, &is);
    dkImageViewDefaults(&vd, &id);

    if (fl) {
        uint16_t *src = (uint16_t *)up_cpu(UP_O_TEST + UP_T_FSRC);
        o2n_up_fxaa_hdr_source(src);
        uint16_t *fill = (uint16_t *)up_cpu(UP_O_TEST + UP_T_FFILL);
        for (uint32_t i = 0; i < O2N_UP_FXAA_N * O2N_UP_FXAA_N * 4u; i++) {
            fill[i] = O2N_UP_HDR_MARKER;
        }
    } else {
        uint32_t *src = (uint32_t *)up_cpu(UP_O_TEST + UP_T_FSRC);
        o2n_up_fxaa_source(src);
        uint32_t *fill = (uint32_t *)up_cpu(UP_O_TEST + UP_T_FFILL);
        for (uint32_t i = 0; i < O2N_UP_FXAA_N * O2N_UP_FXAA_N; i++) {
            fill[i] = O2N_UP_TEST_MARKER;
        }
    }
    memset(up_cpu(UP_O_TEST + UP_T_FREAD), 0, O2N_UP_FXAA_N * O2N_UP_FXAA_N * bpp);

    uint32_t s = up_take();
    up_cmd_mark(s);

    DkImageRect ir = { 0, 0, 0, O2N_UP_FXAA_N, O2N_UP_FXAA_N, 1u };
    DkCopyBuf cb_src = { up_gpu(UP_O_TEST + UP_T_FSRC), O2N_UP_FXAA_N * bpp, 0u };
    dkCmdBufCopyBufferToImage(g_up.cb, &cb_src, &vs, &ir, 0);
    DkCopyBuf cb_fill = { up_gpu(UP_O_TEST + UP_T_FFILL), O2N_UP_FXAA_N * bpp, 0u };
    dkCmdBufCopyBufferToImage(g_up.cb, &cb_fill, &vd, &ir, 0);

    up_descriptors(s, &vs, NULL, NULL, NULL);
    O2nUpRect r = { 0, 0, O2N_UP_FXAA_N, O2N_UP_FXAA_N };
    g_up.tm = fl;
    up_fxaa(s, O2N_UP_FXAA_N, O2N_UP_FXAA_N, r, &vd, O2N_UP_FXAA_N, r);
    g_up.tm = false;

    dkCmdBufBarrier(g_up.cb, DkBarrier_Full,
                    DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    DkCopyBuf cb_read = { up_gpu(UP_O_TEST + UP_T_FREAD), O2N_UP_FXAA_N * bpp, 0u };
    dkCmdBufCopyImageToBuffer(g_up.cb, &vd, &ir, &cb_read, 0);
    dkCmdBufBarrier(g_up.cb, DkBarrier_Full, DkInvalidateFlags_L2Cache);

    dkCmdBufSignalFence(g_up.cb, &g_up.fence[s], true);
    g_up.armed[s] = true;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    dkQueueSubmitCommands(g_up.q, dkCmdBufFinishList(g_up.cb));
    dkQueueFlush(g_up.q);
    up_cmd_measure(s);

    if (dkFenceWait(&g_up.fence[s], UP_TEST_WAIT_NS) != DkResult_Success) {
        g_up.stuck = true;
        return UINT32_MAX;
    }
    g_up.armed[s] = false;

    uint32_t bad;
    if (fl) {
        bad = o2n_up_fxaa_hdr_check((const uint16_t *)up_cpu(UP_O_TEST + UP_T_FREAD),
                                    blended, first);
    } else {
        bad = o2n_up_fxaa_check((const uint32_t *)up_cpu(UP_O_TEST + UP_T_FREAD),
                                blended, first);
    }
    dkMemBlockDestroy(mem);
    return bad;
}

static bool up_selftest(void) {
    static const bool k_try[4][2] = {
        { false, false },
        { true,  true  },
        { true,  false },
        { false, true  }
    };

    DkImageLayout ls, ld, lm, la, les, lem, lea;
    if (!up_layout(O2N_UP_TEST_SRC, O2N_UP_TEST_SRC, 0u, DkImageFormat_RGBA8_Unorm, &ls) ||
        !up_layout(O2N_UP_TEST_DST, O2N_UP_TEST_DST, DkImageFlags_UsageRender,
                   DkImageFormat_RGBA8_Unorm, &ld) ||
        !up_layout(O2N_UP_TEST_DST, O2N_UP_TEST_DST, DkImageFlags_UsageRender,
                   DkImageFormat_RGBA8_Unorm, &lm) ||
        !up_layout(O2N_UP_TEST_DST, O2N_UP_TEST_DST, DkImageFlags_UsageRender,
                   DkImageFormat_RGBA16_Float, &la) ||
        !up_layout(O2N_UP_EDGE_SRC, O2N_UP_EDGE_SRC, 0u, DkImageFormat_RGBA8_Unorm, &les) ||
        !up_layout(O2N_UP_EDGE_DST, O2N_UP_EDGE_DST, DkImageFlags_UsageRender,
                   DkImageFormat_RGBA8_Unorm, &lem) ||
        !up_layout(O2N_UP_EDGE_DST + 2u, O2N_UP_EDGE_DST + 2u, DkImageFlags_UsageRender,
                   DkImageFormat_RGBA16_Float, &lea)) {
        o2n_log(O2N_LOG_ERROR,
                "NVN: upscale: the self-check's images cannot be laid out; "
                "the present keeps the 2D engine's stretch");
        return false;
    }

    uint32_t off = 0u;
    uint32_t o_s = off;
    off = up_align(off + (uint32_t)dkImageLayoutGetSize(&ls),
                   (uint32_t)dkImageLayoutGetAlignment(&ld));
    uint32_t o_d = off;
    off = up_align(off + (uint32_t)dkImageLayoutGetSize(&ld),
                   (uint32_t)dkImageLayoutGetAlignment(&lm));
    uint32_t o_m = off;
    off = up_align(off + (uint32_t)dkImageLayoutGetSize(&lm),
                   (uint32_t)dkImageLayoutGetAlignment(&la));
    uint32_t o_a = off;
    off = up_align(off + (uint32_t)dkImageLayoutGetSize(&la),
                   (uint32_t)dkImageLayoutGetAlignment(&les));
    uint32_t o_es = off;
    off = up_align(off + (uint32_t)dkImageLayoutGetSize(&les),
                   (uint32_t)dkImageLayoutGetAlignment(&lem));
    uint32_t o_em = off;
    off = up_align(off + (uint32_t)dkImageLayoutGetSize(&lem),
                   (uint32_t)dkImageLayoutGetAlignment(&lea));
    uint32_t o_ea = off;
    uint32_t total = up_align(off + (uint32_t)dkImageLayoutGetSize(&lea),
                              DK_MEMBLOCK_ALIGNMENT);

    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, total);
    mm.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    DkMemBlock mem = o2n_nvn_memblock(&mm);
    if (!mem) {
        o2n_log(O2N_LOG_ERROR,
                "NVN: upscale: no memory for the self-check (0x%x bytes); "
                "the present keeps the 2D engine's stretch", total);
        return false;
    }

    DkImage is, id, im, ia, ies, iem, iea;
    dkImageInitialize(&is, &ls, mem, o_s);
    dkImageInitialize(&id, &ld, mem, o_d);
    dkImageInitialize(&im, &lm, mem, o_m);
    dkImageInitialize(&ia, &la, mem, o_a);
    dkImageInitialize(&ies, &les, mem, o_es);
    dkImageInitialize(&iem, &lem, mem, o_em);
    dkImageInitialize(&iea, &lea, mem, o_ea);

    DkImageView vs, vd, vm, va, ves, vem, vea;
    dkImageViewDefaults(&vs, &is);
    dkImageViewDefaults(&vd, &id);
    dkImageViewDefaults(&vm, &im);
    dkImageViewDefaults(&va, &ia);
    dkImageViewDefaults(&ves, &ies);
    dkImageViewDefaults(&vem, &iem);
    dkImageViewDefaults(&vea, &iea);

    o2n_up_test_source((uint32_t *)up_cpu(UP_O_TEST + UP_T_SRC));
    o2n_up_edge_source((uint32_t *)up_cpu(UP_O_TEST + UP_T_ESRC));

    uint32_t bad[4] = { 0, 0, 0, 0 };
    uint32_t eoff[4] = { 0, 0, 0, 0 };
    uint32_t eworst = 0u;
    uint32_t first = 0u;
    bool passed = false;
    bool stuck = false;
    uint32_t picked = 0u;

    for (uint32_t i = 0; i < 4u && !passed && !stuck; i++) {
        g_up.flip_window = k_try[i][0];
        g_up.flip_frag = k_try[i][1];
        bad[i] = up_test_once(&vs, &vd, &vm, &va, &first);
        if (bad[i] == UINT32_MAX) {
            stuck = true;
            break;
        }
        if (g_up.mode == O2N_UP_FSR1 && bad[i] == 0u) {
            uint32_t w = 0u;
            eoff[i] = up_edge_once(&ves, &vem, &vea, &w);
            if (eoff[i] == UINT32_MAX) {
                stuck = true;
                break;
            }
            if (w > eworst) eworst = w;
        }
        bool base_ok = (bad[i] == 0u && eoff[i] <= O2N_UP_EDGE_ALLOW);
        if (base_ok) {
            passed = true;
            picked = i;
        }
    }

    if (stuck) {
        g_up.stuck = true;
        o2n_log(O2N_LOG_ERROR,
                "NVN: upscale: the self-check's GPU work did not finish in %u ms; "
                "the present keeps the 2D engine's stretch",
                (unsigned)(UP_TEST_WAIT_NS / 1000000ll));
        return false;
    }

    if (passed && g_up.fxaa) {
        uint32_t fblend = 0u;
        uint32_t ffirst = 0u;
        uint32_t fbad = up_fxaa_once(false, &fblend, &ffirst);
        if (fbad == UINT32_MAX) {
            o2n_log(O2N_LOG_ERROR,
                    "NVN: upscale: FXAA check could not run (no memory, or the GPU work "
                    "did not finish); the DLSS stand-in keeps its filtered copy");
            passed = false;
        } else if (fbad != 0u || fblend < O2N_UP_FXAA_BLEND) {
            o2n_log(O2N_LOG_ERROR,
                    "NVN: upscale: FXAA check failed (%u wrong texels, the first at %u,%u; "
                    "%u blended, at least %u needed); the DLSS stand-in keeps its filtered copy",
                    fbad, ffirst & 0xFFFFu, ffirst >> 16, fblend, O2N_UP_FXAA_BLEND);
            passed = false;
        } else {
            o2n_log(O2N_LOG_INFO,
                    "NVN: upscale: FXAA check passed (%u texels blended, at least %u needed)",
                    fblend, O2N_UP_FXAA_BLEND);
        }
    }

    if (passed) {
        if (g_up.mode == O2N_UP_FSR1) {
            o2n_log(O2N_LOG_INFO,
                    "NVN: upscale: %s self-check passed (window rows %s, fragment rows %s; "
                    "edge check: %u colour values more than %u levels off, at most %u allowed; "
                    "command memory used: at most %u of %u bytes)",
                    up_label(),
                    g_up.flip_window ? "flipped" : "as-is",
                    g_up.flip_frag ? "flipped" : "as-is",
                    eoff[picked], O2N_UP_EDGE_TOL, O2N_UP_EDGE_ALLOW,
                    g_up.cmd_max, UP_CMD_SIZE);
        } else {
            o2n_log(O2N_LOG_INFO,
                    "NVN: upscale: %s self-check passed (window rows %s, fragment rows %s; "
                    "command memory used: at most %u of %u bytes)",
                    up_label(),
                    g_up.flip_window ? "flipped" : "as-is",
                    g_up.flip_frag ? "flipped" : "as-is",
                    g_up.cmd_max, UP_CMD_SIZE);
        }
    } else {
        const uint32_t *read = (const uint32_t *)up_cpu(UP_O_TEST + UP_T_READ);
        uint32_t fx = first & 0xFFFFu;
        uint32_t fy = first >> 16;
        uint32_t val = (fy < O2N_UP_TEST_DST && fx < O2N_UP_TEST_DST)
                           ? read[fy * O2N_UP_TEST_DST + fx]
                           : 0u;
        o2n_log(O2N_LOG_ERROR,
                "NVN: upscale: %s self-check failed in every orientation "
                "(wrong texels %u, %u, %u, %u; edge check: colour values off %u, %u, %u, %u, "
                "the most by %u levels; last try's first wrong texel at %u,%u = %08x); "
                "the present keeps the 2D engine's stretch",
                up_label(),
                bad[0], bad[1], bad[2], bad[3],
                eoff[0], eoff[1], eoff[2], eoff[3],
                eworst, fx, fy, val);
    }

    dkMemBlockDestroy(mem);
    return passed;
}

static bool up_setup(uint32_t mode, bool fxaa) {
    const struct {
        const uint8_t *data;
        uint32_t       size;
    } k_mods[SH_COUNT] = {
        [SH_VS]       = { upscale_vsh_dksh,   upscale_vsh_dksh_size   },
        [SH_SHARP]    = { upsharp_fsh_dksh,   upsharp_fsh_dksh_size   },
        [SH_EASU]     = { upeasu_fsh_dksh,    upeasu_fsh_dksh_size    },
        [SH_RCAS]     = { uprcas_fsh_dksh,    uprcas_fsh_dksh_size    },
        [SH_EASA]     = { upeasa_fsh_dksh,    upeasa_fsh_dksh_size    },
        [SH_FXAA]     = { upfxaa_fsh_dksh,    upfxaa_fsh_dksh_size    },
        [SH_SHARP_TM] = { upsharptm_fsh_dksh, upsharptm_fsh_dksh_size },
        [SH_EASU_TM]  = { upeasutm_fsh_dksh,  upeasutm_fsh_dksh_size  },
        [SH_RCAS_TM]  = { uprcastm_fsh_dksh,  uprcastm_fsh_dksh_size  },
        [SH_EASA_TM]  = { upeasatm_fsh_dksh,  upeasatm_fsh_dksh_size  },
        [SH_FXAA_TM]  = { upfxaatm_fsh_dksh,  upfxaatm_fsh_dksh_size  },
    };

    g_up.mode = mode;
    g_up.fxaa = fxaa;

    uint32_t off[SH_COUNT];
    uint32_t code_sz[SH_COUNT];
    uint32_t code_off[SH_COUNT];
    uint32_t total = 0u;

    for (uint32_t i = 0; i < SH_COUNT; i++) {
        if (k_mods[i].size < 16u) {
            o2n_log(O2N_LOG_ERROR, "NVN: upscale: built-in shader %u is not a DKSH module", i);
            return false;
        }
        const uint32_t *h = (const uint32_t *)k_mods[i].data;
        if (h[0] != 0x48534B44u || (uint64_t)h[2] + h[3] > k_mods[i].size || h[3] == 0u) {
            o2n_log(O2N_LOG_ERROR, "NVN: upscale: built-in shader %u is not a DKSH module", i);
            return false;
        }
        off[i] = total;
        code_off[i] = h[2];
        code_sz[i] = h[3];
        total = up_align(total + h[3], DK_SHADER_CODE_ALIGNMENT);
    }

    uint32_t code_alloc = up_align(total + DK_SHADER_CODE_UNUSABLE_SIZE, DK_MEMBLOCK_ALIGNMENT);
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, code_alloc);
    mm.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code;
    g_up.code = o2n_nvn_memblock(&mm);

    DkMemBlockMaker dm;
    dkMemBlockMakerDefaults(&dm, g_nvn.dev, UP_DATA_SIZE);
    g_up.data = o2n_nvn_memblock(&dm);

    if (!g_up.code || !g_up.data) {
        o2n_log(O2N_LOG_ERROR, "NVN: upscale: memory blocks (code 0x%x, data 0x%x): failed",
                code_alloc, UP_DATA_SIZE);
        if (g_up.code) {
            dkMemBlockDestroy(g_up.code);
            g_up.code = NULL;
        }
        if (g_up.data) {
            dkMemBlockDestroy(g_up.data);
            g_up.data = NULL;
        }
        return false;
    }

    uint32_t e0 = o2n_nvn_dk_errors();
    uint8_t *code_cpu = (uint8_t *)dkMemBlockGetCpuAddr(g_up.code);
    for (uint32_t i = 0; i < SH_COUNT; i++) {
        memcpy(code_cpu + off[i], k_mods[i].data + code_off[i], code_sz[i]);
        DkShaderMaker sm;
        dkShaderMakerDefaults(&sm, g_up.code, off[i]);
        sm.control = k_mods[i].data;
        dkShaderInitialize(&g_up.sh[i], &sm);
        if (o2n_nvn_dk_errors() != e0 || !dkShaderIsValid(&g_up.sh[i])) {
            o2n_log(O2N_LOG_ERROR, "NVN: upscale: built-in shader %u failed to initialise", i);
            return false;
        }
    }

    memset(dkMemBlockGetCpuAddr(g_up.data), 0, UP_DATA_SIZE);

    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, g_nvn.dev);
    qm.flags = DkQueueFlags_Graphics | DkQueueFlags_MediumPrio | DkQueueFlags_DisableZcull;
    g_up.q = dkQueueCreate(&qm);
    if (g_up.q) {
        DkCmdBufMaker cbm;
        dkCmdBufMakerDefaults(&cbm, g_nvn.dev);
        g_up.cb = dkCmdBufCreate(&cbm);
    }
    if (!g_up.cb || o2n_nvn_dk_errors() != e0) {
        o2n_log(O2N_LOG_ERROR, "NVN: upscale: queue or command buffer creation failed");
        return false;
    }

    dkRasterizerStateDefaults(&g_up.rs);
    g_up.rs.cullMode = DkFace_None;
    dkColorStateDefaults(&g_up.cs);
    dkColorWriteStateDefaults(&g_up.cws);
    dkDepthStencilStateDefaults(&g_up.ds);
    g_up.ds.depthTestEnable = false;
    g_up.ds.depthWriteEnable = false;

    return up_selftest();
}

static bool up_mid(uint32_t w, uint32_t h) {
    if (g_up.mid_mem) return w <= g_up.mid_w && h <= g_up.mid_h;

    DkImageLayout l, la;
    if (!up_layout(w, h, DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine,
                   DkImageFormat_RGBA8_Unorm, &l) ||
        !up_layout(w + 2u, h + 2u, DkImageFlags_UsageRender,
                   DkImageFormat_RGBA16_Float, &la)) {
        return false;
    }

    uint32_t a = (uint32_t)dkImageLayoutGetAlignment(&l);
    uint32_t aa = (uint32_t)dkImageLayoutGetAlignment(&la);
    uint32_t o_ana = up_align((uint32_t)dkImageLayoutGetSize(&l), a > aa ? a : aa);
    uint32_t total = up_align(o_ana + (uint32_t)dkImageLayoutGetSize(&la), DK_MEMBLOCK_ALIGNMENT);

    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, total);
    mm.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    g_up.mid_mem = o2n_nvn_memblock(&mm);
    if (!g_up.mid_mem) {
        o2n_log(O2N_LOG_ERROR, "NVN: upscale: intermediate memory (%u KiB): failed", total >> 10);
        return false;
    }

    dkImageInitialize(&g_up.mid, &l, g_up.mid_mem, 0);
    dkImageInitialize(&g_up.ana, &la, g_up.mid_mem, o_ana);
    g_up.mid_w = w;
    g_up.mid_h = h;
    o2n_log(O2N_LOG_INFO, "NVN: upscale: intermediate %ux%u allocated (%u KiB)",
            w, h, total >> 10);
    return true;
}

static bool up_fmid(uint32_t w, uint32_t h) {
    if (g_up.fmid_mem && w <= g_up.fmid_w && h <= g_up.fmid_h) return true;
    if (g_up.fmid_failed) return false;

    if (g_up.fmid_mem) {
        if (w < g_up.fmid_w) w = g_up.fmid_w;
        if (h < g_up.fmid_h) h = g_up.fmid_h;
        dkQueueWaitIdle(g_up.q);
        dkMemBlockDestroy(g_up.fmid_mem);
        g_up.fmid_mem = NULL;
        g_up.fmid_w = 0;
        g_up.fmid_h = 0;
    }

    DkImageLayout l, la;
    if (!up_layout(w, h, DkImageFlags_UsageRender, DkImageFormat_RGBA16_Float, &l) ||
        !up_layout(w + 2u, h + 2u, DkImageFlags_UsageRender, DkImageFormat_RGBA16_Float, &la)) {
        g_up.fmid_failed = true;
        o2n_log(O2N_LOG_ERROR, "NVN: upscale: float intermediate layout (%ux%u) failed", w, h);
        return false;
    }

    uint32_t o_ana = up_align((uint32_t)dkImageLayoutGetSize(&l),
                              (uint32_t)dkImageLayoutGetAlignment(&la));
    uint32_t total = up_align(o_ana + (uint32_t)dkImageLayoutGetSize(&la), DK_MEMBLOCK_ALIGNMENT);

    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, total);
    mm.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    g_up.fmid_mem = o2n_nvn_memblock(&mm);
    if (!g_up.fmid_mem) {
        g_up.fmid_failed = true;
        o2n_log(O2N_LOG_ERROR, "NVN: upscale: float intermediate memory (%u KiB) failed",
                total >> 10);
        return false;
    }

    dkImageInitialize(&g_up.fmid, &l, g_up.fmid_mem, 0);
    dkImageInitialize(&g_up.fana, &la, g_up.fmid_mem, o_ana);
    g_up.fmid_w = w;
    g_up.fmid_h = h;
    o2n_log(O2N_LOG_INFO, "NVN: upscale: float intermediate %ux%u allocated (%u KiB)",
            w, h, total >> 10);
    return true;
}

static bool up_fx(uint32_t w, uint32_t h, bool fl) {
    if (g_up.fx_mem && w <= g_up.fx_w && h <= g_up.fx_h && fl == g_up.fx_fl) return true;
    if (g_up.fx_failed) return false;

    if (g_up.fx_mem) {
        if (fl == g_up.fx_fl) {
            if (w < g_up.fx_w) w = g_up.fx_w;
            if (h < g_up.fx_h) h = g_up.fx_h;
        }
        dkQueueWaitIdle(g_up.q);
        dkMemBlockDestroy(g_up.fx_mem);
        g_up.fx_mem = NULL;
        g_up.fx_w = 0;
        g_up.fx_h = 0;
    }

    DkImageFormat fmt = fl ? DkImageFormat_RGBA16_Float : DkImageFormat_RGBA8_Unorm;
    DkImageLayout l;
    if (!up_layout(w, h, DkImageFlags_UsageRender, fmt, &l)) {
        g_up.fx_failed = true;
        o2n_log(O2N_LOG_ERROR, "NVN: upscale: FXAA buffer layout (%ux%u, %s) failed",
                w, h, fl ? "RGBA16F" : "RGBA8");
        return false;
    }

    uint32_t total = up_align((uint32_t)dkImageLayoutGetSize(&l), DK_MEMBLOCK_ALIGNMENT);
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, total);
    mm.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    g_up.fx_mem = o2n_nvn_memblock(&mm);
    if (!g_up.fx_mem) {
        g_up.fx_failed = true;
        o2n_log(O2N_LOG_ERROR, "NVN: upscale: FXAA buffer memory (%u KiB) failed", total >> 10);
        return false;
    }

    dkImageInitialize(&g_up.fx, &l, g_up.fx_mem, 0);
    g_up.fx_w = w;
    g_up.fx_h = h;
    g_up.fx_fl = fl;
    o2n_log(O2N_LOG_INFO, "NVN: upscale: FXAA buffer %ux%u (%s, %u KiB) allocated",
            w, h, fl ? "RGBA16F" : "RGBA8", total >> 10);
    return true;
}

static uint32_t up_hdr_once(uint32_t *first) {
    DkImageLayout ls, ld, lm, la;
    if (!up_layout(O2N_UP_TEST_SRC, O2N_UP_TEST_SRC, 0u, DkImageFormat_RGBA16_Float, &ls) ||
        !up_layout(O2N_UP_TEST_DST, O2N_UP_TEST_DST, DkImageFlags_UsageRender,
                   DkImageFormat_RGBA16_Float, &ld) ||
        !up_layout(O2N_UP_TEST_DST, O2N_UP_TEST_DST, DkImageFlags_UsageRender,
                   DkImageFormat_RGBA16_Float, &lm) ||
        !up_layout(O2N_UP_TEST_DST, O2N_UP_TEST_DST, DkImageFlags_UsageRender,
                   DkImageFormat_RGBA16_Float, &la)) {
        return UINT32_MAX;
    }

    uint32_t off = 0u;
    uint32_t o_s = off;
    off = up_align(off + (uint32_t)dkImageLayoutGetSize(&ls),
                   (uint32_t)dkImageLayoutGetAlignment(&ld));
    uint32_t o_d = off;
    off = up_align(off + (uint32_t)dkImageLayoutGetSize(&ld),
                   (uint32_t)dkImageLayoutGetAlignment(&lm));
    uint32_t o_m = off;
    off = up_align(off + (uint32_t)dkImageLayoutGetSize(&lm),
                   (uint32_t)dkImageLayoutGetAlignment(&la));
    uint32_t o_a = off;
    uint32_t total = up_align(off + (uint32_t)dkImageLayoutGetSize(&la),
                              DK_MEMBLOCK_ALIGNMENT);

    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, total);
    mm.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    DkMemBlock mem = o2n_nvn_memblock(&mm);
    if (!mem) return UINT32_MAX;

    DkImage is, id, im, ia;
    dkImageInitialize(&is, &ls, mem, o_s);
    dkImageInitialize(&id, &ld, mem, o_d);
    dkImageInitialize(&im, &lm, mem, o_m);
    dkImageInitialize(&ia, &la, mem, o_a);

    DkImageView vs, vd, vm, va;
    dkImageViewDefaults(&vs, &is);
    dkImageViewDefaults(&vd, &id);
    dkImageViewDefaults(&vm, &im);
    dkImageViewDefaults(&va, &ia);

    o2n_up_hdr_source((uint16_t *)up_cpu(UP_O_TEST + UP_T_HSRC));
    uint16_t *fill = (uint16_t *)up_cpu(UP_O_TEST + UP_T_HFILL);
    for (uint32_t i = 0; i < O2N_UP_TEST_DST * O2N_UP_TEST_DST * 4u; i++) {
        fill[i] = O2N_UP_HDR_MARKER;
    }
    memset(up_cpu(UP_O_TEST + UP_T_HREAD), 0, O2N_UP_TEST_DST * O2N_UP_TEST_DST * 8u);

    uint32_t s = up_take();
    up_cmd_mark(s);

    DkCopyBuf cb_src = { up_gpu(UP_O_TEST + UP_T_HSRC), O2N_UP_TEST_SRC * 8u, 0u };
    DkImageRect ir_src = { 0, 0, 0, O2N_UP_TEST_SRC, O2N_UP_TEST_SRC, 1u };
    dkCmdBufCopyBufferToImage(g_up.cb, &cb_src, &vs, &ir_src, 0);

    DkCopyBuf cb_fill = { up_gpu(UP_O_TEST + UP_T_HFILL), O2N_UP_TEST_DST * 8u, 0u };
    DkImageRect ir_dst = { 0, 0, 0, O2N_UP_TEST_DST, O2N_UP_TEST_DST, 1u };
    dkCmdBufCopyBufferToImage(g_up.cb, &cb_fill, &vd, &ir_dst, 0);

    up_descriptors(s, &vs, &vm, &va, NULL);
    O2nUpRect crop = { O2N_UP_TEST_CROP_X, O2N_UP_TEST_CROP_Y, O2N_UP_TEST_CROP, O2N_UP_TEST_CROP };
    O2nUpRect r = { 0, 0, O2N_UP_TEST_RECT, O2N_UP_TEST_RECT };
    g_up.tm = true;
    up_record(s, O2N_UP_TEST_SRC, O2N_UP_TEST_SRC, crop, &vd, O2N_UP_TEST_DST, r,
              &vm, O2N_UP_TEST_DST, O2N_UP_TEST_DST,
              &va, O2N_UP_TEST_DST, O2N_UP_TEST_DST);
    g_up.tm = false;

    dkCmdBufBarrier(g_up.cb, DkBarrier_Full,
                    DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    DkCopyBuf cb_read = { up_gpu(UP_O_TEST + UP_T_HREAD), O2N_UP_TEST_DST * 8u, 0u };
    dkCmdBufCopyImageToBuffer(g_up.cb, &vd, &ir_dst, &cb_read, 0);
    dkCmdBufBarrier(g_up.cb, DkBarrier_Full, DkInvalidateFlags_L2Cache);

    dkCmdBufSignalFence(g_up.cb, &g_up.fence[s], true);
    g_up.armed[s] = true;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    dkQueueSubmitCommands(g_up.q, dkCmdBufFinishList(g_up.cb));
    dkQueueFlush(g_up.q);
    up_cmd_measure(s);

    if (dkFenceWait(&g_up.fence[s], UP_TEST_WAIT_NS) != DkResult_Success) {
        g_up.stuck = true;
        return UINT32_MAX;
    }
    g_up.armed[s] = false;

    uint32_t bad = o2n_up_hdr_check((const uint16_t *)up_cpu(UP_O_TEST + UP_T_HREAD), first);
    dkMemBlockDestroy(mem);
    return bad;
}

static void up_timing(uint32_t s, O2nUpRect src, O2nUpRect dst) {
    const volatile uint64_t *ts = (const volatile uint64_t *)up_cpu(s * UP_SLICE + UP_O_TS);
    uint64_t a = ts[1];
    uint64_t e = ts[3];
    if (a && e > a) {
        uint64_t d = e - a;
        g_up.ticks += d;
        g_up.w_ticks += d;
        g_up.timed++;
        g_up.w_timed++;
    }

    uint64_t p = g_up.presents;
    bool due = (p == 64u || p == 1024u || p == 8192u || (p != 0u && (p & 0xFFFFu) == 0u));
    if (due && g_up.timed > 0u && g_up.lines < 32u) {
        g_up.lines++;
        uint64_t us = g_up.ticks * 625ull / 384ull / 1000ull / g_up.timed;
        o2n_log(O2N_LOG_INFO,
                "NVN: upscale: %llu presents, %u.%02u ms GPU per pass (%ux%u -> %ux%u, %u timed)",
                (unsigned long long)p, (unsigned)(us / 1000ull), (unsigned)((us % 1000ull) / 10ull),
                src.w, src.h, dst.w, dst.h, g_up.timed);
        g_up.ticks = 0;
        g_up.timed = 0;
    }
}

static void up_note(O2nUpRect crop, O2nUpRect dst) {
    uint64_t px = (uint64_t)crop.w * crop.h;
    if (g_up.w_n == 0u || px < (uint64_t)g_up.w_min_w * g_up.w_min_h) {
        g_up.w_min_w = crop.w;
        g_up.w_min_h = crop.h;
    }
    if (g_up.w_n == 0u || px > (uint64_t)g_up.w_max_w * g_up.w_max_h) {
        g_up.w_max_w = crop.w;
        g_up.w_max_h = crop.h;
    }
    g_up.w_n++;
    g_up.w_sw += crop.w;
    g_up.w_sh += crop.h;
    g_up.w_dst_w = dst.w;
    g_up.w_dst_h = dst.h;
}

void o2n_up_window_log(uint64_t frames) {
    if (!g_up.w_n || !frames) return;
    uint64_t us = g_up.w_timed ? (g_up.w_ticks * 625ull / 384ull / 1000ull / g_up.w_timed) : 0ull;
    uint64_t pf10 = (g_up.w_n * 10ull) / frames;
    o2n_log(O2N_LOG_INFO,
            "NVN: upscale: %s %llu passes (%llu.%llu/frame), src min %ux%u max %ux%u avg %ux%u "
            "-> %ux%u, %llu.%02llu ms GPU (%u timed)",
            up_label(),
            (unsigned long long)g_up.w_n,
            (unsigned long long)(pf10 / 10ull), (unsigned long long)(pf10 % 10ull),
            g_up.w_min_w, g_up.w_min_h,
            g_up.w_max_w, g_up.w_max_h,
            (unsigned)(g_up.w_sw / g_up.w_n), (unsigned)(g_up.w_sh / g_up.w_n),
            g_up.w_dst_w, g_up.w_dst_h,
            (unsigned long long)(us / 1000ull), (unsigned long long)((us % 1000ull) / 10ull),
            g_up.w_timed);
    g_up.w_n = 0;
    g_up.w_sw = 0;
    g_up.w_sh = 0;
    g_up.w_ticks = 0;
    g_up.w_timed = 0;
}

bool o2n_up_wants(uint32_t mode, O2nUpRect src, O2nUpRect dst, uint32_t nvn_format) {
    static bool told;
    if (mode == O2N_UP_NONE || mode >= O2N_UP_COUNT) return false;
    if (g_up.tried && !g_up.ready) return false;
#ifndef O2N_UAM_PATCHED
    if (!g_up.tried) {
        g_up.tried = true;
        o2n_log(O2N_LOG_ERROR, "NVN: upscale: built without shader compiler support");
    }
    return false;
#else
    if (src.w >= dst.w && src.h >= dst.h) return false;
    if (!up_format_ok(nvn_format)) {
        if (!told) {
            told = true;
            o2n_log(O2N_LOG_INFO, "NVN: upscale: window format 0x%x is not supported", nvn_format);
        }
        return false;
    }
    return true;
#endif
}

void o2n_up_failed(void) {
    g_up.tried = true;
    g_up.ready = false;
}

bool o2n_up_present(uint32_t mode, const DkFence *before, const DkImage *src,
                    uint32_t src_nvn_format, uint32_t tex_w, uint32_t tex_h,
                    O2nUpRect crop, const DkImage *target, uint32_t target_w,
                    uint32_t target_h, O2nUpRect dst, DkFence *done) {
    if (!g_up.tried) {
        g_up.tried = true;
        g_up.ready = up_setup(mode, false);
    }
    if (!g_up.ready || mode != g_up.mode) return false;
    bool fsr = (mode == O2N_UP_FSR1);
    if (fsr && !up_mid(target_w, target_h)) return false;
    if (!crop.w || !crop.h || dst.x + dst.w > target_w || dst.y + dst.h > target_h) {
        return false;
    }

    uint32_t s = up_take();
    if (g_up.presents > 0u) up_timing(s, crop, dst);
    else up_cmd_mark(s);
    g_up.presents++;

    if (before) dkCmdBufWaitFence(g_up.cb, (DkFence *)before);

    DkImageView sv, tv, mv, av;
    dkImageViewDefaults(&sv, src);
    sv.format = nvn_window_raw_format(src_nvn_format);
    dkImageViewDefaults(&tv, target);
    if (fsr) {
        dkImageViewDefaults(&mv, &g_up.mid);
        dkImageViewDefaults(&av, &g_up.ana);
    }
    up_descriptors(s, &sv, fsr ? &mv : NULL, fsr ? &av : NULL, NULL);

    uint64_t *ts = (uint64_t *)up_cpu(s * UP_SLICE + UP_O_TS);
    ts[0] = ts[1] = ts[2] = ts[3] = 0u;
    dkCmdBufReportCounter(g_up.cb, DkCounter_Timestamp, up_gpu(s * UP_SLICE + UP_O_TS));

    up_record(s, tex_w, tex_h, crop, &tv, target_h, dst,
              fsr ? &mv : NULL, g_up.mid_w, g_up.mid_h,
              fsr ? &av : NULL, g_up.mid_w + 2u, g_up.mid_h + 2u);

    dkCmdBufReportCounter(g_up.cb, DkCounter_Timestamp,
                          up_gpu(s * UP_SLICE + UP_O_TS + 16u));
    dkCmdBufSignalFence(g_up.cb, done, true);
    dkCmdBufSignalFence(g_up.cb, &g_up.fence[s], false);
    g_up.armed[s] = true;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    dkQueueSubmitCommands(g_up.q, dkCmdBufFinishList(g_up.cb));
    dkQueueFlush(g_up.q);

    up_note(crop, dst);
    if (g_up.presents == 1u) {
        up_cmd_measure(s);
        o2n_log(O2N_LOG_INFO,
                "NVN: upscale: first present (%s, %ux%u -> %ux%u, cmd max %u / %u bytes)",
                up_label(), crop.w, crop.h, dst.w, dst.h, g_up.cmd_max, UP_CMD_SIZE);
    }
    return true;
}

bool o2n_up_scene_ready(uint32_t mode, bool fxaa, uint32_t nvn_format, uint32_t w, uint32_t h) {
    static bool told;
    if ((mode == O2N_UP_NONE && !fxaa) || mode >= O2N_UP_COUNT) return false;
    if (g_up.tried && !g_up.ready) return false;
#ifndef O2N_UAM_PATCHED
    if (!g_up.tried) {
        g_up.tried = true;
        o2n_log(O2N_LOG_ERROR, "NVN: upscale: built without shader compiler support");
    }
    return false;
#else
    if (!up_byte_format(nvn_format)) {
        if (!told) {
            told = true;
            o2n_log(O2N_LOG_INFO, "NVN: upscale: scene format 0x%x is not supported", nvn_format);
        }
        return false;
    }
    if (!g_up.tried) {
        g_up.tried = true;
        g_up.ready = up_setup(mode, fxaa);
    }
    if (!g_up.ready || g_up.stuck || !up_same(mode, fxaa)) return false;
    if (!up_mid(w, h)) return false;
    if (fxaa && mode == O2N_UP_FSR1 && !up_fx(w, h, false)) return false;
    return true;
#endif
}

bool o2n_up_scene(uint32_t mode, bool fxaa, const DkFence *before, const DkImage *img,
                  uint32_t w, uint32_t h, O2nUpRect vr, DkFence *done) {
    if (!g_up.ready || g_up.stuck || !up_same(mode, fxaa)) return false;
    if (!g_up.mid_mem || w > g_up.mid_w || h > g_up.mid_h) return false;
    if (!vr.w || !vr.h || vr.x + vr.w > w || vr.y + vr.h > h) return false;
    bool fsr = (mode == O2N_UP_FSR1);
    if (fxaa && fsr && (!g_up.fx_mem || w > g_up.fx_w || h > g_up.fx_h || g_up.fx_fl)) {
        return false;
    }

    O2nUpRect crop = o2n_up_window_rect(vr, h, g_up.flip_window);
    O2nUpRect dst = { 0, 0, w, h };
    O2nUpRect fr = { 0, 0, crop.w, crop.h };

    uint32_t s = up_take();
    if (g_up.presents > 0u) up_timing(s, crop, dst);
    else up_cmd_mark(s);
    g_up.presents++;

    if (before) dkCmdBufWaitFence(g_up.cb, (DkFence *)before);

    DkImageView tv, mv, av, xv;
    dkImageViewDefaults(&tv, img);
    tv.format = DkImageFormat_RGBA8_Unorm;
    dkImageViewDefaults(&mv, &g_up.mid);
    dkImageViewDefaults(&av, &g_up.ana);

    uint64_t *ts = (uint64_t *)up_cpu(s * UP_SLICE + UP_O_TS);
    ts[0] = ts[1] = ts[2] = ts[3] = 0u;
    dkCmdBufReportCounter(g_up.cb, DkCounter_Timestamp, up_gpu(s * UP_SLICE + UP_O_TS));

    if (fxaa && fsr) {
        dkImageViewDefaults(&xv, &g_up.fx);
        up_descriptors(s, &xv, &mv, &av, &tv);
        up_fxaa(s, w, h, crop, &xv, g_up.fx_h, fr);
        dkCmdBufBarrier(g_up.cb, DkBarrier_Fragments, DkInvalidateFlags_Image);
        up_record(s, g_up.fx_w, g_up.fx_h, fr, &tv, h, dst,
                  &mv, g_up.mid_w, g_up.mid_h, &av, g_up.mid_w + 2u, g_up.mid_h + 2u);
    } else if (fxaa) {
        up_descriptors(s, &mv, NULL, NULL, &tv);
        up_fxaa(s, w, h, crop, &mv, g_up.mid_h, fr);
        dkCmdBufBarrier(g_up.cb, DkBarrier_Fragments, DkInvalidateFlags_Image);
        up_record(s, g_up.mid_w, g_up.mid_h, fr, &tv, h, dst,
                  NULL, 0, 0, NULL, 0, 0);
    } else if (fsr) {
        up_descriptors(s, &tv, &mv, &av, NULL);
        up_record(s, w, h, crop, &tv, h, dst,
                  &mv, g_up.mid_w, g_up.mid_h, &av, g_up.mid_w + 2u, g_up.mid_h + 2u);
    } else {
        DkImageRect sr = { crop.x, crop.y, 0u, crop.w, crop.h, 1u };
        DkImageRect dr = { 0u, 0u, 0u, crop.w, crop.h, 1u };
        dkCmdBufCopyImage(g_up.cb, &tv, &sr, &mv, &dr, 0);
        up_descriptors(s, &mv, NULL, NULL, NULL);
        up_record(s, g_up.mid_w, g_up.mid_h, fr, &tv, h, dst,
                  NULL, 0, 0, NULL, 0, 0);
    }

    dkCmdBufReportCounter(g_up.cb, DkCounter_Timestamp,
                          up_gpu(s * UP_SLICE + UP_O_TS + 16u));
    dkCmdBufSignalFence(g_up.cb, done, true);
    dkCmdBufSignalFence(g_up.cb, &g_up.fence[s], false);
    g_up.armed[s] = true;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    dkQueueSubmitCommands(g_up.q, dkCmdBufFinishList(g_up.cb));
    dkQueueFlush(g_up.q);

    up_note(crop, dst);
    if (g_up.presents == 1u) {
        up_cmd_measure(s);
        o2n_log(O2N_LOG_INFO,
                "NVN: upscale: first scene pass (%s, %ux%u -> %ux%u, cmd max %u / %u bytes)",
                up_label(), crop.w, crop.h, dst.w, dst.h, g_up.cmd_max, UP_CMD_SIZE);
    }
    return true;
}

bool o2n_up_dlss_ready(uint32_t mode, bool fxaa, uint32_t in_format, uint32_t out_format,
                       uint32_t w, uint32_t h, uint32_t fx_w, uint32_t fx_h) {
    static bool told;
    if ((mode == O2N_UP_NONE && !fxaa) || mode >= O2N_UP_COUNT) return false;
    if (g_up.tried && !g_up.ready) return false;
#ifndef O2N_UAM_PATCHED
    if (!g_up.tried) {
        g_up.tried = true;
        o2n_log(O2N_LOG_ERROR, "NVN: upscale: built without shader compiler support");
    }
    return false;
#else
    bool fl = up_float_format(in_format) && up_float_format(out_format);
    bool by = up_byte_format(in_format) && up_byte_format(out_format);
    if (!fl && !by) {
        if (!told) {
            told = true;
            o2n_log(O2N_LOG_INFO,
                    "NVN: upscale: DLSS format pair 0x%x -> 0x%x is not supported",
                    in_format, out_format);
        }
        return false;
    }

    if (!g_up.tried) {
        g_up.tried = true;
        g_up.ready = up_setup(mode, fxaa);
    }
    if (!g_up.ready || g_up.stuck || !up_same(mode, fxaa)) return false;

    if (fl && !g_up.hdr_tried) {
        g_up.hdr_tried = true;
        uint32_t first = 0u;
        uint32_t bad = up_hdr_once(&first);
        g_up.hdr_ok = (bad == 0u);
        if (g_up.hdr_ok) {
            o2n_log(O2N_LOG_INFO, "NVN: upscale: float (RGBA16F) self-check passed");
        } else {
            o2n_log(O2N_LOG_ERROR,
                    "NVN: upscale: float (RGBA16F) self-check failed (%u wrong, first at %u,%u)",
                    bad, first & 0xFFFFu, first >> 16);
        }
        if (g_up.hdr_ok && fxaa) {
            uint32_t fblend = 0u;
            uint32_t ffirst = 0u;
            uint32_t fbad = up_fxaa_once(true, &fblend, &ffirst);
            if (fbad == UINT32_MAX) {
                o2n_log(O2N_LOG_ERROR,
                        "NVN: upscale: float FXAA check could not run");
                g_up.hdr_ok = false;
            } else if (fbad != 0u || fblend < O2N_UP_FXAA_BLEND) {
                o2n_log(O2N_LOG_ERROR,
                        "NVN: upscale: float FXAA check failed (%u wrong, first %u,%u, %u blended)",
                        fbad, ffirst & 0xFFFFu, ffirst >> 16, fblend);
                g_up.hdr_ok = false;
            } else {
                o2n_log(O2N_LOG_INFO,
                        "NVN: upscale: float FXAA check passed (%u texels blended)", fblend);
            }
        }
    }

    if ((fl && !g_up.hdr_ok) || g_up.stuck) return false;
    if (mode == O2N_UP_FSR1 && !up_fmid(w, h)) return false;
    if (fxaa && fx_w != 0u && !up_fx(fx_w, fx_h, fl)) return false;
    return true;
#endif
}

bool o2n_up_dlss(uint32_t mode, bool fxaa, const DkFence *before, const DkImage *in,
                 uint32_t in_format, uint32_t in_w, uint32_t in_h, O2nUpRect crop,
                 const DkImage *out, uint32_t out_format, uint32_t out_w, uint32_t out_h,
                 O2nUpRect dst, DkFence *done) {
    static uint32_t logged;
    static uint32_t last;

    (void)out_format;
    bool fl = up_float_format(in_format);
    bool same = (crop.w == dst.w && crop.h == dst.h);
    bool fsr = (mode == O2N_UP_FSR1 && !same);
    bool fx = (fxaa && !same);

    if (!g_up.ready || g_up.stuck || !up_same(mode, fxaa)) return false;
    if (fl && !g_up.hdr_ok) return false;
    if (same && !fxaa) return false;
    if (!crop.w || !crop.h || crop.x + crop.w > in_w || crop.y + crop.h > in_h) return false;
    if (!dst.w || !dst.h || dst.x + dst.w > out_w || dst.y + dst.h > out_h) return false;
    if (crop.w > dst.w || crop.h > dst.h) return false;
    if (fsr && (!g_up.fmid_mem || dst.w > g_up.fmid_w || dst.h > g_up.fmid_h)) return false;
    if (fx && (!g_up.fx_mem || crop.w > g_up.fx_w || crop.h > g_up.fx_h || g_up.fx_fl != fl)) {
        return false;
    }

    uint32_t s = up_take();
    if (g_up.presents > 0u) up_timing(s, crop, dst);
    else up_cmd_mark(s);
    g_up.presents++;

    if (before) dkCmdBufWaitFence(g_up.cb, (DkFence *)before);

    DkImageView sv, tv, mv, av, xv;
    dkImageViewDefaults(&sv, in);
    dkImageViewDefaults(&tv, out);
    if (!fl) {
        sv.format = DkImageFormat_RGBA8_Unorm;
        tv.format = DkImageFormat_RGBA8_Unorm;
    }
    if (fsr) {
        dkImageViewDefaults(&mv, &g_up.fmid);
        dkImageViewDefaults(&av, &g_up.fana);
    }
    if (fx) {
        dkImageViewDefaults(&xv, &g_up.fx);
    }

    up_descriptors(s, fx ? &xv : &sv, fsr ? &mv : NULL, fsr ? &av : NULL, &sv);

    uint64_t *ts = (uint64_t *)up_cpu(s * UP_SLICE + UP_O_TS);
    ts[0] = ts[1] = ts[2] = ts[3] = 0u;
    dkCmdBufReportCounter(g_up.cb, DkCounter_Timestamp, up_gpu(s * UP_SLICE + UP_O_TS));

    g_up.tm = fl;
    if (fxaa) {
        if (same) {
            up_fxaa(s, in_w, in_h, crop, &tv, out_h, dst);
        } else {
            O2nUpRect fr = { 0, 0, crop.w, crop.h };
            up_fxaa(s, in_w, in_h, crop, &xv, g_up.fx_h, fr);
            dkCmdBufBarrier(g_up.cb, DkBarrier_Fragments, DkInvalidateFlags_Image);
        }
    }
    if (!same) {
        O2nUpRect r_in = fx ? (O2nUpRect){ 0, 0, crop.w, crop.h } : crop;
        uint32_t iw = fx ? g_up.fx_w : in_w;
        uint32_t ih = fx ? g_up.fx_h : in_h;
        up_record(s, iw, ih, r_in, &tv, out_h, dst,
                  fsr ? &mv : NULL, g_up.fmid_w, g_up.fmid_h,
                  fsr ? &av : NULL, g_up.fmid_w + 2u, g_up.fmid_h + 2u);
    }
    g_up.tm = false;

    dkCmdBufReportCounter(g_up.cb, DkCounter_Timestamp,
                          up_gpu(s * UP_SLICE + UP_O_TS + 16u));
    dkCmdBufSignalFence(g_up.cb, done, true);
    dkCmdBufSignalFence(g_up.cb, &g_up.fence[s], false);
    g_up.armed[s] = true;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    dkQueueSubmitCommands(g_up.q, dkCmdBufFinishList(g_up.cb));
    dkQueueFlush(g_up.q);

    up_note(crop, dst);
    uint32_t key = (crop.w << 16) ^ crop.h ^ (dst.w << 8) ^ (in_format << 24);
    if (logged < 16u && (logged == 0u || key != last)) {
        logged++;
        last = key;
        if (g_up.presents == 1u) up_cmd_measure(s);
        o2n_log(O2N_LOG_INFO,
                "NVN: upscale: DLSS %s (%ux%u -> %ux%u, fmt 0x%x%s)",
                up_label(), crop.w, crop.h, dst.w, dst.h, in_format,
                same ? ", FXAA only" : "");
    }
    return true;
}

void o2n_up_fini(void) {
    if (g_up.stuck) {
        memset(&g_up, 0, sizeof(g_up));
        return;
    }
    if (g_up.q) {
        dkQueueWaitIdle(g_up.q);
        dkQueueDestroy(g_up.q);
    }
    if (g_up.cb) dkCmdBufDestroy(g_up.cb);
    if (g_up.mid_mem) dkMemBlockDestroy(g_up.mid_mem);
    if (g_up.fmid_mem) dkMemBlockDestroy(g_up.fmid_mem);
    if (g_up.fx_mem) dkMemBlockDestroy(g_up.fx_mem);
    if (g_up.data) dkMemBlockDestroy(g_up.data);
    if (g_up.code) dkMemBlockDestroy(g_up.code);
    memset(&g_up, 0, sizeof(g_up));
}
