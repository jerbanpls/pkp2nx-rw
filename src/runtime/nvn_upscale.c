/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Upscaling and FXAA with fragment shaders (o2n/upscale.h, src/shaders/up*).
 * Everything here runs on the NVN service thread. Three callers in nvn_dk.c:
 *   o2n_up_present  a window texture onto the swapchain image, in place of
 *                   the 2D engine's bilinear copy
 *   o2n_up_scene    the game's own stretch of its scene, inside one texture
 *   o2n_up_dlss     what the game asks of DLSS, also on linear light: float
 *                   colour goes through a reversible tone map in the shaders
 *                   (the _TM variants)
 *
 * The passes have a queue of their own. NVN state outlives command buffers,
 * and the replay counts on what the game's queue has bound; here nothing of
 * it is touched. Fences put the work in order: the caller's queue signals
 * `before`, this queue waits for it, draws and signals `done`, and the
 * caller's queue waits for that.
 *
 * Colours are read and written as the bytes the game stored, not converted
 * from sRGB: a display shows them like that, and FSR 1 is made for encoded
 * values.
 *
 * Which way a window's rows run in memory, for the viewport and for
 * gl_FragCoord, depends on the origin mode the device was made with. The
 * set-up finds it by trying the passes on a small pattern; if none of the
 * four ways gives the right texels, the caller keeps its plain copy. */

#include <stddef.h>
#include <string.h>

#include <switch.h>

#include <deko3d.h>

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

/* The vertex shader, the passes, and the passes again with the tone map. */
enum {
    SH_VS,
    SH_SHARP, /* bilinear and sharpening; plain bilinear at strength 0 */
    SH_EASU,  /* FSR 1's upscale, from the source and its edges */
    SH_RCAS,  /* FSR 1's sharpening */
    SH_EASA,  /* the edges of the source, for EASU */
    SH_FXAA,
    SH_TM = SH_FXAA, /* added to a pass: its variant with the tone map */
    SH_COUNT = SH_FXAA + SH_TM + 1
};

static const struct {
    const uint8_t *file;
    const size_t *size;
} k_shaders[SH_COUNT] = {
#define SHADER(name) {name##_dksh, &name##_dksh_size}
    [SH_VS] = SHADER(upscale_vsh),
    [SH_SHARP] = SHADER(upsharp_fsh),
    [SH_EASU] = SHADER(upeasu_fsh),
    [SH_RCAS] = SHADER(uprcas_fsh),
    [SH_EASA] = SHADER(upeasa_fsh),
    [SH_FXAA] = SHADER(upfxaa_fsh),
    [SH_SHARP + SH_TM] = SHADER(upsharptm_fsh),
    [SH_EASU + SH_TM] = SHADER(upeasutm_fsh),
    [SH_RCAS + SH_TM] = SHADER(uprcastm_fsh),
    [SH_EASA + SH_TM] = SHADER(upeasatm_fsh),
    [SH_FXAA + SH_TM] = SHADER(upfxaatm_fsh),
#undef SHADER
};

/* The images a job's passes read, as descriptor numbers. */
enum {
    IMG_SOURCE, /* what is upscaled: the input, or FXAA's result */
    IMG_COLOR,  /* EASU's result */
    IMG_EDGES,  /* EASA's */
    IMG_INPUT,  /* what FXAA reads */
    IMG_COUNT,
    IMG_NONE = -1
};

/* A pass's constants; one job has at most one of each. */
enum { UBO_MAIN, UBO_RCAS, UBO_EASA, UBO_FXAA, UBO_COUNT };

#define CMD_BYTES 0x2800u
#define SLICES 4u

/* One job's memory, free again once its fence has passed. */
typedef struct {
    _Alignas(0x1000) uint8_t cmd[CMD_BYTES];
    _Alignas(DK_UNIFORM_BUF_ALIGNMENT) uint8_t ubo[UBO_COUNT][DK_UNIFORM_BUF_ALIGNMENT];
    _Alignas(DK_IMAGE_DESCRIPTOR_ALIGNMENT) DkImageDescriptor image[IMG_COUNT];
    _Alignas(DK_SAMPLER_DESCRIPTOR_ALIGNMENT) DkSamplerDescriptor sampler;
    /* Counter reports before and after the passes: a value, the time. */
    _Alignas(16) volatile uint64_t time[2][2];
} Slice;

#define SQUARE(n) ((n) * (n))

/* The memory block all is in; the rest is what the checks copy to their
   images and back. */
typedef struct {
    Slice slice[SLICES];
    struct {
        _Alignas(0x1000) uint32_t src[SQUARE(O2N_UP_TEST_SRC)];
        uint32_t fill[SQUARE(O2N_UP_TEST_DST)], back[SQUARE(O2N_UP_TEST_DST)];
    } test;
    struct {
        _Alignas(0x1000) uint32_t src[SQUARE(O2N_UP_EDGE_SRC)];
        uint32_t back[SQUARE(O2N_UP_EDGE_DST)];
    } edge;
    struct {
        _Alignas(0x1000) uint16_t src[SQUARE(O2N_UP_TEST_SRC) * 4];
        uint16_t fill[SQUARE(O2N_UP_TEST_DST) * 4], back[SQUARE(O2N_UP_TEST_DST) * 4];
    } hdr;
    struct {
        _Alignas(0x1000) uint16_t src[SQUARE(O2N_UP_FXAA_N) * 4]; /* RGBA8 uses half */
        uint16_t fill[SQUARE(O2N_UP_FXAA_N) * 4], back[SQUARE(O2N_UP_FXAA_N) * 4];
    } fxaa;
} Data;
/* deko3d's release build does not say why it refuses a block whose size is
   not whole pages. */
_Static_assert(sizeof(Data) % DK_MEMBLOCK_ALIGNMENT == 0, "whole pages");
_Static_assert(sizeof(O2nUpUniforms) <= DK_UNIFORM_BUF_ALIGNMENT, "uniform block");

typedef struct {
    DkImage img;
    uint32_t w, h;
} Image;

/* What FSR 1 needs besides source and target: EASU's result, and the
   source's edges. The edge image needs the source's size and a texel more
   on each side. */
enum { FSR_COLOR, FSR_EDGES, FSR_IMAGES };

static struct {
    bool tried, ready; /* set-up ran; and all of its checks passed */
    bool stuck;        /* work of a check never finished: free nothing */
    uint32_t mode;     /* what it was set up for */
    bool fxaa;
    bool flip_window, flip_frag; /* rows run from the last: viewport, gl_FragCoord */

    DkMemBlock code, data;
    DkShader shader[SH_COUNT];
    DkQueue queue;
    DkCmdBuf cmd;
    DkRasterizerState raster;
    DkColorState color;
    DkColorWriteState write;
    DkDepthStencilState depth;

    DkFence fence[SLICES];
    bool busy[SLICES];
    uint32_t next;     /* slice */
    uint32_t cmd_most; /* bytes of command memory, the most a measured job took */

    /* RGBA8, of the targets' size: a source is never larger. */
    DkMemBlock fsr_mem;
    Image fsr[FSR_IMAGES];
    /* For DLSS, RGBA16F. */
    DkMemBlock dlss_mem;
    Image dlss[FSR_IMAGES];
    bool dlss_failed;
    /* FXAA's result when an upscale follows: RGBA16F for float colour. */
    DkMemBlock fx_mem;
    Image fx;
    bool fx_float, fx_failed;
    bool hdr_tried, hdr_ok; /* the checks for float colour */

    uint64_t jobs;
    uint64_t ticks; /* GPU time of `timed` jobs since the last line about it */
    uint32_t timed, lines;
    struct { /* since o2n_up_window_log */
        uint64_t jobs, sum_w, sum_h, ticks;
        uint32_t timed;
        O2nUpRect least, most, dst;
    } win;
} g_up;

/* --- one job --------------------------------------------------------------- */

static Data *up_data(void)
{
    return dkMemBlockGetCpuAddr(g_up.data);
}

