/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stddef.h>
#include <stdint.h>

#define NVN_MAGIC(a, b, c, d) \
    ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

#define NVN_POOL_CPU_NO_ACCESS 0x1u
#define NVN_POOL_CPU_UNCACHED 0x2u
#define NVN_POOL_CPU_CACHED 0x4u
#define NVN_POOL_GPU_NO_ACCESS 0x8u
#define NVN_POOL_GPU_UNCACHED 0x10u
#define NVN_POOL_GPU_CACHED 0x20u
#define NVN_POOL_SHADER_CODE 0x40u
#define NVN_POOL_COMPRESSIBLE 0x80u
#define NVN_POOL_PHYSICAL 0x100u
#define NVN_POOL_VIRTUAL 0x200u

#define NVN_TEX_DISPLAY 0x1u
#define NVN_TEX_VIDEO_DECODE 0x2u
#define NVN_TEX_IMAGE 0x4u
#define NVN_TEX_COMPRESSIBLE 0x8u
#define NVN_TEX_LINEAR 0x10u
#define NVN_TEX_SPARSE 0x20u
#define NVN_TEX_LINEAR_RENDER_TARGET 0x40u
#define NVN_TEX_MINIMAL_LAYOUT 0x200u

#define NVN_BARRIER_ORDER_PRIMITIVES 0x1u
#define NVN_BARRIER_ORDER_FRAGMENTS 0x2u
#define NVN_BARRIER_ORDER_FRAGMENTS_TILED 0x4u
#define NVN_BARRIER_ORDER_INDIRECT_DATA 0x8u
#define NVN_BARRIER_INVALIDATE_TEXTURE 0x10u
#define NVN_BARRIER_INVALIDATE_SHADER 0x20u
#define NVN_BARRIER_INVALIDATE_TEXTURE_DESCRIPTOR 0x40u
#define NVN_BARRIER_INVALIDATE_ZCULL 0x80u
#define NVN_BARRIER_INVALIDATE_L2_CACHE 0x100u

#define NVN_COPY_LINEAR_FILTER 0x1u
#define NVN_COPY_ENGINE_2D 0x2u
#define NVN_COPY_MIRROR_X 0x4u
#define NVN_COPY_MIRROR_Y 0x8u
#define NVN_COPY_MIRROR_Z 0x10u

#define NVN_VIEW_LEVELS 0x01u
#define NVN_VIEW_LAYERS 0x02u
#define NVN_VIEW_FORMAT 0x04u
#define NVN_VIEW_TARGET 0x08u
#define NVN_VIEW_SWIZZLE 0x10u
#define NVN_VIEW_DSMODE 0x20u

#define NVN_WINDOW_TEXTURES 4

#define NVN_BLEND_TARGET_MASK 0x7u
#define NVN_BLEND_ADV_SHIFT 8
#define NVN_BLEND_OVERLAP_SHIFT 16
#define NVN_BLEND_PREMUL_BIT (1u << 18)
#define NVN_BLEND_NORMDST_BIT (1u << 19)

#define NVN_MS_COV2COLOR_ON 0x80u
#define NVN_MS_LOCATIONS 0x1u
#define NVN_MS_LOCATIONS_GRID 0x2u
#define NVN_MS_TRUNCATION 0x4u

#define NVN_DEV_MAGIC NVN_MAGIC('O', 'D', 'E', 'V')
#define NVN_QUEUE_MAGIC NVN_MAGIC('O', 'Q', 'U', 'E')
#define NVN_POOL_MAGIC NVN_MAGIC('O', 'P', 'O', 'L')
#define NVN_BUF_MAGIC NVN_MAGIC('O', 'B', 'U', 'F')
#define NVN_DPOOL_MAGIC NVN_MAGIC('O', 'D', 'P', 'L')
#define NVN_TEX_MAGIC NVN_MAGIC('O', 'T', 'E', 'X')
#define NVN_SAMPLER_MAGIC NVN_MAGIC('O', 'S', 'M', 'P')
#define NVN_PROG_MAGIC NVN_MAGIC('O', 'P', 'R', 'G')
#define NVN_SYNC_MAGIC NVN_MAGIC('O', 'S', 'Y', 'N')
#define NVN_EVENT_MAGIC NVN_MAGIC('O', 'E', 'V', 'T')
#define NVN_WIN_MAGIC NVN_MAGIC('O', 'W', 'I', 'N')

enum {
    NVN_ORIGIN_LOWER_LEFT = 0,
    NVN_ORIGIN_UPPER_LEFT = 1
};

enum {
    NVN_DEPTH_NEAR_IS_MINUS_W = 0,
    NVN_DEPTH_NEAR_IS_ZERO = 1
};

enum {
    NVN_STAGE_VERTEX = 0,
    NVN_STAGE_FRAGMENT = 1,
    NVN_STAGE_GEOMETRY = 2,
    NVN_STAGE_TESS_CONTROL = 3,
    NVN_STAGE_TESS_EVALUATION = 4,
    NVN_STAGE_COMPUTE = 5,
    NVN_STAGES = 6
};

