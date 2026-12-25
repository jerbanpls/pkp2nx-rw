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

/* What dkCmdBufReportCounter writes. */
typedef struct {
    uint64_t value, time;
} CounterReport;

/* One job's memory, free again once its fence has passed. */
typedef struct {
    _Alignas(0x1000) uint8_t cmd[CMD_BYTES];
    _Alignas(DK_UNIFORM_BUF_ALIGNMENT) uint8_t ubo[UBO_COUNT][DK_UNIFORM_BUF_ALIGNMENT];
    _Alignas(DK_IMAGE_DESCRIPTOR_ALIGNMENT) DkImageDescriptor image[IMG_COUNT];
    _Alignas(DK_SAMPLER_DESCRIPTOR_ALIGNMENT) DkSamplerDescriptor sampler;
    _Alignas(16) volatile CounterReport before, after; /* the passes */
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

/* Images in one memory block, there if mem is. */
typedef struct {
    DkMemBlock mem;
    Image image[FSR_IMAGES];
    bool failed; /* not to be tried again */
} ImageSet;

/* The GPU time of some jobs together. */
typedef struct {
    uint64_t ticks;
    uint32_t jobs;
} GpuTime;

/* What the set-up came to. It runs once. */
typedef enum {
    UP_NOT_TRIED,
    UP_WORKS, /* all of its checks passed */
    UP_BROKEN
} UpState;

static struct {
    UpState state;
    bool stuck;    /* work of a check never finished: free nothing */
    uint32_t mode; /* what it was set up for */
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

    ImageSet fsr;  /* RGBA8, of the targets' size: a source is never larger */
    ImageSet dlss; /* for DLSS, RGBA16F */
    ImageSet fx;   /* its first image: FXAA's result when an upscale follows */
    bool fx_float; /* that is RGBA16F, for float colour */
    bool hdr_tried, hdr_ok; /* the checks for float colour */

    uint64_t jobs;
    GpuTime time; /* since the last line about it */
    uint32_t time_lines;
    struct { /* since o2n_up_window_log */
        uint64_t jobs, sum_w, sum_h;
        GpuTime time;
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

/* Whether the GPU is through slice s's job, after up to ns. */
static bool slice_wait(uint32_t s, int64_t ns)
{
    if (dkFenceWait(&g_up.fence[s], ns) != DkResult_Success) {
        return false;
    }
    g_up.busy[s] = false;
    return true;
}

/* The slice whose turn it is, with an empty command list on it, marked if
   cmd_measure is to look at it. Its last job may still run. That is waited
   for without a limit: the job is one of ours and ends, and after a limit its
   commands would be written over while the GPU reads them. */
static uint32_t slice_take(bool mark)
{
    const uint32_t s = g_up.next;
    if (g_up.busy[s]) {
        slice_wait(s, -1);
    }
    g_up.next = (s + 1) % SLICES;
    dkCmdBufClear(g_up.cmd);
    dkCmdBufAddMemory(g_up.cmd, g_up.data,
                      (uint32_t)(offsetof(Data, slice) + s * sizeof(Slice) + offsetof(Slice, cmd)),
                      CMD_BYTES);
    volatile uint32_t *word = (volatile uint32_t *)up_data()->slice[s].cmd;
    for (uint32_t i = 0; mark && i < CMD_BYTES / 4; i++) {
        word[i] = CMD_MARK;
    }
    return s;
}

typedef struct {
    const DkImageView *in, *out;
    uint32_t in_w, in_h, out_h;
    O2nUpRect crop, dst; /* of in, of out */
    bool tone_map;
    bool fxaa_only;    /* FXAA from crop onto dst, which has its size */
    const Image *copy; /* the input goes to this image's corner first, or NULL */
    const Image *fx;   /* FXAA first, into the corner of this image, or NULL */
    const Image *fsr;  /* FSR 1's images (NULL: the mode is not FSR 1) */
} Job;

/* The images the job's shaders read, by IMG_*. In place of one it does without
   (NULL) stands the source: every descriptor is valid. */
static void job_descriptors(uint32_t s, const DkImageView *const image[IMG_COUNT])
{
    Slice *m = &up_data()->slice[s];
    for (uint32_t i = 0; i < IMG_COUNT; i++) {
        dkImageDescriptorInitialize(&m->image[i], image[i] ? image[i] : image[IMG_SOURCE], false,
                                    false);
    }
    DkSampler linear;
    dkSamplerDefaults(&linear);
    linear.minFilter = linear.magFilter = DkFilter_Linear;
    for (int axis = 0; axis < 3; axis++) {
        linear.wrapMode[axis] = DkWrapMode_ClampToEdge;
    }
    dkSamplerDescriptorInitialize(&m->sampler, &linear);
}

/* Waits for what was drawn or copied before, and binds all but what pass_draw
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

/* What a pass reads: crop, in an image of w x h. */
typedef struct {
    uint32_t w, h;
    O2nUpRect crop;
} PassInput;

/* One draw: a shader from one or two images onto a part of a target. */
typedef struct {
    uint32_t shader; /* its variant for the job already */
    uint32_t ubo;    /* where its constants go */
    int tex[2];      /* descriptors; the second may be IMG_NONE */
    const DkImageView *target;
    uint32_t target_h;
    O2nUpRect part;
} Pass;

/* The constants that put the pass's input onto its part of the target. */
static O2nUpUniforms pass_uniforms(const Pass *p, PassInput from, float strength)
{
    O2nUpUniforms u;
    o2n_up_uniforms(&u, from.crop, from.w, from.h, p->part, p->target_h, g_up.flip_frag, strength);
    return u;
}

static void pass_draw(uint32_t s, const Pass *p, const O2nUpUniforms *u)
{
    DkCmdBuf cmd = g_up.cmd;
    memcpy(up_data()->slice[s].ubo[p->ubo], u, sizeof(*u));
    O2nUpRect at = o2n_up_window_rect(p->part, p->target_h, g_up.flip_window);
    const DkViewport viewport = {(float)at.x, (float)at.y, (float)at.w, (float)at.h, 0.0f, 1.0f};
    const DkScissor scissor = {at.x, at.y, at.w, at.h};
    const DkShader *const stages[2] = {&g_up.shader[SH_VS], &g_up.shader[p->shader]};
    const DkResHandle tex[2] = {dkMakeTextureHandle((uint32_t)p->tex[0], 0),
                                dkMakeTextureHandle((uint32_t)p->tex[1], 0)};
    dkCmdBufBindRenderTarget(cmd, p->target, NULL);
    dkCmdBufSetViewports(cmd, 0, &viewport, 1);
    dkCmdBufSetScissors(cmd, 0, &scissor, 1);
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, stages, 2);
    dkCmdBufBindUniformBuffer(cmd, DkStage_Fragment, 0,
                              SLICE_GPU(s, ubo) + p->ubo * DK_UNIFORM_BUF_ALIGNMENT,
                              DK_UNIFORM_BUF_ALIGNMENT);
    dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, tex, p->tex[1] == IMG_NONE ? 1 : 2);
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
}

/* The job's variant of a pass's shader. */
static uint32_t job_shader(const Job *j, uint32_t sh)
{
    return j->tone_map ? sh + SH_TM : sh;
}

/* A job's last pass: shader sh from `from` in image descriptor tex onto the
   job's part of the target. */
static void pass_to_target(uint32_t s, const Job *j, uint32_t ubo, uint32_t sh, int tex,
                           PassInput from, float strength)
{
    const Pass p = {job_shader(j, sh), ubo, {tex, IMG_NONE}, j->out, j->out_h, j->dst};
    const O2nUpUniforms u = pass_uniforms(&p, from, strength);
    pass_draw(s, &p, &u);
}

/* FSR 1's first half: the source into the corner of the colour image, in
   dst's size. */
static void job_easu(uint32_t s, const Job *j, PassInput from, const DkImageView *color,
                     const DkImageView *edges)
{
    const Image *ci = &j->fsr[FSR_COLOR], *ei = &j->fsr[FSR_EDGES];
    const O2nUpRect crop = from.crop;
    /* The edges once per source texel. The constants are those for the crop
       alone, moved, as what is drawn has one texel more on each side. */
    Pass find = {job_shader(j, SH_EASA), UBO_EASA, {IMG_SOURCE, IMG_NONE}, edges, ei->h,
                 {0, 0, crop.w, crop.h}};
    O2nUpUniforms u = pass_uniforms(&find, from, 0.0f);
    u.map[2] -= 1.0f;
    u.map[3] -= 1.0f;
    find.part.w += 2;
    find.part.h += 2;
    pass_draw(s, &find, &u);
    dkCmdBufBarrier(g_up.cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
    /* EASU reads them blended; the shader wants the edge image's size. */
    const Pass scale = {job_shader(j, SH_EASU), UBO_MAIN, {IMG_SOURCE, IMG_EDGES}, color, ci->h,
                        {0, 0, j->dst.w, j->dst.h}};
    u = pass_uniforms(&scale, (PassInput){ei->w, ei->h, crop}, o2n_up_strength[O2N_UP_FSR1]);
    pass_draw(s, &scale, &u);
}

/* The job's crop into the corner of `to`, texel by texel; what reads it there
   gets *from. */
static void job_copy(const Job *j, const Image *to, DkImageView *view, PassInput *from)
{
    const O2nUpRect c = j->crop;
    const DkImageRect there = {c.x, c.y, 0, c.w, c.h, 1}, corner = {0, 0, 0, c.w, c.h, 1};
    dkImageViewDefaults(view, &to->img);
    dkCmdBufCopyImage(g_up.cmd, j->in, &there, view, &corner, 0);
    *from = (PassInput){to->w, to->h, {0, 0, c.w, c.h}};
}

/* FXAA before an upscale: into the corner of j->fx, which is what the next
   pass reads. */
static PassInput job_fxaa(uint32_t s, const Job *j, PassInput from, const DkImageView *to)
{
    const Image *const fx = j->fx;
    const Pass p = {job_shader(j, SH_FXAA), UBO_FXAA, {IMG_INPUT, IMG_NONE}, to, fx->h,
                    {0, 0, from.crop.w, from.crop.h}};
    const O2nUpUniforms u = pass_uniforms(&p, from, 0.0f);
    pass_draw(s, &p, &u);
    return (PassInput){fx->w, fx->h, p.part};
}

/* Records a job's passes. They never read the image they draw into. */
static void job_record(uint32_t s, const Job *j)
{
    DkImageView copy, fx, color, edges;
    const DkImageView *input = j->in;
    PassInput from = {j->in_w, j->in_h, j->crop};
    if (j->copy) {
        job_copy(j, j->copy, &copy, &from);
        input = &copy;
    }
    const DkImageView *image[IMG_COUNT] = {[IMG_SOURCE] = input, [IMG_INPUT] = input};
    if (j->fsr) {
        dkImageViewDefaults(&color, &j->fsr[FSR_COLOR].img);
        dkImageViewDefaults(&edges, &j->fsr[FSR_EDGES].img);
        image[IMG_COLOR] = &color;
        image[IMG_EDGES] = &edges;
    }
    if (j->fx) {
        dkImageViewDefaults(&fx, &j->fx->img);
        image[IMG_SOURCE] = &fx;
    }
    job_descriptors(s, image);
    job_begin(s);
    if (j->fxaa_only) {
        pass_to_target(s, j, UBO_FXAA, SH_FXAA, IMG_INPUT, from, 0.0f);
        return;
    }
    if (j->fx) {
        from = job_fxaa(s, j, from, &fx);
        job_begin(s);
    }
    if (g_up.mode == O2N_UP_FSR1) {
        const Image *const half = &j->fsr[FSR_COLOR];
        job_easu(s, j, from, &color, &edges);
        dkCmdBufBarrier(g_up.cmd, DkBarrier_Fragments, DkInvalidateFlags_Image);
        from = (PassInput){half->w, half->h, {0, 0, j->dst.w, j->dst.h}};
        pass_to_target(s, j, UBO_RCAS, SH_RCAS, IMG_COLOR, from, o2n_up_strength[O2N_UP_FSR1]);
    } else {
        /* Mode "none", with FXAA: bilinear alone. */
        pass_to_target(s, j, UBO_MAIN, SH_SHARP, IMG_SOURCE, from,
                       g_up.mode == O2N_UP_SHARP ? o2n_up_strength[O2N_UP_SHARP] : 0.0f);
    }
}

/* --- memory and images ----------------------------------------------------- */

/* NULL when there is none, after all has been given back that can be. */
static DkMemBlock block_make(uint32_t size, uint32_t flags)
{
    DkMemBlockMaker maker;
    dkMemBlockMakerDefaults(&maker, g_nvn.dev, size);
    maker.flags = flags;
    return o2n_nvn_memblock(&maker);
}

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
    *mem = block_make(size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    for (uint32_t i = 0; *mem && i < n; i++) {
        dkImageInitialize(&image[i].img, &layout[i], *mem, at[i]);
        image[i].w = spec[i].w;
        image[i].h = spec[i].h;
    }
    return size;
}

static uint32_t fsr_make(ImageSet *set, uint32_t w, uint32_t h, DkImageFormat color, uint32_t flags)
{
    const ImageSpec spec[FSR_IMAGES] = {
        [FSR_COLOR] = {w, h, color, DkImageFlags_UsageRender | flags},
        [FSR_EDGES] = {w + 2, h + 2, DkImageFormat_RGBA16_Float, DkImageFlags_UsageRender},
    };
    uint32_t size = images_make(spec, FSR_IMAGES, &set->mem, set->image);
    set->failed = !set->mem;
    return size;
}

/* Images that are to be made again: the queue may still use the old ones. */
static void images_free(ImageSet *set)
{
    dkQueueWaitIdle(g_up.queue);
    dkMemBlockDestroy(set->mem);
    set->mem = NULL;
}

/* They are there, and the first has room for w x h. */
static bool images_hold(const ImageSet *set, uint32_t w, uint32_t h)
{
    return set->mem && w <= set->image[0].w && h <= set->image[0].h;
}

/* FXAA's image is there, for this kind of colour and at least that size. */
static bool fx_holds(bool is_float, uint32_t w, uint32_t h)
{
    return g_up.fx_float == is_float && images_hold(&g_up.fx, w, h);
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
    if (g_up.fsr.mem) {
        return images_hold(&g_up.fsr, w, h);
    }
    uint32_t size =
        fsr_make(&g_up.fsr, w, h, DkImageFormat_RGBA8_Unorm, DkImageFlags_Usage2DEngine);
    if (!size) {
        return false;
    }
    if (g_up.fsr.failed) { /* the next work tries again */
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
    ImageSet *const set = &g_up.dlss;
    if (images_hold(set, w, h) || set->failed) {
        return !set->failed;
    }
    if (set->mem) {
        w = larger(w, set->image[FSR_COLOR].w);
        h = larger(h, set->image[FSR_COLOR].h);
        images_free(set);
    }
    uint32_t size = fsr_make(set, w, h, DkImageFormat_RGBA16_Float, 0);
    if (!size) {
        O2N_ERR("NVN: upscale: DLSS stand-in: deko3d has no layout for the %ux%u picture between "
                "the steps of FSR 1; it copies with a filter as before",
                w, h);
    } else if (set->failed) {
        O2N_ERR("NVN: upscale: DLSS stand-in: could not get the %ux%u picture between the steps of "
                "FSR 1; it copies with a filter as before",
                w, h);
    } else {
        O2N_INFO("NVN: upscale: DLSS stand-in: between its two steps FSR 1 keeps a picture of "
                 "%ux%u in RGBA16F, which with the edge analysis takes %u KiB",
                 w, h, size >> 10);
    }
    return !set->failed;
}

/* FXAA's result for inputs of w x h, float or bytes. Made again for a larger
   input or for the other kind. */
static bool fx_image(uint32_t w, uint32_t h, bool is_float)
{
    if (fx_holds(is_float, w, h)) {
        return true;
    }
    ImageSet *const set = &g_up.fx;
    if (set->failed) {
        return false;
    }
    if (set->mem) {
        if (g_up.fx_float == is_float) {
            w = larger(w, set->image[0].w);
            h = larger(h, set->image[0].h);
        }
        images_free(set);
    }
    const ImageSpec spec = {w, h, is_float ? DkImageFormat_RGBA16_Float : DkImageFormat_RGBA8_Unorm,
                            DkImageFlags_UsageRender};
    uint32_t size = images_make(&spec, 1, &set->mem, set->image);
    g_up.fx_float = is_float;
    set->failed = !set->mem;
    if (!size) {
        O2N_ERR("NVN: upscale: DLSS stand-in: deko3d has no layout for a %ux%u target for FXAA; it "
                "copies with a filter as before",
                w, h);
    } else if (set->failed) {
        O2N_ERR("NVN: upscale: DLSS stand-in: could not get a %ux%u target for FXAA; it copies "
                "with a filter as before",
                w, h);
    } else {
        O2N_INFO("NVN: upscale: the FXAA target is %ux%u (%s, %u KiB)", w, h,
                 is_float ? "RGBA16F" : "RGBA8", size >> 10);
    }
    return !set->failed;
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
    const bool finished = slice_wait(s, CHECK_WAIT_NS);
    g_up.stuck |= !finished;
    return finished;
}

/* A check's images are done with, but not if the GPU did not answer: then it
   may still write to them, and they stay for good. */
static void check_free(DkMemBlock mem)
{
    if (!g_up.stuck) {
        dkMemBlockDestroy(mem);
    }
}

/* Where a check's texels are in Data: what its source gets, what the target has
   before the job, and what comes back of it. */
typedef struct {
    DkGpuAddr src, fill, back;
} CheckData;
#define CHECK_DATA(of) {UP_GPU(of.src), UP_GPU(of.fill), UP_GPU(of.back)}

/* Runs job, which has all but its images, from src onto dst, both square and
   filled first. False as check_run. */
static bool check_job(const Image *src, const Image *dst, CheckData at, Job job)
{
    DkImageView in, out;
    dkImageViewDefaults(&in, &src->img);
    dkImageViewDefaults(&out, &dst->img);
    job.in = &in;
    job.in_w = job.in_h = src->w;
    job.out = &out;
    job.out_h = dst->h;
    const uint32_t s = slice_take(true);
    copy_to_image(at.src, &in, src->w);
    copy_to_image(at.fill, &out, dst->w);
    job_record(s, &job);
    return check_run(s, &out, dst->w, at.back);
}

/* The set-up mode's passes on the test pattern: a crop in the source onto a
   corner of the target, whose rest has to stay as it was. */
static Job pattern_job(const Image *fsr, bool tone_map)
{
    return (Job){
        .crop = {O2N_UP_TEST_CROP_AT, O2N_UP_TEST_CROP_AT, O2N_UP_TEST_CROP, O2N_UP_TEST_CROP},
        .dst = {0, 0, O2N_UP_TEST_RECT, O2N_UP_TEST_RECT},
        .tone_map = tone_map,
        .fsr = fsr,
    };
}

/* All checks return the number of wrong texels. This many stand for a check
   that could not run. */
#define CHECK_NOT_RUN UINT32_MAX

static uint32_t check_pattern(const Image *src, const Image *dst, const Image *fsr, uint32_t *first)
{
    Data *d = up_data();
    for (uint32_t i = 0; i < SQUARE(O2N_UP_TEST_DST); i++) {
        d->test.fill[i] = O2N_UP_TEST_MARKER;
        d->test.back[i] = 0;
    }
    const CheckData at = CHECK_DATA(test);
    if (!check_job(src, dst, at, pattern_job(fsr, false))) {
        return CHECK_NOT_RUN;
    }
    const O2nUpCheck found = o2n_up_test_check(d->test.back);
    *first = found.first;
    return found.wrong;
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
    const uint32_t s = slice_take(true);
    copy_to_image(UP_GPU(edge.src), &in, src->w);
    const DkImageView *const image[IMG_COUNT] = {
        [IMG_SOURCE] = &in, [IMG_COLOR] = &color, [IMG_EDGES] = &edges, [IMG_INPUT] = &in};
    job_descriptors(s, image);
    job_begin(s);
    const uint32_t margin = O2N_UP_EDGE_CROP_AT, side = O2N_UP_EDGE_CROP;
    const PassInput from = {src->w, src->h, {margin, margin, side, side}};
    const Job job = {.dst = {0, 0, O2N_UP_EDGE_DST, O2N_UP_EDGE_DST}, .fsr = fsr};
    job_easu(s, &job, from, &color, &edges);
    const bool ran = check_run(s, &color, O2N_UP_EDGE_DST, UP_GPU(edge.back));
    if (!ran) {
        return CHECK_NOT_RUN;
    }
    const O2nUpEdge found = o2n_up_edge_check(d->edge.back);
    *worst = found.worst;
    return found.wrong;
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
        return CHECK_NOT_RUN;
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
    const CheckData at = CHECK_DATA(fxaa);
    const O2nUpRect all = {0, 0, N, N};
    uint32_t wrong = CHECK_NOT_RUN;
    if (check_job(&image[0], &image[1], at,
                  (Job){.crop = all, .dst = all, .tone_map = is_float, .fxaa_only = true})) {
        const O2nUpCheck found = is_float
                                     ? o2n_up_fxaa_hdr_check(d->fxaa.back)
                                     : o2n_up_fxaa_check((const uint32_t *)d->fxaa.back);
        wrong = found.wrong;
        *first = found.first;
        *blended = found.blended;
    }
    check_free(mem);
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
        return CHECK_NOT_RUN;
    }
    Data *d = up_data();
    o2n_up_hdr_source(d->hdr.src);
    for (uint32_t i = 0; i < SQUARE(O2N_UP_TEST_DST) * 4; i++) {
        d->hdr.fill[i] = O2N_UP_HDR_MARKER;
        d->hdr.back[i] = 0;
    }
    const CheckData at = CHECK_DATA(hdr);
    const bool ran = check_job(&image[SRC], &image[DST], at, pattern_job(&image[FSR], true));
    O2nUpCheck found = {.wrong = CHECK_NOT_RUN};
    if (ran) {
        found = o2n_up_hdr_check(d->hdr.back);
        *first = found.first;
    }
    check_free(mem);
    return found.wrong;
}

/* The images of the set-up's checks. */
enum { SET_SRC, SET_DST, SET_FSR, SET_ESRC = SET_FSR + FSR_IMAGES, SET_EFSR,
       SET_IMAGES = SET_EFSR + FSR_IMAGES };

/* The ways rows can run, the two usual cases first. */
enum { WAYS = 4 };
static const struct {
    bool window, frag;
} k_ways[WAYS] = {{false, false}, {true, true}, {true, false}, {false, true}};

/* What the checks found, by way. */
typedef struct {
    uint32_t wrong[WAYS], first[WAYS]; /* texels of the pattern; the first of them */
    uint32_t off[WAYS], worst;         /* FSR 1's colour values at the edges; by how much */
    bool scaled;                       /* the scaling passed with one */
    bool fx_ran;
    uint32_t fx_wrong, fx_blended, fx_first; /* FXAA, of its last run */
} CheckResult;

/* All the mode's checks with rows running one way, which stays set. FSR 1
   takes the edge check as well: with a wrong gl_FragCoord in both EASU and RCAS
   the pattern can come out right, as the two cancel out; EASU's result alone
   shows it. */
static bool check_way(uint32_t way, const Image image[SET_IMAGES], CheckResult *r)
{
    g_up.flip_window = k_ways[way].window;
    g_up.flip_frag = k_ways[way].frag;
    r->wrong[way] =
        check_pattern(&image[SET_SRC], &image[SET_DST], &image[SET_FSR], &r->first[way]);
    if (r->wrong[way]) {
        return false;
    }
    if (g_up.mode == O2N_UP_FSR1) {
        uint32_t by = 0;
        r->off[way] = check_edges(&image[SET_ESRC], &image[SET_EFSR], &by);
        r->worst = larger(r->worst, by);
        if (r->off[way] > O2N_UP_EDGE_ALLOW) {
            return false;
        }
    }
    r->scaled = true;
    if (g_up.fxaa) {
        r->fx_ran = true;
        r->fx_wrong = check_fxaa(false, &r->fx_blended, &r->fx_first);
        return r->fx_wrong == 0 && r->fx_blended >= O2N_UP_FXAA_BLEND;
    }
    return true;
}

static void check_log(const CheckResult *r, bool passed, uint32_t way)
{
    static const char *const rows[2] = {"from the first", "from the last"};
    if (passed) {
        O2N_INFO("NVN: upscale: %s self-check passed: window rows %s, fragment rows %s, at most "
                 "%u of %u bytes of command memory used",
                 up_label(), rows[g_up.flip_window], rows[g_up.flip_frag], g_up.cmd_most,
                 CMD_BYTES);
        if (g_up.mode == O2N_UP_FSR1) {
            O2N_INFO("NVN: upscale: its edge check: %u colour values are off by more than %u "
                     "levels (up to %u may be)",
                     r->off[way], O2N_UP_EDGE_TOL, O2N_UP_EDGE_ALLOW);
        }
    } else if (!r->scaled) {
        const uint32_t at = r->first[WAYS - 1];
        O2N_ERR("NVN: upscale: %s self-check failed whichever way the rows run: wrong texels %u, "
                "%u, %u, %u; colour values off at the edges %u, %u, %u, %u, by up to %u levels; "
                "the last way's first wrong texel is %u,%u = %08x. The 2D engine goes on "
                "stretching the present",
                up_label(), r->wrong[0], r->wrong[1], r->wrong[2], r->wrong[3], r->off[0],
                r->off[1], r->off[2], r->off[3], r->worst, at % O2N_UP_TEST_DST,
                at / O2N_UP_TEST_DST, up_data()->test.back[at]);
    }
    if (!r->fx_ran) {
        return;
    }
    if (passed) {
        O2N_INFO("NVN: upscale: FXAA works (it blended %u texels, and %u are enough)",
                 r->fx_blended, O2N_UP_FXAA_BLEND);
    } else if (r->fx_wrong == CHECK_NOT_RUN) {
        O2N_ERR("NVN: upscale: whether FXAA works is not known, for lack of memory or as the GPU "
                "did not answer; the DLSS stand-in goes on with a filtered copy");
    } else {
        O2N_ERR("NVN: upscale: FXAA does not work: %u texels are wrong, beginning at %u,%u, and %u "
                "are blended where it should be %u or more; the DLSS stand-in goes on with a "
                "filtered copy",
                r->fx_wrong, r->fx_first % O2N_UP_FXAA_N, r->fx_first / O2N_UP_FXAA_N,
                r->fx_blended, O2N_UP_FXAA_BLEND);
    }
}

/* Finds the way rows run with which every check passes, and leaves it set. */
static bool up_check(void)
{
    const uint32_t from = O2N_UP_TEST_SRC, to = O2N_UP_TEST_DST, eto = O2N_UP_EDGE_DST;
    const DkImageFormat rgba8 = DkImageFormat_RGBA8_Unorm, rgba16f = DkImageFormat_RGBA16_Float;
    const uint32_t render = DkImageFlags_UsageRender;
    const ImageSpec spec[SET_IMAGES] = {
        [SET_SRC] = {from, from, rgba8, 0},
        [SET_DST] = {to, to, rgba8, render},
        [SET_FSR + FSR_COLOR] = {to, to, rgba8, render},
        [SET_FSR + FSR_EDGES] = {to, to, rgba16f, render},
        [SET_ESRC] = {O2N_UP_EDGE_SRC, O2N_UP_EDGE_SRC, rgba8, 0},
        [SET_EFSR + FSR_COLOR] = {eto, eto, rgba8, render},
        [SET_EFSR + FSR_EDGES] = {eto + 2, eto + 2, rgba16f, render},
    };
    _Static_assert(O2N_UP_TEST_CROP + 2 <= O2N_UP_TEST_DST, "room for the crop's edges");
    DkMemBlock mem;
    Image image[SET_IMAGES];
    const uint32_t size = images_make(spec, SET_IMAGES, &mem, image);
    if (!mem) {
        O2N_ERR("NVN: upscale: no self-check, as its images %s (0x%x bytes): the 2D engine goes "
                "on stretching the present",
                size ? "get no memory" : "cannot be laid out", size);
        return false;
    }
    o2n_up_test_source(up_data()->test.src);
    o2n_up_edge_picture(up_data()->edge.src, false);

    CheckResult r = {0};
    uint32_t way = 0;
    bool passed = check_way(way, image, &r);
    while (!passed && !g_up.stuck && way + 1 < WAYS) {
        passed = check_way(++way, image, &r);
    }
    if (g_up.stuck) {
        O2N_ERR("NVN: upscale: no answer from the GPU to the self-check after %u ms; pictures are "
                "stretched by the 2D engine as before",
                (unsigned)(CHECK_WAIT_NS / 1000000));
    } else {
        check_log(&r, passed, way);
    }
    check_free(mem);
    return passed; /* never with the GPU stuck: the check it was at has failed */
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

/* Whether the file has a head, code, and all that the head says. */
static bool shader_whole(uint32_t i)
{
    const DkshHead head = shader_head(i);
    const uint64_t needs = (uint64_t)head.control_size + head.code_size;
    return head.magic == 0x48534B44u && head.code_size && needs <= *k_shaders[i].size;
}

/* Where each shader's code goes in one block. The bytes they take, 0 if a file
   is not what the build should have made. */
static uint32_t shaders_place(uint32_t at[SH_COUNT])
{
    uint32_t end = 0, i = 0;
    while (i < SH_COUNT && shader_whole(i)) {
        at[i] = end;
        end = up_align(end + shader_head(i++).code_size, DK_SHADER_CODE_ALIGNMENT);
    }
    if (i < SH_COUNT) {
        O2N_ERR("NVN: upscale: shader %u of the build is broken: it does not begin as a DKSH "
                "file", i);
        return 0;
    }
    return end;
}

/* The two blocks everything is in, or none. */
static bool blocks_make(uint32_t code_size)
{
    const uint32_t flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    DkMemBlock data = NULL;
    DkMemBlock code =
        block_make(up_align(code_size + DK_SHADER_CODE_UNUSABLE_SIZE, DK_MEMBLOCK_ALIGNMENT),
                   flags | DkMemBlockFlags_Code);
    if (code && (data = block_make(sizeof(Data), flags))) {
        g_up.code = code;
        g_up.data = data;
        return true;
    }
    O2N_ERR("NVN: upscale: could not make its memory (code 0x%x, data 0x%x)", code_size,
            (unsigned)sizeof(Data));
    if (code) {
        dkMemBlockDestroy(code);
    }
    return false;
}

/* Copies shader i of the build to `at` in the code block, and has deko3d read
   its head. */
static bool shader_make(uint32_t i, uint32_t at)
{
    const uint8_t *const file = k_shaders[i].file;
    const DkshHead head = shader_head(i);
    const uint32_t errors = o2n_nvn_dk_errors();
    memcpy((uint8_t *)dkMemBlockGetCpuAddr(g_up.code) + at, file + head.control_size,
           head.code_size);
    DkShaderMaker maker;
    dkShaderMakerDefaults(&maker, g_up.code, at);
    maker.control = file;
    dkShaderInitialize(&g_up.shader[i], &maker);
    return o2n_nvn_dk_errors() == errors && dkShaderIsValid(&g_up.shader[i]);
}

static bool shaders_load(void)
{
    uint32_t at[SH_COUNT];
    const uint32_t size = shaders_place(at);
    if (!size || !blocks_make(size)) {
        return false;
    }
    for (uint32_t i = 0; i < SH_COUNT; i++) {
        if (!shader_make(i, at[i])) {
            O2N_ERR("NVN: upscale: shader %u of the build was not accepted by deko3d", i);
            return false;
        }
    }
    return true;
}

/* The upscaler's own queue, so that its jobs wait for nothing but their fence,
   and the command buffer for it. */
static bool queue_make(void)
{
    const uint32_t errors = o2n_nvn_dk_errors();
    DkQueueMaker queue;
    dkQueueMakerDefaults(&queue, g_nvn.dev);
    queue.flags =
        DkQueueFlags_DisableZcull | DkQueueFlags_MediumPrio | DkQueueFlags_Graphics;
    g_up.queue = dkQueueCreate(&queue);
    if (g_up.queue) {
        DkCmdBufMaker cmd;
        dkCmdBufMakerDefaults(&cmd, g_nvn.dev);
        g_up.cmd = dkCmdBufCreate(&cmd);
    }
    return g_up.cmd && o2n_nvn_dk_errors() == errors;
}

/* The state all passes share: no culling, blending or depth. */
static void state_make(void)
{
    dkRasterizerStateDefaults(&g_up.raster);
    g_up.raster.cullMode = DkFace_None;
    dkColorStateDefaults(&g_up.color);
    dkColorWriteStateDefaults(&g_up.write);
    dkDepthStencilStateDefaults(&g_up.depth);
    g_up.depth.depthTestEnable = g_up.depth.depthWriteEnable = false;
}

/* Once, at the first use, for the mode and FXAA asked for then. What was made
   stays for o2n_up_fini when it fails. */
static bool up_setup(uint32_t mode, bool fxaa)
{
    g_up.state = UP_BROKEN; /* until the end says otherwise */
    g_up.mode = mode;
    g_up.fxaa = fxaa;
    if (!shaders_load()) {
        return false;
    }
    memset(up_data(), 0, sizeof(Data));
    if (!queue_make()) {
        O2N_ERR("NVN: upscale: deko3d did not make the queue or its command buffer");
        return false;
    }
    state_make();
    if (!up_check()) {
        return false;
    }
    g_up.state = UP_WORKS;
    return true;
}

/* Whether to say something that one line is enough for. */
static bool first_time(bool *told)
{
    const bool first = !*told;
    *told = true;
    return first;
}

/* For a caller whose guard caught an error out of here: no job and no other
   try from now on. What was made stays for o2n_up_fini. */
void o2n_up_failed(void)
{
    g_up.state = UP_BROKEN;
}

/* The parts of the three "can this run" questions they have in common.
   False: no, and never. what: what the caller does instead. */
static bool up_possible(const char *what)
{
    if (g_up.state == UP_BROKEN) {
        return false;
    }
#ifdef O2N_UAM_PATCHED
    (void)what;
    return true;
#else
    /* The stock uam makes wrong code of shaders with many texture reads
       (app/Makefile). */
    static bool told;
    if (first_time(&told)) {
        O2N_ERR("NVN: upscale: this build has no upscalers, as Ounce2NX's uam was missing (make "
                "shader-tools); %s",
                what);
    }
    return false;
#endif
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
        const DkMemBlock mem[] = {g_up.fsr.mem, g_up.dlss.mem, g_up.fx.mem, g_up.data, g_up.code};
        for (size_t i = 0; i < sizeof(mem) / sizeof(mem[0]); i++) {
            if (mem[i]) {
                dkMemBlockDestroy(mem[i]);
            }
        }
    }
    memset(&g_up, 0, sizeof(g_up));
}

/* --- GPU time and log lines ------------------------------------------------ */

static void time_add(GpuTime *t, uint64_t ticks)
{
    t->ticks += ticks;
    t->jobs++;
}

/* The mean of one job, as the two numbers of "%lu.%02lu ms". */
typedef struct {
    unsigned long ms, hundredths;
} MeanTime;

static MeanTime time_mean(const GpuTime *t)
{
    /* The GPU's clock runs at 614.4 MHz. */
    const uint64_t us = t->jobs ? t->ticks * 625u / 384u / 1000u / t->jobs : 0;
    return (MeanTime){us / 1000u, us % 1000u / 10u};
}

/* Slice s is taken again: adds the GPU time of the job it had before, which is
   done. Now and then a line, for which crop and dst are. */
static void up_timing(uint32_t s, O2nUpRect crop, O2nUpRect dst)
{
    const Slice *m = &up_data()->slice[s];
    const uint64_t begin = m->before.time, end = m->after.time;
    if (begin && end > begin) {
        time_add(&g_up.time, end - begin);
        time_add(&g_up.win.time, end - begin);
    }
    const uint64_t n = g_up.jobs;
    const bool due = n == 64 || n == 1024 || n == 8192 || (n && n % 0x10000 == 0);
    if (!due || !g_up.time.jobs || g_up.time_lines >= 32) {
        return;
    }
    const MeanTime mean = time_mean(&g_up.time);
    O2N_INFO("NVN: upscale: %s, %ux%u to %ux%u, takes %lu.%02lu ms of the GPU for each present "
             "(mean of %u)",
             up_label(), crop.w, crop.h, dst.w, dst.h, mean.ms, mean.hundredths, g_up.time.jobs);
    g_up.time_lines++;
    g_up.time = (GpuTime){0};
}

/* The jobs of the last `frames` frames, for the frame pacing report. */
void o2n_up_window_log(uint64_t frames)
{
    __auto_type win = &g_up.win;
    const uint64_t n = win->jobs;
    if (!frames || !n) {
        return;
    }
    const uint64_t tenths = n * 10 / frames; /* jobs a frame */
    const MeanTime mean = time_mean(&win->time);
    O2N_INFO("frame pacing: upscale: %s ran %lu times (%lu.%lu a frame), its input %ux%u to "
             "%ux%u (%lux%lu on average), its output %ux%u; %lu.%02lu ms of GPU time each (%u "
             "measured)",
             up_label(), (unsigned long)n, (unsigned long)(tenths / 10),
             (unsigned long)(tenths % 10), win->least.w, win->least.h, win->most.w, win->most.h,
             (unsigned long)(win->sum_w / n), (unsigned long)(win->sum_h / n), win->dst.w,
             win->dst.h, mean.ms, mean.hundredths, win->time.jobs);
    memset(win, 0, sizeof(*win));
}

/* --- the callers' side ----------------------------------------------------- */

/* Starts a job's list: it waits for `before`, then takes the time. */
static uint32_t up_open(const DkFence *before, O2nUpRect crop, O2nUpRect dst)
{
    const bool first = g_up.jobs == 0;
    const uint32_t s = slice_take(first); /* up_close measures the first */
    if (!first) {
        up_timing(s, crop, dst);
    }
    g_up.jobs++;
    Slice *m = &up_data()->slice[s];
    m->before = m->after = (CounterReport){0, 0};
    dkCmdBufWaitFence(g_up.cmd, (DkFence *)before);
    dkCmdBufReportCounter(g_up.cmd, DkCounter_Timestamp, SLICE_GPU(s, before));
    return s;
}

/* Ends and submits it; `done` is signalled behind it. */
static void up_close(uint32_t s, DkFence *done, O2nUpRect crop, O2nUpRect dst)
{
    dkCmdBufReportCounter(g_up.cmd, DkCounter_Timestamp, SLICE_GPU(s, after));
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

/* One job between its fences. */
static void up_run(const Job *j, NvnUpFences *f)
{
    const uint32_t s = up_open(&f->before, j->crop, j->dst);
    job_record(s, j);
    up_close(s, &f->done, j->crop, j->dst);
}

/* Whether a picture's part has texels, and all of them in the picture. */
static bool part_ok(const NvnUpPicture *p)
{
    const O2nUpRect r = p->part;
    return r.w && r.h && r.x + r.w <= p->w && r.y + r.h <= p->h;
}

/* The job for a work, without what its passes need between them. in and out:
   the whole of both images, in their own formats. */
static Job work_job(const NvnUpWork *w, DkImageView *in, DkImageView *out)
{
    dkImageViewDefaults(in, w->from.img);
    dkImageViewDefaults(out, w->to.img);
    return (Job){.in = in, .out = out, .in_w = w->from.w, .in_h = w->from.h, .out_h = w->to.h,
                 .crop = w->from.part, .dst = w->to.part};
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

/* Whether the upscaler is there and may be given work. Stuck: a check for
   float colour that never ended has a slice, and the wait for that would not
   end either. */
static bool up_usable(void)
{
    return g_up.state == UP_WORKS && !g_up.stuck;
}

/* Whether it was also made for this work's passes. */
static bool up_is(const NvnUpWork *w)
{
    return up_usable() && g_up.mode == w->mode && g_up.fxaa == w->fxaa;
}

/* For the scene and DLSS, which share one set-up: the first to come makes it,
   and it stays for the mode and FXAA of that time. */
static bool up_ready_for(const NvnUpWork *w)
{
    if (g_up.state == UP_NOT_TRIED) {
        up_setup(w->mode, w->fxaa);
    }
    static bool told;
    const bool can = up_is(w);
    if (!can && up_usable() && first_time(&told)) {
        O2N_ERR("NVN: upscale: the setting is %s, but at boot it was made ready for %s; pictures "
                "are stretched or copied as the game does it",
                o2n_up_passes(w->mode, w->fxaa), up_label());
    }
    return can;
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
    const bool readable = colour_of(nvn_format) == COLOUR_BYTES || nvn_format == 0x6D ||
                          nvn_format == 0x37 || nvn_format == 0x9A || nvn_format == 0x9C;
    if (!readable && first_time(&told)) {
        O2N_INFO("NVN: upscale: the passes do not read window textures of format 0x%x; for "
                 "those the 2D engine goes on stretching the present",
                 nvn_format);
    }
    return readable;
}

/* A window texture's part onto the swapchain image. */
bool o2n_up_present(const NvnUpWork *w, NvnUpFences *f)
{
    const NvnUpPicture *const from = &w->from, *const to = &w->to;
    if (g_up.state == UP_NOT_TRIED) {
        up_setup(w->mode, false);
    }
    const bool can = up_usable() && w->mode == g_up.mode;
    if (!can || !from->part.w || !from->part.h || !part_ok(to)) {
        return false;
    }
    const bool fsr1 = w->mode == O2N_UP_FSR1;
    if (fsr1 && !fsr_images(to->w, to->h)) {
        return false;
    }
    DkImageView in, out;
    Job job = work_job(w, &in, &out);
    in.format = nvn_window_raw_format(from->format);
    job.fsr = fsr1 ? g_up.fsr.image : NULL;
    up_run(&job, f);
    if (g_up.jobs == 1) {
        O2N_INFO("NVN: upscale: %s makes %ux%u, a part of a %ux%u texture, into %ux%u, on a queue "
                 "for that alone (its commands take up to %u of %u bytes)",
                 o2n_up_label(w->mode), from->part.w, from->part.h, from->w, from->h, to->part.w,
                 to->part.h, g_up.cmd_most, CMD_BYTES);
    }
    return true;
}

bool o2n_up_scene_ready(const NvnUpWork *w)
{
    const NvnUpPicture *const to = &w->to;
    if ((w->mode == O2N_UP_NONE && !w->fxaa) || w->mode >= O2N_UP_COUNT ||
        !up_possible("its scene is stretched as the game does it")) {
        return false;
    }
    /* Both sides are RGBA8: the image between the passes loses nothing. */
    static bool told;
    if (colour_of(to->format) != COLOUR_BYTES) {
        if (first_time(&told)) {
            O2N_INFO("NVN: upscale: the scene upscaler does not take the format 0x%x that the "
                     "game stretches its scene into, and leaves that to the game",
                     to->format);
        }
        return false;
    }
    if (!up_ready_for(w) || !fsr_images(to->w, to->h)) {
        return false;
    }
    /* FXAA's result goes to FSR 1's colour image, but not when FSR 1 needs
       that itself. */
    return !w->fxaa || w->mode != O2N_UP_FSR1 || fx_image(to->w, to->h, false);
}

/* The scene is in the viewport from.part of an image, all of which it is to
   fill. */
bool o2n_up_scene(const NvnUpWork *w, NvnUpFences *f)
{
    const NvnUpPicture *const to = &w->to;
    const bool fsr1 = w->mode == O2N_UP_FSR1, fxaa = w->fxaa;
    if (!up_is(w) || !part_ok(&w->from) || !images_hold(&g_up.fsr, to->w, to->h) ||
        (fsr1 && fxaa && !fx_holds(false, to->w, to->h))) {
        return false;
    }
    DkImageView in, out;
    Job job = work_job(w, &in, &out);
    in.format = out.format = DkImageFormat_RGBA8_Unorm;
    job.crop = o2n_up_window_rect(w->from.part, w->from.h, g_up.flip_window);
    /* A single pass would read the image it draws into, so it reads a copy. With
       more the first one's result is in an image between them, which is FSR 1's
       own where that does not run. */
    if (fsr1) {
        job.fsr = g_up.fsr.image;
        job.fx = fxaa ? &g_up.fx.image[0] : NULL;
    } else {
        *(fxaa ? &job.fx : &job.copy) = &g_up.fsr.image[FSR_COLOR];
    }
    up_run(&job, f);
    if (g_up.jobs == 1) {
        O2N_INFO("NVN: upscale: %s takes the scene, %ux%u at %u,%u, to the %ux%u the game wants, "
                 "on a queue for that alone (its commands take up to %u of %u bytes)",
                 up_label(), job.crop.w, job.crop.h, job.crop.x, job.crop.y, to->w, to->h,
                 g_up.cmd_most, CMD_BYTES);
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

/* Whether a DLSS work makes a picture larger. At the input's own size there is
   only FXAA to do. */
static bool dlss_scales(const NvnUpWork *w)
{
    return w->from.part.w != w->to.part.w || w->from.part.h != w->to.part.h;
}

bool o2n_up_dlss_ready(const NvnUpWork *w)
{
    const NvnUpPicture *const from = &w->from, *const to = &w->to;
    const bool asked = w->mode < O2N_UP_COUNT && (w->mode != O2N_UP_NONE || w->fxaa);
    if (!asked || !up_possible("the DLSS stand-in copies with a filter as before")) {
        return false;
    }
    const Colour colour = colour_of(from->format);
    if (colour == COLOUR_OTHER || colour_of(to->format) != colour) {
        static bool told;
        if (first_time(&told)) {
            O2N_INFO("NVN: upscale: the passes do not take a DLSS evaluation from format 0x%x to "
                     "0x%x (only RGBA8 to RGBA8, and RGBA16F or RG11B10F to either); the filtered "
                     "copy stays for it",
                     from->format, to->format);
        }
        return false;
    }
    const bool is_float = colour == COLOUR_FLOAT;
    if (!up_ready_for(w) || (is_float && !float_works(w->mode, w->fxaa))) {
        return false;
    }
    /* The images between the passes, as far as there are several. */
    if (w->mode == O2N_UP_FSR1 && !dlss_images(to->w, to->h)) {
        return false;
    }
    return !w->fxaa || !dlss_scales(w) || fx_image(from->w, from->h, is_float);
}

/* What the game gave DLSS, onto where its output goes. */
bool o2n_up_dlss(const NvnUpWork *w, NvnUpFences *f)
{
    const NvnUpPicture *const from = &w->from, *const to = &w->to;
    const O2nUpRect crop = from->part, dst = to->part;
    const bool is_float = colour_of(from->format) == COLOUR_FLOAT, scales = dlss_scales(w);
    if (!up_is(w) || (is_float && !g_up.hdr_ok) || !part_ok(from) || !part_ok(to) ||
        crop.w > dst.w || crop.h > dst.h || (!scales && !w->fxaa)) {
        return false;
    }
    /* The images between the passes, as o2n_up_dlss_ready made them. */
    const bool fsr1 = scales && w->mode == O2N_UP_FSR1, fx = scales && w->fxaa;
    if ((fsr1 && !images_hold(&g_up.dlss, dst.w, dst.h)) ||
        (fx && !fx_holds(is_float, crop.w, crop.h))) {
        return false;
    }
    DkImageView in, out;
    Job job = work_job(w, &in, &out);
    if (!is_float) {
        in.format = out.format = DkImageFormat_RGBA8_Unorm;
    }
    job.tone_map = is_float;
    job.fxaa_only = !scales;
    job.fx = fx ? &g_up.fx.image[0] : NULL;
    job.fsr = fsr1 ? g_up.dlss.image : NULL;
    up_run(&job, f);

    /* A line for each new kind of evaluation, up to 16. */
    static uint32_t lines, last;
    uint32_t kind = crop.w << 16 ^ crop.h ^ dst.w << 8 ^ from->format << 24;
    if ((g_up.jobs == 1 || kind != last) && lines < 16) {
        lines++;
        last = kind;
        O2N_INFO("NVN: upscale: %s does the work of DLSS here: %ux%u of a %ux%u texture in format "
                 "0x%x to %ux%u of %ux%u in format 0x%x, on a queue for that alone%s",
                 scales ? up_label() : "FXAA", crop.w, crop.h, from->w, from->h, from->format,
                 dst.w, dst.h, to->w, to->h, to->format, is_float ? " through the tone map" : "");
    }
    return true;
}