/* The GPU's address of a member of Data. */
#define UP_GPU(member) (dkMemBlockGetGpuAddr(g_up.data) + offsetof(Data, member))
#define SLICE_GPU(s, member) (UP_GPU(slice) + (s) * sizeof(Slice) + offsetof(Slice, member))

static uint32_t up_align(uint32_t v, uint32_t to)
{
    return (v + to - 1) & ~(to - 1);
}

/* The passes in log lines. */
static const char *up_label(void)
{
    return o2n_up_passes(g_up.mode, g_up.fxaa);
}

/* The next slice, once the GPU is done with it, with an empty command list
   on it. */
static uint32_t up_take(void)
{
    uint32_t s = g_up.next;
    g_up.next = (s + 1) % SLICES;
    if (g_up.busy[s]) {
        dkFenceWait(&g_up.fence[s], -1);
        g_up.busy[s] = false;
    }
    dkCmdBufClear(g_up.cmd);
    dkCmdBufAddMemory(g_up.cmd, g_up.data,
                      (uint32_t)(offsetof(Data, slice) + s * sizeof(Slice) + offsetof(Slice, cmd)),
                      CMD_BYTES);
    return s;
}

/* flush: the fence's own cache flush, for a CPU that reads the result. */
static void up_submit(uint32_t s, bool flush)
{
    dkCmdBufSignalFence(g_up.cmd, &g_up.fence[s], flush);
    g_up.busy[s] = true;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    dkQueueSubmitCommands(g_up.queue, dkCmdBufFinishList(g_up.cmd));
    dkQueueFlush(g_up.queue);
}

/* A job that outgrows its command memory stops the thread in deko3d's release
   build, so the log says how much the checks and the first job needed. deko3d
   does not tell: mark the memory before recording, then look how far the mark
   is gone. */
#define CMD_MARK 0x0BADC0DEu

static void cmd_mark(uint32_t s)
{
    volatile uint32_t *word = (volatile uint32_t *)up_data()->slice[s].cmd;
    for (uint32_t i = 0; i < CMD_BYTES / 4; i++) {
        word[i] = CMD_MARK;
    }
}

static void cmd_measure(uint32_t s)
{
    const volatile uint32_t *word = (const volatile uint32_t *)up_data()->slice[s].cmd;
    uint32_t used = CMD_BYTES;
    while (used && word[used / 4 - 1] == CMD_MARK) {
        used -= 4;
    }
    if (used > g_up.cmd_most) {
        g_up.cmd_most = used;
    }
}

typedef struct {
    const DkImageView *in, *out;
    uint32_t in_w, in_h, out_h;
    O2nUpRect crop, dst; /* of in, of out */
    bool tone_map;
    bool fxaa_only;   /* FXAA from crop onto dst, which has its size */
    const Image *fx;  /* FXAA first, into the corner of this image, or NULL */
    const Image *fsr; /* FSR 1's images (NULL: the mode is not FSR 1) */
} Job;

/* Images a job does without stand for the source: every descriptor is
   valid. */
static void job_descriptors(uint32_t s, const DkImageView *source, const DkImageView *color,
                            const DkImageView *edges, const DkImageView *input)
{
    Slice *m = &up_data()->slice[s];
    dkImageDescriptorInitialize(&m->image[IMG_SOURCE], source, false, false);
    dkImageDescriptorInitialize(&m->image[IMG_COLOR], color ? color : source, false, false);
    dkImageDescriptorInitialize(&m->image[IMG_EDGES], edges ? edges : source, false, false);
    dkImageDescriptorInitialize(&m->image[IMG_INPUT], input, false, false);
    DkSampler linear;
    dkSamplerDefaults(&linear);
    linear.minFilter = linear.magFilter = DkFilter_Linear;
    for (int axis = 0; axis < 3; axis++) {
        linear.wrapMode[axis] = DkWrapMode_ClampToEdge;
    }
    dkSamplerDescriptorInitialize(&m->sampler, &linear);
}

/* Waits for what was drawn or copied before, and binds all but what up_pass
   does. */
static void job_begin(uint32_t s)
{
    DkCmdBuf cmd = g_up.cmd;
    dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    dkCmdBufBindImageDescriptorSet(cmd, SLICE_GPU(s, image), IMG_COUNT);
    dkCmdBufBindSamplerDescriptorSet(cmd, SLICE_GPU(s, sampler), 1);
    dkCmdBufBindRasterizerState(cmd, &g_up.raster);
    dkCmdBufBindColorState(cmd, &g_up.color);
    dkCmdBufBindColorWriteState(cmd, &g_up.write);
    dkCmdBufBindDepthStencilState(cmd, &g_up.depth);
    dkCmdBufBindVtxAttribState(cmd, NULL, 0);
    dkCmdBufBindVtxBufferState(cmd, NULL, 0);
}

/* Draws shader sh over dst of a target that is target_h high. It reads image
   tex0, and tex1 unless that is IMG_NONE. */
static void up_pass(uint32_t s, uint32_t ubo, uint32_t sh, int tex0, int tex1,
                    const DkImageView *target, uint32_t target_h, O2nUpRect dst,
                    const O2nUpUniforms *u)
{
    DkCmdBuf cmd = g_up.cmd;
    memcpy(up_data()->slice[s].ubo[ubo], u, sizeof(*u));
    O2nUpRect at = o2n_up_window_rect(dst, target_h, g_up.flip_window);
    const DkViewport viewport = {(float)at.x, (float)at.y, (float)at.w, (float)at.h, 0.0f, 1.0f};
    const DkScissor scissor = {at.x, at.y, at.w, at.h};
    const DkShader *const stages[2] = {&g_up.shader[SH_VS], &g_up.shader[sh]};
    const DkResHandle tex[2] = {dkMakeTextureHandle((uint32_t)tex0, 0),
                                dkMakeTextureHandle((uint32_t)tex1, 0)};
    dkCmdBufBindRenderTarget(cmd, target, NULL);
    dkCmdBufSetViewports(cmd, 0, &viewport, 1);
    dkCmdBufSetScissors(cmd, 0, &scissor, 1);
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, stages, 2);
    dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0,
                              SLICE_GPU(s, ubo) + ubo * DK_UNIFORM_BUF_ALIGNMENT,
                              DK_UNIFORM_BUF_ALIGNMENT);
    dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, tex, tex1 == IMG_NONE ? 1 : 2);
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
}

/* FSR 1's first half: crop of the source (in an image of w x h) into the
   corner of the colour image, in dst's size. */