enum {
    NVN_SYNC_ALREADY_SIGNALED = 0,
    NVN_SYNC_CONDITION_SATISFIED = 1,
    NVN_SYNC_TIMEOUT_EXPIRED = 2,
    NVN_SYNC_FAILED = 3
};

enum {
    NVN_TARGET_1D = 0,
    NVN_TARGET_2D = 1,
    NVN_TARGET_3D = 2,
    NVN_TARGET_1D_ARRAY = 3,
    NVN_TARGET_2D_ARRAY = 4,
    NVN_TARGET_2D_MULTISAMPLE = 5,
    NVN_TARGET_2D_MULTISAMPLE_ARRAY = 6,
    NVN_TARGET_RECTANGLE = 7,
    NVN_TARGET_CUBEMAP = 8,
    NVN_TARGET_CUBEMAP_ARRAY = 9,
    NVN_TARGET_BUFFER = 10
};

enum {
    NVN_WINDOW_ACQUIRE_SUCCESS = 0,
    NVN_WINDOW_ACQUIRE_ERROR = 1
};

enum {
    NVN_FORMAT_NONE = 0x0,
    NVN_FORMAT_RGBA8 = 0x25,
    NVN_FORMAT_RGBA8_SRGB = 0x38,
    NVN_FORMAT_BGRA8 = 0x9A,
    NVN_FORMAT_COUNT = 0x9D
};

typedef struct {
    uint64_t data;
    const void *control;
} NvnShaderData;

typedef struct {
    NvnShaderData sd;
    const uint64_t *ext;
} NvnShaderDataExt;
_Static_assert(sizeof(NvnShaderDataExt) == 24, "NvnShaderDataExt");

typedef struct {
    int32_t x, y, z, width, height, depth;
} NvnCopyRegion;

typedef struct {
    uint32_t flags;
} NvnDevBuilder;
_Static_assert(sizeof(NvnDevBuilder) <= 4, "NvnDevBuilder");

typedef struct {
    uint32_t magic;
    uint32_t flags;
    uint32_t origin;
    uint32_t depth;
    uint64_t reserved[2];
} NvnDev;
_Static_assert(sizeof(NvnDev) <= 32, "NvnDev");

typedef struct {
    void *dev;
    uint32_t flags;
    uint32_t cmd_size, comp_size, ctl_size, flush;
    int32_t priority;
    void *primary;
    void *mem;
    uint32_t mem_size;
    uint32_t rt_size;
} NvnQueueBuilder;
_Static_assert(sizeof(NvnQueueBuilder) <= 56, "NvnQueueBuilder");

typedef struct {
    uint32_t magic;
    uint32_t slot;
    void *dev;
    uint64_t submits;
} NvnQueue;
_Static_assert(sizeof(NvnQueue) <= 40, "NvnQueue");

typedef struct {
    void *dev;
    void *mem;
    uint64_t size;
    uint32_t flags;
} NvnPoolBuilder;
_Static_assert(sizeof(NvnPoolBuilder) <= 32, "NvnPoolBuilder");

typedef struct {
    uint32_t magic;
    uint32_t flags;
    uint8_t *mem;
    uint64_t size;
    uint32_t slot;
    uint32_t reserved;
} NvnPool;
_Static_assert(sizeof(NvnPool) <= 40, "NvnPool");

typedef struct {
    const NvnPool *phys;
    int64_t poff;
    int64_t voff;
    uint64_t size;
    int32_t storage_class;
    int32_t reserved;
} NvnMapRequest;
_Static_assert(sizeof(NvnMapRequest) == 0x28, "NvnMapRequest");

typedef struct {
    void *dev;
    const NvnPool *pool;
    int64_t off;
    uint64_t size;
} NvnBufBuilder;
_Static_assert(sizeof(NvnBufBuilder) <= 32, "NvnBufBuilder");

typedef struct {
    uint32_t magic;
    uint32_t reserved0;
    const NvnPool *pool;
    uint8_t reserved[8];
    int64_t off;
    uint64_t size;
} NvnBuf;
_Static_assert(offsetof(NvnBuf, off) == 0x18 && offsetof(NvnBuf, size) == 0x20, "NvnBuf layout");
_Static_assert(sizeof(NvnBuf) <= 40, "NvnBuf");

typedef struct {
    const NvnPool *pool;
    int64_t off;
    int32_t n;
    uint32_t magic;
} NvnDescPool;
_Static_assert(sizeof(NvnDescPool) <= 24, "NvnDescPool");

typedef struct {
    void *dev;
    uint32_t flags, target, format;
    int32_t width, height, depth, levels, samples;
    const NvnPool *pool;
    int64_t off;
    int64_t stride;
    uint8_t layout[8];
    uint8_t has_layout;
    uint8_t swizzle[4];
    uint8_t has_swizzle;
    uint8_t dsmode;
    uint8_t reserved;
    const void *pkg_data;
    uint32_t gl_name;
    uint32_t reserved2;
} NvnTexBuilder;
_Static_assert(sizeof(NvnTexBuilder) <= 96, "NvnTexBuilder");

typedef struct {
    uint32_t magic;
    uint32_t slot;
    uint32_t flags, target, format;
    int32_t width, height, depth, levels, samples;
    const NvnPool *pool;
    int64_t off;
    int64_t stride;
    uint64_t storage_size;
    uint64_t gpu;
    uint8_t layout[2];
    uint8_t has_layout;
    uint8_t swizzle[4];
    uint8_t has_swizzle;
    uint8_t dsmode;
    uint8_t cut;
    uint16_t full_w, full_h;
    uint8_t reserved2[2];
} NvnTex;
_Static_assert(sizeof(NvnTex) <= 0x80, "NvnTex");

typedef struct {
    uint8_t set;
    uint8_t target;
    uint8_t base_level;
    uint8_t nlevels;
    uint16_t format;
    uint16_t min_layer;
    uint16_t nlayers;
    uint8_t swizzle[4];
    uint8_t dsmode;
    uint8_t reserved;
} NvnView;
_Static_assert(sizeof(NvnView) <= 16, "NvnView");

typedef struct {
    uint8_t min_filter, mag_filter, wrap_s, wrap_t, wrap_r, compare_mode, compare_func, reduction;
    float lod_min, lod_max, lod_bias, aniso;
    float border[4];
} NvnSamplerParams;
_Static_assert(sizeof(NvnSamplerParams) == 40, "NvnSamplerParams");

typedef struct {
    void *dev;
    NvnSamplerParams p;
} NvnSamplerBuilder;
_Static_assert(sizeof(NvnSamplerBuilder) <= 48, "NvnSamplerBuilder");

typedef struct {
    uint32_t magic;
    uint32_t zero;
    NvnSamplerParams p;
} NvnSampler;
_Static_assert(offsetof(NvnSampler, p) == 8 && sizeof(NvnSampler) <= 48, "NvnSampler");

typedef struct {
    uint32_t magic;
    uint32_t slot;
    uint32_t nstage;
    uint32_t reserved;
} NvnProg;
_Static_assert(sizeof(NvnProg) <= 112, "NvnProg");

typedef struct {
    uint32_t magic;
    uint32_t slot;
    uint64_t reserved;
} NvnSync;
_Static_assert(sizeof(NvnSync) <= 16, "NvnSync");

typedef struct {
    const NvnPool *pool;
    int64_t off;
} NvnEventBuilder;
_Static_assert(sizeof(NvnEventBuilder) <= 16, "NvnEventBuilder");

typedef struct {
    uint32_t magic;
    uint32_t reserved;
    const NvnPool *pool;
    int64_t off;
} NvnEvent;
_Static_assert(sizeof(NvnEvent) <= 24, "NvnEvent");

typedef struct {
    void *dev;
    void *native;
    int32_t ntex, interval;
    const NvnTex *tex[NVN_WINDOW_TEXTURES];
    int32_t nactive;
    int32_t color_space;
} NvnWinBuilder;
_Static_assert(sizeof(NvnWinBuilder) <= 64, "NvnWinBuilder");

typedef struct {
    uint32_t magic;
    uint32_t slot;
    int32_t ntex, interval;
    int32_t crop[4];
    uint64_t presents;
    void *native;
    int32_t nactive;
    uint32_t reserved;
} NvnWin;
_Static_assert(sizeof(NvnWin) <= 168, "NvnWin");

typedef struct {
    uint32_t words[1];
} NvnColorState;
_Static_assert(sizeof(NvnColorState) <= 4, "NvnColorState");

typedef struct {
    uint32_t masks;
} NvnChannelMaskState;
_Static_assert(sizeof(NvnChannelMaskState) <= 4, "NvnChannelMaskState");

typedef struct {
    uint32_t target;
    uint32_t state;
} NvnBlendState;
_Static_assert(sizeof(NvnBlendState) <= 8, "NvnBlendState");

typedef struct {
    uint32_t words[2];
} NvnDepthStencilState;
_Static_assert(sizeof(NvnDepthStencilState) <= 8, "NvnDepthStencilState");

typedef struct {
    uint32_t words[1];
} NvnPolygonState;
_Static_assert(sizeof(NvnPolygonState) <= 4, "NvnPolygonState");

typedef struct {
    uint8_t enable, samples, alpha_to_coverage, a2c_dither,
            raster_samples, coverage_modulation, coverage_to_color, flags;
} NvnMultisampleState;
_Static_assert(sizeof(NvnMultisampleState) <= 10, "NvnMultisampleState");

typedef struct {
    uint32_t words[1];
} NvnVertexAttribState;
_Static_assert(sizeof(NvnVertexAttribState) <= 4, "NvnVertexAttribState");

typedef struct {
    uint32_t stride, divisor;
} NvnVertexStreamState;
_Static_assert(sizeof(NvnVertexStreamState) <= 8, "NvnVertexStreamState");