static void job_easu(uint32_t s, const Job *j, uint32_t w, uint32_t h, O2nUpRect crop,
                     const DkImageView *color, const DkImageView *edges)
{
    const uint32_t variant = j->tone_map ? SH_TM : 0;
    const Image *ci = &j->fsr[FSR_COLOR], *ei = &j->fsr[FSR_EDGES];
    /* The edges once per source texel, from the one before the crop to the one
       after it, each way. */
    O2nUpRect same = {0, 0, crop.w, crop.h}, ring = {0, 0, crop.w + 2, crop.h + 2};
    O2nUpUniforms u;
    o2n_up_uniforms(&u, crop, w, h, same, ei->h, g_up.flip_frag, 0.0f);
    u.map[2] -= 1.0f;
    u.map[3] -= 1.0f;
    up_pass(s, UBO_EASA, SH_EASA + variant, IMG_SOURCE, IMG_NONE, edges, ei->h, ring, &u);
    dkCmdBufBarrier(g_up.cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
    /* EASU reads them blended; the shader wants the edge image's size. */
    O2nUpRect to = {0, 0, j->dst.w, j->dst.h};
    o2n_up_uniforms(&u, crop, ei->w, ei->h, to, ci->h, g_up.flip_frag, O2N_UP_FSR1_STRENGTH);
    up_pass(s, UBO_MAIN, SH_EASU + variant, IMG_SOURCE, IMG_EDGES, color, ci->h, to, &u);
}

/* Records a job's passes. They never read the image they draw into. */
static void job_record(uint32_t s, const Job *j)
{
    const uint32_t variant = j->tone_map ? SH_TM : 0;
    const DkImageView *source = j->in;
    uint32_t w = j->in_w, h = j->in_h;
    O2nUpRect crop = j->crop;
    O2nUpUniforms u;
    DkImageView fx, color, edges;
    if (j->fsr) {
        dkImageViewDefaults(&color, &j->fsr[FSR_COLOR].img);
        dkImageViewDefaults(&edges, &j->fsr[FSR_EDGES].img);
    }
    if (j->fx) {
        dkImageViewDefaults(&fx, &j->fx->img);
        source = &fx;
    }
    job_descriptors(s, source, j->fsr ? &color : NULL, j->fsr ? &edges : NULL, j->in);

    job_begin(s);
    if (j->fxaa_only || j->fx) {
        const DkImageView *to = j->fxaa_only ? j->out : &fx;
        uint32_t to_h = j->fxaa_only ? j->out_h : j->fx->h;
        O2nUpRect at = {0, 0, crop.w, crop.h};
        if (j->fxaa_only) {
            at = j->dst;
        }
        o2n_up_uniforms(&u, crop, w, h, at, to_h, g_up.flip_frag, 0.0f);
        up_pass(s, UBO_FXAA, SH_FXAA + variant, IMG_INPUT, IMG_NONE, to, to_h, at, &u);
        if (j->fxaa_only) {
            return;
        }
        w = j->fx->w;
        h = j->fx->h;
        crop = at;
        job_begin(s);
    }
    if (g_up.mode == O2N_UP_FSR1) {
        const Image *ci = &j->fsr[FSR_COLOR];
        O2nUpRect from = {0, 0, j->dst.w, j->dst.h};
        job_easu(s, j, w, h, crop, &color, &edges);
        dkCmdBufBarrier(g_up.cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
        o2n_up_uniforms(&u, from, ci->w, ci->h, j->dst, j->out_h, g_up.flip_frag,
                        O2N_UP_FSR1_STRENGTH);
        up_pass(s, UBO_RCAS, SH_RCAS + variant, IMG_COLOR, IMG_NONE, j->out, j->out_h, j->dst, &u);
    } else {
        /* Mode "none", with FXAA: bilinear alone. */
        o2n_up_uniforms(&u, crop, w, h, j->dst, j->out_h, g_up.flip_frag,
                        g_up.mode == O2N_UP_SHARP ? O2N_UP_SHARP_STRENGTH : 0.0f);
        up_pass(s, UBO_MAIN, SH_SHARP + variant, IMG_SOURCE, IMG_NONE, j->out, j->out_h, j->dst,
                &u);
    }
}

/* --- images ---------------------------------------------------------------- */

typedef struct {
    uint32_t w, h;
    DkImageFormat format;
    uint32_t flags;
} ImageSpec;

/* Makes n images in one memory block. The block's size, 0 if deko3d has no
   layout for one of them; *mem is NULL then, and when there is no memory. */
static uint32_t images_make(const ImageSpec *spec, uint32_t n, DkMemBlock *mem, Image *image)
{
    DkImageLayout layout[7];
    uint32_t at[7], end = 0;
    *mem = NULL;
    for (uint32_t i = 0; i < n; i++) {
        DkImageLayoutMaker lm;
        dkImageLayoutMakerDefaults(&lm, g_nvn.dev);
        lm.flags = spec[i].flags;
        lm.format = spec[i].format;
        lm.dimensions[0] = spec[i].w;
        lm.dimensions[1] = spec[i].h;
        uint32_t errors = o2n_nvn_dk_errors();
        dkImageLayoutInitialize(&layout[i], &lm);
        if (o2n_nvn_dk_errors() != errors) {
            return 0;
        }
        at[i] = up_align(end, dkImageLayoutGetAlignment(&layout[i]));
        end = at[i] + (uint32_t)dkImageLayoutGetSize(&layout[i]);
    }
    uint32_t size = up_align(end, DK_MEMBLOCK_ALIGNMENT);
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, size);
    mm.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    *mem = o2n_nvn_memblock(&mm);
    for (uint32_t i = 0; *mem && i < n; i++) {
        dkImageInitialize(&image[i].img, &layout[i], *mem, at[i]);
        image[i].w = spec[i].w;
        image[i].h = spec[i].h;
    }
    return size;
}

static uint32_t fsr_make(uint32_t w, uint32_t h, DkImageFormat color, uint32_t flags,
                         DkMemBlock *mem, Image *image)
{
    const ImageSpec spec[FSR_IMAGES] = {
        [FSR_COLOR] = {w, h, color, DkImageFlags_UsageRender | flags},
        [FSR_EDGES] = {w + 2, h + 2, DkImageFormat_RGBA16_Float, DkImageFlags_UsageRender},
    };
    return images_make(spec, FSR_IMAGES, mem, image);
}

/* An image that is to be made again: the queue may still use the old one. */
static void image_free(DkMemBlock *mem)
{
    dkQueueWaitIdle(g_up.queue);
    dkMemBlockDestroy(*mem);
    *mem = NULL;
}

static bool image_holds(const Image *i, uint32_t w, uint32_t h)
{
    return w <= i->w && h <= i->h;
}

static uint32_t larger(uint32_t a, uint32_t b)
{
    return a > b ? a : b;
}

/* FSR 1's images for targets of w x h, made once: all targets have the size
   of the first. The scene upscaler copies the scene into the colour image,
   for the modes other than FSR 1. */
static bool fsr_images(uint32_t w, uint32_t h)
{
    if (g_up.fsr_mem) {
        return image_holds(&g_up.fsr[FSR_COLOR], w, h);
    }
    uint32_t size = fsr_make(w, h, DkImageFormat_RGBA8_Unorm, DkImageFlags_Usage2DEngine,
                             &g_up.fsr_mem, g_up.fsr);
    if (!size) {
        return false;
    }
    if (!g_up.fsr_mem) {
        O2N_ERR("NVN: upscale: could not get the %ux%u picture between the two steps of FSR 1; the "
                "2D engine stretches presents as before",
                w, h);
        return false;
    }
    O2N_INFO("NVN: upscale: between its two steps FSR 1 keeps a picture of %ux%u, which with the "
             "edge analysis takes %u KiB", w, h,
             size >> 10);
    return true;
}

/* The same for DLSS outputs. These may grow: the start-up self-test's small
   one comes first. */
static bool dlss_images(uint32_t w, uint32_t h)
{
    const Image *have = &g_up.dlss[FSR_COLOR];
    if (g_up.dlss_mem && image_holds(have, w, h)) {
        return true;
    }
    if (g_up.dlss_failed) {
        return false;
    }
    if (g_up.dlss_mem) {
        w = larger(w, have->w);
        h = larger(h, have->h);
        image_free(&g_up.dlss_mem);
    }
    uint32_t size = fsr_make(w, h, DkImageFormat_RGBA16_Float, 0, &g_up.dlss_mem, g_up.dlss);
    g_up.dlss_failed = !g_up.dlss_mem;
    if (!size) {
        O2N_ERR("NVN: upscale: DLSS stand-in: deko3d has no layout for the %ux%u picture between "
                "the steps of FSR 1; it copies with a filter as before",
                w, h);
    } else if (g_up.dlss_failed) {
        O2N_ERR("NVN: upscale: DLSS stand-in: could not get the %ux%u picture between the steps of "
                "FSR 1; it copies with a filter as before",
                w, h);
    } else {
        O2N_INFO("NVN: upscale: DLSS stand-in: between its two steps FSR 1 keeps a picture of "
                 "%ux%u in RGBA16F, which with the edge analysis takes %u KiB",
                 w, h, size >> 10);
    }
    return !g_up.dlss_failed;
}

/* FXAA's result for inputs of w x h, float or bytes. Made again for a larger
   input or for the other kind. */
static bool fx_image(uint32_t w, uint32_t h, bool is_float)
{
    if (g_up.fx_mem && g_up.fx_float == is_float && image_holds(&g_up.fx, w, h)) {
        return true;
    }
    if (g_up.fx_failed) {
        return false;
    }
    if (g_up.fx_mem) {
        if (g_up.fx_float == is_float) {
            w = larger(w, g_up.fx.w);
            h = larger(h, g_up.fx.h);
        }
        image_free(&g_up.fx_mem);
    }
    const ImageSpec spec = {w, h, is_float ? DkImageFormat_RGBA16_Float : DkImageFormat_RGBA8_Unorm,
                            DkImageFlags_UsageRender};
    uint32_t size = images_make(&spec, 1, &g_up.fx_mem, &g_up.fx);
    g_up.fx_float = is_float;
    g_up.fx_failed = !g_up.fx_mem;
    if (!size) {
        O2N_ERR("NVN: upscale: DLSS stand-in: deko3d has no layout for a %ux%u target for FXAA; it "
                "copies with a filter as before",
                w, h);
    } else if (g_up.fx_failed) {
        O2N_ERR("NVN: upscale: DLSS stand-in: could not get a %ux%u target for FXAA; it copies "
                "with a filter as before",
                w, h);
    } else {
        O2N_INFO("NVN: upscale: the FXAA target is %ux%u (%s, %u KiB)", w, h,
                 is_float ? "RGBA16F" : "RGBA8", size >> 10);
    }
    return !g_up.fx_failed;
}

/* --- checks at set-up ------------------------------------------------------ */

#define CHECK_WAIT_NS 500000000ll

static void copy_to_image(DkGpuAddr from, const DkImageView *to, uint32_t side)
{
    const DkCopyBuf buf = {from, 0, 0};
    const DkImageRect all = {0, 0, 0, side, side, 1};
    dkCmdBufCopyBufferToImage(g_up.cmd, &buf, to, &all, 0);
}

/* Copies the image back, runs the job and waits for it. False if the GPU does
   not finish: nothing it may still use can be freed then (g_up.stuck). */
static bool check_run(uint32_t s, const DkImageView *image, uint32_t side, DkGpuAddr back)
{
    const DkCopyBuf buf = {back, 0, 0};
    const DkImageRect all = {0, 0, 0, side, side, 1};
    dkCmdBufBarrier(g_up.cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    dkCmdBufCopyImageToBuffer(g_up.cmd, image, &all, &buf, 0);
    dkCmdBufBarrier(g_up.cmd, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    up_submit(s, true);
    cmd_measure(s);
    if (dkFenceWait(&g_up.fence[s], CHECK_WAIT_NS) != DkResult_Success) {
        g_up.stuck = true;
        return false;
    }
    g_up.busy[s] = false;
    return true;
}

static uint32_t check_take(void)
{
    uint32_t s = up_take();
    cmd_mark(s);
    return s;
}

/* The set-up mode's passes on the test pattern, a crop in the source onto a
   corner of the target. */
static Job pattern_job(const DkImageView *in, const DkImageView *out, const Image *fsr)
{
    return (Job){
        .in = in,
        .out = out,
        .in_w = O2N_UP_TEST_SRC,
        .in_h = O2N_UP_TEST_SRC,
        .out_h = O2N_UP_TEST_DST,
        .crop = {O2N_UP_TEST_CROP_X, O2N_UP_TEST_CROP_Y, O2N_UP_TEST_CROP, O2N_UP_TEST_CROP},
        .dst = {0, 0, O2N_UP_TEST_RECT, O2N_UP_TEST_RECT},
        .fsr = fsr,
    };
}

/* All checks return the number of wrong texels, UINT32_MAX when they could
   not run. */
static uint32_t check_pattern(const Image *src, const Image *dst, const Image *fsr, uint32_t *first)
{
    Data *d = up_data();
    for (uint32_t i = 0; i < SQUARE(O2N_UP_TEST_DST); i++) {
        d->test.fill[i] = O2N_UP_TEST_MARKER; /* the target around dst has to stay */
        d->test.back[i] = 0;
    }
    DkImageView in, out;
    dkImageViewDefaults(&in, &src->img);
    dkImageViewDefaults(&out, &dst->img);
    uint32_t s = check_take();
    copy_to_image(UP_GPU(test.src), &in, O2N_UP_TEST_SRC);
    copy_to_image(UP_GPU(test.fill), &out, O2N_UP_TEST_DST);
    const Job job = pattern_job(&in, &out, fsr);
    job_record(s, &job);
    if (!check_run(s, &out, O2N_UP_TEST_DST, UP_GPU(test.back))) {
        return UINT32_MAX;
    }
    return o2n_up_test_check(d->test.back, first);
}

/* EASU alone, on slanted edges: how many colour values are off, and the
   worst by how much. */
static uint32_t check_edges(const Image *src, const Image *fsr, uint32_t *worst)
{
    Data *d = up_data();
    memset(d->edge.back, 0, sizeof(d->edge.back));
    DkImageView in, color, edges;
    dkImageViewDefaults(&in, &src->img);
    dkImageViewDefaults(&color, &fsr[FSR_COLOR].img);
    dkImageViewDefaults(&edges, &fsr[FSR_EDGES].img);
    uint32_t s = check_take();
    copy_to_image(UP_GPU(edge.src), &in, O2N_UP_EDGE_SRC);
    job_descriptors(s, &in, &color, &edges, &in);
    job_begin(s);
    const O2nUpRect crop = {O2N_UP_EDGE_CROP_XY, O2N_UP_EDGE_CROP_XY, O2N_UP_EDGE_CROP,
                            O2N_UP_EDGE_CROP};
    const Job job = {.dst = {0, 0, O2N_UP_EDGE_DST, O2N_UP_EDGE_DST}, .fsr = fsr};
    job_easu(s, &job, O2N_UP_EDGE_SRC, O2N_UP_EDGE_SRC, crop, &color, &edges);
    if (!check_run(s, &color, O2N_UP_EDGE_DST, UP_GPU(edge.back))) {
        return UINT32_MAX;
    }
    return o2n_up_edge_check(d->edge.back, worst);
}

/* FXAA alone, on RGBA8, or on RGBA16F through the tone map. *blended: texels
   it changed; a pass that does nothing changes none, so
   O2N_UP_FXAA_BLEND of them are needed besides 0 wrong ones. */
static uint32_t check_fxaa(bool is_float, uint32_t *blended, uint32_t *first)
{
    const uint32_t N = O2N_UP_FXAA_N;
    const DkImageFormat format = is_float ? DkImageFormat_RGBA16_Float : DkImageFormat_RGBA8_Unorm;
    const ImageSpec spec[2] = {{N, N, format, 0}, {N, N, format, DkImageFlags_UsageRender}};
    DkMemBlock mem;
    Image image[2];
    *blended = *first = 0;
    images_make(spec, 2, &mem, image);
    if (!mem) {
        return UINT32_MAX;
    }
    Data *d = up_data();
    if (is_float) {
        o2n_up_fxaa_hdr_source(d->fxaa.src);
        for (uint32_t i = 0; i < SQUARE(N) * 4; i++) {
            d->fxaa.fill[i] = O2N_UP_HDR_MARKER;
        }
    } else {
        o2n_up_fxaa_source((uint32_t *)d->fxaa.src);
        for (uint32_t i = 0; i < SQUARE(N); i++) {
            ((uint32_t *)d->fxaa.fill)[i] = O2N_UP_TEST_MARKER;
        }
    }
    memset(d->fxaa.back, 0, sizeof(d->fxaa.back));
    DkImageView in, out;
    dkImageViewDefaults(&in, &image[0].img);
    dkImageViewDefaults(&out, &image[1].img);
    uint32_t s = check_take();
    copy_to_image(UP_GPU(fxaa.src), &in, N);
    copy_to_image(UP_GPU(fxaa.fill), &out, N);
    const Job job = {.in = &in,
                     .out = &out,
                     .in_w = N,
                     .in_h = N,
                     .out_h = N,
                     .crop = {0, 0, N, N},
                     .dst = {0, 0, N, N},
                     .tone_map = is_float,
                     .fxaa_only = true};
    job_record(s, &job);
    if (!check_run(s, &out, N, UP_GPU(fxaa.back))) {
        return UINT32_MAX;
    }
    uint32_t wrong = is_float ? o2n_up_fxaa_hdr_check(d->fxaa.back, blended, first)
                              : o2n_up_fxaa_check((const uint32_t *)d->fxaa.back, blended, first);
    dkMemBlockDestroy(mem);
    return wrong;
}

/* The test pattern in linear light, on RGBA16F through the tone map. */
static uint32_t check_float(uint32_t *first)
{
    enum { SRC, DST, FSR, N = FSR + FSR_IMAGES };
    const DkImageFormat format = DkImageFormat_RGBA16_Float;
    ImageSpec spec[N] = {[SRC] = {O2N_UP_TEST_SRC, O2N_UP_TEST_SRC, format, 0}};
    for (int i = DST; i < N; i++) {
        spec[i] = (ImageSpec){O2N_UP_TEST_DST, O2N_UP_TEST_DST, format, DkImageFlags_UsageRender};
    }
    DkMemBlock mem;
    Image image[N];
    images_make(spec, N, &mem, image);
    if (!mem) {
        return UINT32_MAX;
    }
    Data *d = up_data();
    o2n_up_hdr_source(d->hdr.src);
    for (uint32_t i = 0; i < SQUARE(O2N_UP_TEST_DST) * 4; i++) {
        d->hdr.fill[i] = O2N_UP_HDR_MARKER;
        d->hdr.back[i] = 0;
    }
    DkImageView in, out;
    dkImageViewDefaults(&in, &image[SRC].img);
    dkImageViewDefaults(&out, &image[DST].img);
    uint32_t s = check_take();
    copy_to_image(UP_GPU(hdr.src), &in, O2N_UP_TEST_SRC);
    copy_to_image(UP_GPU(hdr.fill), &out, O2N_UP_TEST_DST);
    Job job = pattern_job(&in, &out, &image[FSR]);
    job.tone_map = true;
    job_record(s, &job);
    if (!check_run(s, &out, O2N_UP_TEST_DST, UP_GPU(hdr.back))) {
        return UINT32_MAX;
    }
    uint32_t wrong = o2n_up_hdr_check(d->hdr.back, first);
    dkMemBlockDestroy(mem);
    return wrong;
}

/* Finds the way rows run with which every check passes, and leaves it set. */
static bool up_check(void)
{
    enum { SRC, DST, FSR, ESRC = FSR + FSR_IMAGES, EFSR, N = EFSR + FSR_IMAGES };
    const uint32_t from = O2N_UP_TEST_SRC, to = O2N_UP_TEST_DST, eto = O2N_UP_EDGE_DST;
    const DkImageFormat rgba8 = DkImageFormat_RGBA8_Unorm, rgba16f = DkImageFormat_RGBA16_Float;
    const uint32_t render = DkImageFlags_UsageRender;
    const ImageSpec spec[N] = {
        [SRC] = {from, from, rgba8, 0},
        [DST] = {to, to, rgba8, render},
        [FSR + FSR_COLOR] = {to, to, rgba8, render},
        [FSR + FSR_EDGES] = {to, to, rgba16f, render},
        [ESRC] = {O2N_UP_EDGE_SRC, O2N_UP_EDGE_SRC, rgba8, 0},
        [EFSR + FSR_COLOR] = {eto, eto, rgba8, render},
        [EFSR + FSR_EDGES] = {eto + 2, eto + 2, rgba16f, render},
    };
    _Static_assert(O2N_UP_TEST_CROP + 2 <= O2N_UP_TEST_DST, "room for the crop's edges");
    DkMemBlock mem;
    Image image[N];
    uint32_t size = images_make(spec, N, &mem, image);
    if (!size || !mem) {
        O2N_ERR("NVN: upscale: no self-check, as its images %s (0x%x bytes): the 2D engine goes "
                "on stretching the present",
                size ? "get no memory" : "cannot be laid out", size);
        return false;
    }
    Data *d = up_data();
    o2n_up_test_source(d->test.src);
    o2n_up_edge_source(d->edge.src);

    /* The two usual cases first. FSR 1 takes the edge check as well: with a
       wrong gl_FragCoord in both EASU and RCAS the pattern can come out right,
       as the two cancel out; EASU's result alone shows it. */
    static const struct {
        bool window, frag;
    } k_ways[4] = {{false, false}, {true, true}, {true, false}, {false, true}};
    const bool fsr1 = g_up.mode == O2N_UP_FSR1;
    uint32_t wrong[4] = {0}, first[4] = {0}, off[4] = {0}, worst = 0;
    uint32_t fx_wrong = 0, fx_blended = 0, fx_first = 0; /* of its last run */
    bool scaled = false, fx_ran = false, passed = false;
    uint32_t way = 0;
    for (;; way++) {
        g_up.flip_window = k_ways[way].window;
        g_up.flip_frag = k_ways[way].frag;
        wrong[way] = check_pattern(&image[SRC], &image[DST], &image[FSR], &first[way]);
        if (fsr1 && wrong[way] == 0) {
            uint32_t by = 0;
            off[way] = check_edges(&image[ESRC], &image[EFSR], &by);
            worst = larger(worst, by);
        }
        passed = wrong[way] == 0 && off[way] <= O2N_UP_EDGE_ALLOW;
        scaled |= passed;
        if (passed && g_up.fxaa) {
            fx_ran = true;
            fx_wrong = check_fxaa(false, &fx_blended, &fx_first);
            passed = fx_wrong == 0 && fx_blended >= O2N_UP_FXAA_BLEND;
        }
        if (passed || g_up.stuck || way == 3) {
            break;
        }
    }
    if (g_up.stuck) {
        O2N_ERR("NVN: upscale: no answer from the GPU to the self-check after %u ms; pictures are "
                "stretched by the 2D engine as before",
                (unsigned)(CHECK_WAIT_NS / 1000000));
        return false; /* mem stays too */
    }
    const char *window_rows = g_up.flip_window ? "from the last" : "from the first";
    const char *frag_rows = g_up.flip_frag ? "from the last" : "from the first";
    if (passed) {
        O2N_INFO("NVN: upscale: %s self-check passed: window rows %s, fragment rows %s, at most "
                 "%u of %u bytes of command memory used",
                 up_label(), window_rows, frag_rows, g_up.cmd_most, CMD_BYTES);
        if (fsr1) {
            O2N_INFO("NVN: upscale: its edge check: %u colour values are off by more than %u "
                     "levels (up to %u may be)",
                     off[way], O2N_UP_EDGE_TOL, O2N_UP_EDGE_ALLOW);
        }
    } else if (!scaled) {
        O2N_ERR("NVN: upscale: %s self-check failed whichever way the rows run: wrong texels %u, "
                "%u, %u, %u; colour values off at the edges %u, %u, %u, %u, by up to %u levels; "
                "the last way's first wrong texel is %u,%u = %08x. The 2D engine goes on "
                "stretching the present",
                up_label(), wrong[0], wrong[1], wrong[2], wrong[3], off[0], off[1], off[2], off[3],
                worst, first[3] % to, first[3] / to, d->test.back[first[3]]);
    }
    if (fx_ran && passed) {
        O2N_INFO("NVN: upscale: FXAA works (it blended %u texels, and %u are enough)",
                 fx_blended, O2N_UP_FXAA_BLEND);
    } else if (fx_ran && fx_wrong == UINT32_MAX) {
        O2N_ERR("NVN: upscale: whether FXAA works is not known, for lack of memory or as the GPU "
                "did not answer; the DLSS stand-in goes on with a filtered copy");
    } else if (fx_ran) {
        O2N_ERR("NVN: upscale: FXAA does not work: %u texels are wrong, beginning at %u,%u, and %u "
                "are blended where it should be %u or more; the DLSS stand-in goes on with a "
                "filtered copy",
                fx_wrong, fx_first % O2N_UP_FXAA_N, fx_first / O2N_UP_FXAA_N, fx_blended,
                O2N_UP_FXAA_BLEND);
    }
    dkMemBlockDestroy(mem);
    return passed;
}

/* --- set-up ---------------------------------------------------------------- */

/* The head of a DKSH module, uam's output: control data, then code. */
typedef struct {
    uint32_t magic, header_size, control_size, code_size;
} DkshHead;

static DkshHead shader_head(uint32_t i)
{
    DkshHead head;
    memcpy(&head, k_shaders[i].file, sizeof(head));
    return head;
}
/* A block of size bytes, or a little more; more: flags on top of deko3d's own
   (uncached for the CPU, cached for the GPU). */
static DkMemBlock block_make(uint32_t size, uint32_t more)
{
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g_nvn.dev, size);
    mm.flags |= more;
    return o2n_nvn_memblock(&mm);
}

static bool shaders_load(void)
{
    uint32_t at[SH_COUNT], total = 0;
    for (uint32_t i = 0; i < SH_COUNT; i++) {
        DkshHead head = shader_head(i);
        if (head.magic != 0x48534B44u || !head.code_size ||
            (uint64_t)head.control_size + head.code_size > *k_shaders[i].size) {
            O2N_ERR("NVN: upscale: shader %u of the build is broken: it does not begin as a DKSH "
                    "file", i);
            return false;
        }
        at[i] = total;
        total = up_align(total + head.code_size, DK_SHADER_CODE_ALIGNMENT);
    }
    g_up.code = block_make(up_align(total + DK_SHADER_CODE_UNUSABLE_SIZE, DK_MEMBLOCK_ALIGNMENT),
                           DkMemBlockFlags_Code);
    g_up.data = g_up.code ? block_make(sizeof(Data), 0) : g_up.data;
    if (!g_up.data) {
        O2N_ERR("NVN: upscale: could not make its memory (code 0x%x, data 0x%x)", total,
                (unsigned)sizeof(Data));
        DkMemBlock half = g_up.code;
        g_up.code = NULL;
        if (half) {
            dkMemBlockDestroy(half);
        }
        return false;
    }
    uint8_t *const code = (uint8_t *)dkMemBlockGetCpuAddr(g_up.code);
    uint32_t errors = o2n_nvn_dk_errors();
    for (uint32_t i = 0; i < SH_COUNT; i++) {
        DkshHead head = shader_head(i);
        memcpy(code + at[i], k_shaders[i].file + head.control_size, head.code_size);
        DkShaderMaker sm;
        dkShaderMakerDefaults(&sm, g_up.code, at[i]);
        sm.control = k_shaders[i].file;
        dkShaderInitialize(&g_up.shader[i], &sm);
        if (o2n_nvn_dk_errors() != errors || !dkShaderIsValid(&g_up.shader[i])) {
            O2N_ERR("NVN: upscale: shader %u of the build was not accepted by deko3d", i);
            return false;
        }
    }
    return true;
}

/* Once, at the first use, for the mode and FXAA asked for then. What was made
   stays for o2n_up_fini when it fails. */
static bool up_setup(uint32_t mode, bool fxaa)
{
    g_up.tried = true;
    g_up.mode = mode;
    g_up.fxaa = fxaa;
    if (!shaders_load()) {
        return false;
    }
    memset(up_data(), 0, sizeof(Data));
    uint32_t errors = o2n_nvn_dk_errors();
    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, g_nvn.dev);
    qm.flags = DkQueueFlags_Graphics | DkQueueFlags_MediumPrio | DkQueueFlags_DisableZcull;
    g_up.queue = dkQueueCreate(&qm);
    if (g_up.queue) {
        DkCmdBufMaker cm;
        dkCmdBufMakerDefaults(&cm, g_nvn.dev);
        g_up.cmd = dkCmdBufCreate(&cm);
    }
    if (!g_up.cmd || o2n_nvn_dk_errors() != errors) {
        O2N_ERR("NVN: upscale: deko3d did not make the queue or its command buffer");
        return false;
    }
    dkRasterizerStateDefaults(&g_up.raster);
    g_up.raster.cullMode = DkFace_None;
    dkColorStateDefaults(&g_up.color);
    dkColorWriteStateDefaults(&g_up.write);
    dkDepthStencilStateDefaults(&g_up.depth);
    g_up.depth.depthTestEnable = false;
    g_up.depth.depthWriteEnable = false;
    g_up.ready = up_check();
    return g_up.ready;
}

/* The parts of the three "can this run" questions they have in common.
   False: no, and never. what: what the caller does instead. */
static bool up_possible(const char *what)
{
    if (g_up.tried && !g_up.ready) {
        return false;
    }
#ifdef O2N_UAM_PATCHED
    (void)what;
    return true;
#else
    /* The stock uam makes wrong code of shaders with many texture reads
       (app/Makefile). */
    if (!g_up.tried) {
        g_up.tried = true;
        O2N_ERR("NVN: upscale: this build has no upscalers, as Ounce2NX's uam was missing (make "
                "shader-tools); %s",
                what);
    }
    return false;
#endif
}

void o2n_up_failed(void)
{
    g_up.tried = true;
    g_up.ready = false;
}

void o2n_up_fini(void)
{
    if (!g_up.stuck) {
        if (g_up.queue) {
            dkQueueWaitIdle(g_up.queue);
            dkQueueDestroy(g_up.queue);
        }
        if (g_up.cmd) {
            dkCmdBufDestroy(g_up.cmd);
        }
        const DkMemBlock mem[] = {g_up.fsr_mem, g_up.dlss_mem, g_up.fx_mem, g_up.data, g_up.code};
        for (size_t i = 0; i < sizeof(mem) / sizeof(mem[0]); i++) {
            if (mem[i]) {
                dkMemBlockDestroy(mem[i]);
            }
        }
    }
    memset(&g_up, 0, sizeof(g_up));
}

/* --- GPU time and log lines ------------------------------------------------ */

static uint64_t gpu_us(uint64_t ticks, uint32_t jobs)
{
    return ticks * 625u / 384u / 1000u / jobs; /* 614.4 MHz */
}

/* Adds the GPU time of the job slice s had before, which is done. crop and
   dst are only for the line. */
static void up_timing(uint32_t s, O2nUpRect crop, O2nUpRect dst)
{
    const Slice *m = &up_data()->slice[s];
    uint64_t begin = m->time[0][1], end = m->time[1][1];
    if (begin && end > begin) {
        g_up.ticks += end - begin;
        g_up.timed++;
        g_up.win.ticks += end - begin;
        g_up.win.timed++;
    }
    uint64_t n = g_up.jobs;
    bool due = n == 64 || n == 1024 || n == 8192 || n % 0x10000 == 0;
    if (!due || !n || !g_up.timed || g_up.lines >= 32) {
        return;
    }
    const uint64_t us = gpu_us(g_up.ticks, g_up.timed);
    O2N_INFO("NVN: upscale: %s, %ux%u to %ux%u, takes %lu.%02lu ms of the GPU for each present "
             "(mean of %u)",
             up_label(), crop.w, crop.h, dst.w, dst.h, (unsigned long)(us / 1000),
             (unsigned long)(us % 1000 / 10), g_up.timed);
    g_up.lines++;
    g_up.timed = 0; /* the next line's average is its own */
    g_up.ticks = 0;
}

void o2n_up_window_log(uint64_t frames)
{
    uint64_t n = g_up.win.jobs;
    if (!n || !frames) {
        return;
    }
    uint64_t us = g_up.win.timed ? gpu_us(g_up.win.ticks, g_up.win.timed) : 0;
    O2N_INFO("frame pacing: upscale: %s ran %lu times (%lu.%lu a frame), its input %ux%u to "
             "%ux%u (%lux%lu on average), its output %ux%u; %lu.%02lu ms of GPU time each (%u "
             "measured)",
             up_label(), (unsigned long)n, (unsigned long)(n / frames),
             (unsigned long)(n * 10 / frames % 10), g_up.win.least.w, g_up.win.least.h,
             g_up.win.most.w, g_up.win.most.h, (unsigned long)(g_up.win.sum_w / n),
             (unsigned long)(g_up.win.sum_h / n), g_up.win.dst.w, g_up.win.dst.h,
             (unsigned long)(us / 1000), (unsigned long)(us % 1000 / 10), g_up.win.timed);
    memset(&g_up.win, 0, sizeof(g_up.win));
}

/* --- the callers' side ----------------------------------------------------- */

/* Starts a job's list: it waits for `before`, then takes the time. */
static uint32_t up_open(const DkFence *before, O2nUpRect crop, O2nUpRect dst)
{
    uint32_t s = up_take();
    if (g_up.jobs) {
        up_timing(s, crop, dst);
    } else {
        cmd_mark(s);
    }
    g_up.jobs++;
    Slice *m = &up_data()->slice[s];
    m->time[0][0] = m->time[0][1] = m->time[1][0] = m->time[1][1] = 0;
    dkCmdBufWaitFence(g_up.cmd, (DkFence *)before);
    dkCmdBufReportCounter(g_up.cmd, DkCounter_Timestamp, SLICE_GPU(s, time));
    return s;
}

/* Ends and submits it; `done` is signalled behind it. */
static void up_close(uint32_t s, DkFence *done, O2nUpRect crop, O2nUpRect dst)
{
    dkCmdBufReportCounter(g_up.cmd, DkCounter_Timestamp, SLICE_GPU(s, time) + 16);
    dkCmdBufSignalFence(g_up.cmd, done, true);
    up_submit(s, false);
    if (g_up.jobs == 1) {
        cmd_measure(s);
    }
    uint64_t area = (uint64_t)crop.w * crop.h;
    if (!g_up.win.jobs || area < (uint64_t)g_up.win.least.w * g_up.win.least.h) {
        g_up.win.least = crop;
    }
    if (!g_up.win.jobs || area > (uint64_t)g_up.win.most.w * g_up.win.most.h) {
        g_up.win.most = crop;
    }
    g_up.win.jobs++;
    g_up.win.sum_w += crop.w;
    g_up.win.sum_h += crop.h;
    g_up.win.dst = dst;
}

/* The kinds of colour the passes work on. */
typedef enum {
    COLOUR_OTHER, /* not one of theirs */
    COLOUR_BYTES,
    COLOUR_FLOAT  /* linear light, by way of the tone map */
} Colour;

static Colour colour_of(uint32_t nvn_format)
{
    switch (nvn_format) {
    case 0x25: /* RGBA8 */
    case 0x38: /* RGBA8_SRGB */
        return COLOUR_BYTES;
    case 0x29: /* RGBA16F */
    case 0x3F: /* RG11B10F */
        return COLOUR_FLOAT;
    default:
        return COLOUR_OTHER;
    }
}

/* Whether to say something that one line is enough for. */
static bool first_time(bool *told)
{
    const bool first = !*told;
    *told = true;
    return first;
}

/* For the scene and DLSS, which share one set-up: the first to come makes it,
   and it stays for the mode and FXAA of that time. */
static bool up_ready_for(uint32_t mode, bool fxaa)
{
    if (!g_up.tried) {
        up_setup(mode, fxaa);
    }
    if (!g_up.ready || g_up.stuck) {
        return false;
    }
    static bool told;
    const bool same = g_up.mode == mode && g_up.fxaa == fxaa;
    if (!same && first_time(&told)) {
        O2N_ERR("NVN: upscale: the setting is %s, but at boot it was made ready for %s; pictures "
                "are stretched or copied as the game does it",
                o2n_up_passes(mode, fxaa), up_label());
    }
    return same;
}

bool o2n_up_wants(uint32_t mode, O2nUpRect src, O2nUpRect dst, uint32_t nvn_format)
{
    if (mode == O2N_UP_NONE || mode >= O2N_UP_COUNT ||
        !up_possible("the present keeps the 2D engine's stretch")) {
        return false;
    }
    if (src.w >= dst.w && src.h >= dst.h) {
        return false;
    }
    /* RGBA8, RGBX8 and BGRA8, linear and sRGB. */
    static bool told;
    const bool readable = colour_of(nvn_format) == COLOUR_BYTES || nvn_format == 0x6D || nvn_format == 0x37 ||
                          nvn_format == 0x9A || nvn_format == 0x9C;
    if (!readable && first_time(&told)) {
        O2N_INFO("NVN: upscale: the passes do not read window textures of format 0x%x; for "
                 "those the 2D engine goes on stretching the present",
                 nvn_format);
    }
    return readable;
}

bool o2n_up_present(uint32_t mode, const DkFence *before, const DkImage *src,
                    uint32_t src_nvn_format,             /* the window texture */
                    uint32_t tex_w, uint32_t tex_h, O2nUpRect crop, /* and its part to show */
                    const DkImage *target, uint32_t target_w, uint32_t target_h,
                    O2nUpRect dst,                       /* where on the swapchain image */
                    DkFence *done)
{
    const bool fsr1 = mode == O2N_UP_FSR1;
    if (!g_up.tried) {
        up_setup(mode, false);
    }
    if (!g_up.ready || mode != g_up.mode || (fsr1 && !fsr_images(target_w, target_h)) ||
        !crop.w || !crop.h || dst.x + dst.w > target_w || dst.y + dst.h > target_h) {
        return false;
    }
    DkImageView in, out;
    dkImageViewDefaults(&in, src);
    in.format = nvn_window_raw_format(src_nvn_format);
    dkImageViewDefaults(&out, target);
    const Job job = {.in = &in,
                     .out = &out,
                     .in_w = tex_w,
                     .in_h = tex_h,
                     .out_h = target_h,
                     .crop = crop,
                     .dst = dst,
                     .fsr = fsr1 ? g_up.fsr : NULL};
    uint32_t s = up_open(before, crop, dst);
    job_record(s, &job);
    up_close(s, done, crop, dst);
    if (g_up.jobs == 1) {
        O2N_INFO("NVN: upscale: %s makes %ux%u, a part of a %ux%u texture, into %ux%u, on a queue "
                 "for that alone (its commands take up to %u of %u bytes)",
                 o2n_up_label(mode), crop.w, crop.h, tex_w, tex_h, dst.w, dst.h, g_up.cmd_most,
                 CMD_BYTES);
    }
    return true;
}

bool o2n_up_scene_ready(uint32_t mode, bool fxaa, uint32_t nvn_format, uint32_t w, uint32_t h)
{
    if ((mode == O2N_UP_NONE && !fxaa) || mode >= O2N_UP_COUNT ||
        !up_possible("its scene is stretched as the game does it")) {
        return false;
    }
    /* Both sides are RGBA8: the image between the passes loses nothing. */
    static bool told;
    if (colour_of(nvn_format) != COLOUR_BYTES) {
        if (first_time(&told)) {
            O2N_INFO("NVN: upscale: the scene upscaler does not take the format 0x%x that the "
                     "game stretches its scene into, and leaves that to the game",
                     nvn_format);
        }
        return false;
    }
    if (!up_ready_for(mode, fxaa) || !fsr_images(w, h)) {
        return false;
    }
    /* FXAA's result goes to FSR 1's colour image, but not when FSR 1 needs
       that itself. */
    return !fxaa || mode != O2N_UP_FSR1 || fx_image(w, h, false);
}

/* The scene is in the viewport vr of img, which it is to fill. */
bool o2n_up_scene(uint32_t mode, bool fxaa, const DkFence *before, const DkImage *img,
                  uint32_t w, uint32_t h, O2nUpRect vr, DkFence *done)
{
    const bool fsr1 = mode == O2N_UP_FSR1;
    const Image *between = &g_up.fsr[FSR_COLOR];
    if (!g_up.ready || g_up.stuck || mode != g_up.mode || fxaa != g_up.fxaa || !g_up.fsr_mem ||
        !image_holds(between, w, h) || !vr.w || !vr.h || vr.x + vr.w > w || vr.y + vr.h > h) {
        return false;
    }
    if (fxaa && fsr1 && (!g_up.fx_mem || g_up.fx_float || !image_holds(&g_up.fx, w, h))) {
        return false;
    }
    const O2nUpRect crop = o2n_up_window_rect(vr, h, g_up.flip_window), dst = {0, 0, w, h};
    DkImageView view, copy;
    dkImageViewDefaults(&view, img);
    view.format = DkImageFormat_RGBA8_Unorm;
    Job job = {.in = &view,
               .out = &view,
               .in_w = w,
               .in_h = h,
               .out_h = h,
               .crop = crop,
               .dst = dst,
               .fsr = fsr1 ? g_up.fsr : NULL};
    uint32_t s = up_open(before, crop, dst);
    if (fxaa) {
        job.fx = fsr1 ? &g_up.fx : between;
    } else if (!fsr1) {
        /* A single pass would read the image it draws into. */
        const DkImageRect from = {crop.x, crop.y, 0, crop.w, crop.h, 1};
        const DkImageRect to = {0, 0, 0, crop.w, crop.h, 1};
        dkImageViewDefaults(&copy, &between->img);
        dkCmdBufCopyImage(g_up.cmd, &view, &from, &copy, &to, 0);
        job.in = &copy;
        job.in_w = between->w;
        job.in_h = between->h;
        job.crop.x = job.crop.y = 0;
    }
    job_record(s, &job);
    up_close(s, done, crop, dst);
    if (g_up.jobs == 1) {
        O2N_INFO("NVN: upscale: %s takes the scene, %ux%u at %u,%u, to the %ux%u the game wants, "
                 "on a queue for that alone (its commands take up to %u of %u bytes)",
                 up_label(), crop.w, crop.h, crop.x, crop.y, w, h, g_up.cmd_most, CMD_BYTES);
    }
    return true;
}

/* The checks for float colour, at its first use. */
static bool float_checks(uint32_t mode, bool fxaa)
{
    uint32_t first = 0, wrong = check_float(&first);
    if (wrong) {
        O2N_ERR("NVN: upscale: %s is not used for float colour, as its check there failed (%s, "
                "texel %u,%u is the first); the DLSS stand-in goes on with a filtered copy",
                o2n_up_label(mode),
                wrong == UINT32_MAX ? "the GPU work did not run" : "wrong texels",
                first % O2N_UP_TEST_DST, first / O2N_UP_TEST_DST);
        return false;
    }
    O2N_INFO("NVN: upscale: %s works on float pictures (linear light, by way of the tone map)",
             o2n_up_label(mode));
    if (!fxaa) {
        return true;
    }
    uint32_t blended;
    wrong = check_fxaa(true, &blended, &first);
    if (wrong == 0 && blended >= O2N_UP_FXAA_BLEND) {
        O2N_INFO("NVN: upscale: FXAA works with float colour too (blended texels: %u, and %u are "
                 "enough)",
                 blended, O2N_UP_FXAA_BLEND);
        return true;
    }
    if (wrong != UINT32_MAX) {
        O2N_ERR("NVN: upscale: FXAA float check failed: %u wrong texels, the first at %u,%u, and "
                "%u blended of at least %u; float colour keeps the DLSS stand-in's filtered copy",
                wrong, first % O2N_UP_FXAA_N, first / O2N_UP_FXAA_N, blended, O2N_UP_FXAA_BLEND);
        return false;
    }
    O2N_ERR("NVN: upscale: FXAA float check could not run: no memory, or the GPU was not done in "
            "time; float colour keeps the DLSS stand-in's filtered copy");
    return false;
}

/* The checks run once. One that never ends leaves the GPU's queue stuck. */
static bool float_works(uint32_t mode, bool fxaa)
{
    if (!g_up.hdr_tried) {
        g_up.hdr_tried = true;
        g_up.hdr_ok = float_checks(mode, fxaa);
    }
    return g_up.hdr_ok && !g_up.stuck;
}

/* w x h: the output; fx_w x fx_h: the input FXAA is to run on before an
   upscale (0: no upscale follows). */
bool o2n_up_dlss_ready(uint32_t mode, bool fxaa, uint32_t in_format, uint32_t out_format,
                       uint32_t w, uint32_t h, uint32_t fx_w, uint32_t fx_h)
{
    const bool asked = mode < O2N_UP_COUNT && (mode != O2N_UP_NONE || fxaa);
    if (!asked || !up_possible("the DLSS stand-in copies with a filter as before")) {
        return false;
    }
    const Colour colour = colour_of(in_format);
    if (colour == COLOUR_OTHER || colour_of(out_format) != colour) {
        static bool told;
        if (first_time(&told)) {
            O2N_INFO("NVN: upscale: the passes do not take a DLSS evaluation from format 0x%x to "
                     "0x%x (only RGBA8 to RGBA8, and RGBA16F or RG11B10F to either); the filtered "
                     "copy stays for it",
                     in_format, out_format);
        }
        return false;
    }
    const bool is_float = colour == COLOUR_FLOAT;
    if (!up_ready_for(mode, fxaa) || (is_float && !float_works(mode, fxaa))) {
        return false;
    }
    /* The images between the passes, as far as there are several. */
    if (mode == O2N_UP_FSR1 && !dlss_images(w, h)) {
        return false;
    }
    const bool fxaa_before = fxaa && fx_w;
    return !fxaa_before || fx_image(fx_w, fx_h, is_float);
}

bool o2n_up_dlss(uint32_t mode, bool fxaa, const DkFence *before,
                 /* what the game gave DLSS, and the part of it to scale */
                 const DkImage *in, uint32_t in_format, uint32_t in_w, uint32_t in_h,
                 O2nUpRect crop,
                 /* where it goes */
                 const DkImage *out, uint32_t out_format, uint32_t out_w, uint32_t out_h,
                 O2nUpRect dst, DkFence *done)
{
    const bool is_float = colour_of(in_format) == COLOUR_FLOAT;
    if (!g_up.ready || g_up.stuck || mode != g_up.mode || fxaa != g_up.fxaa ||
        (is_float && !g_up.hdr_ok)) {
        return false;
    }
    if (!crop.w || !crop.h || !dst.w || !dst.h || crop.x + crop.w > in_w ||
        crop.y + crop.h > in_h || dst.x + dst.w > out_w || dst.y + dst.h > out_h ||
        crop.w > dst.w || crop.h > dst.h) {
        return false;
    }
    /* At its own size there is only FXAA to do. */
    const bool upscale = crop.w != dst.w || crop.h != dst.h;
    const bool fsr1 = upscale && mode == O2N_UP_FSR1, fx = upscale && fxaa;
    if ((!upscale && !fxaa) ||
        (fsr1 && (!g_up.dlss_mem || !image_holds(&g_up.dlss[FSR_COLOR], dst.w, dst.h))) ||
        (fx && (!g_up.fx_mem || is_float != g_up.fx_float ||
                !image_holds(&g_up.fx, crop.w, crop.h)))) {
        return false;
    }
    DkImageView from, to;
    dkImageViewDefaults(&from, in);
    dkImageViewDefaults(&to, out);
    if (!is_float) {
        from.format = to.format = DkImageFormat_RGBA8_Unorm;
    }
    const Job job = {.in = &from,
                     .out = &to,
                     .in_w = in_w,
                     .in_h = in_h,
                     .out_h = out_h,
                     .crop = crop,
                     .dst = dst,
                     .tone_map = is_float,
                     .fxaa_only = !upscale,
                     .fx = fx ? &g_up.fx : NULL,
                     .fsr = fsr1 ? g_up.dlss : NULL};
    uint32_t s = up_open(before, crop, dst);
    job_record(s, &job);
    up_close(s, done, crop, dst);

    /* A line for each new kind of evaluation, up to 16. */
    static uint32_t lines, last;
    uint32_t kind = crop.w << 16 ^ crop.h ^ dst.w << 8 ^ in_format << 24;
    if ((g_up.jobs == 1 || kind != last) && lines < 16) {
        lines++;
        last = kind;
        O2N_INFO("NVN: upscale: %s does the work of DLSS here: %ux%u of a %ux%u texture in format "
                 "0x%x to %ux%u of %ux%u in format 0x%x, on a queue for that alone%s",
                 upscale ? up_label() : "FXAA", crop.w, crop.h, in_w, in_h, in_format, dst.w, dst.h,
                 out_w, out_h, out_format, is_float ? " through the tone map" : "");
    }
    return true;
}
