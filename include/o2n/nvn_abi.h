/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The binary interface of NVN as far as the runtime deals with it: the values
 * a game passes in, the structures it fills, and our layout of the objects it
 * allocates. NVN2 uses the same values for the calls both have.
 *
 * Object storage belongs to the game, sized by the game's SDK. We do not know
 * that size for every type, and writing beyond it damages whatever follows.
 * The size checks below use sizes measured in a game's SDK; a few are smaller
 * than the earliest NVN headers said. State with no room in an object lives in
 * a table of the runtime (nvn_priv.h), and the object stores its slot there,
 * counted from 1. A game may copy an object, so the runtime never holds a
 * pointer to one. */

#pragma once

#include <stddef.h>
#include <stdint.h>

/* An initialized object starts with four letters that name its type. */
#define NVN_MAGIC(a, b, c, d) \
    ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

/* ======== device ======== */

#define NVN_DEV_MAGIC NVN_MAGIC('O', 'D', 'E', 'V')

/* clip space conventions, chosen on the device */
enum { NVN_ORIGIN_LOWER_LEFT, NVN_ORIGIN_UPPER_LEFT };
enum { NVN_DEPTH_NEAR_IS_MINUS_W, NVN_DEPTH_NEAR_IS_ZERO };

typedef struct {
    uint32_t flags;                /* as the game set them */
} NvnDevBuilder;
_Static_assert(sizeof(NvnDevBuilder) <= 4, "NvnDevBuilder");

typedef struct {
    uint32_t magic;                /* NVN_DEV_MAGIC */
    uint32_t flags;                /* from the builder */
    uint32_t origin;               /* NVN_ORIGIN_* */
    uint32_t depth;                /* NVN_DEPTH_* */
    uint64_t reserved[2];          /* unused */
} NvnDev;
_Static_assert(sizeof(NvnDev) <= 32, "NvnDev");

/* ======== queue ======== */

#define NVN_QUEUE_MAGIC NVN_MAGIC('O', 'Q', 'U', 'E')

typedef struct {
    void *dev;                     /* the NvnDev */
    uint32_t flags;                /* queue flags */
    uint32_t cmd_size, comp_size, ctl_size, flush; /* memory sizes */
    int32_t priority;              /* of the queue */
    void *primary;                 /* another queue, if one was set */
    void *mem;                     /* memory the game gave the queue */
    uint32_t mem_size;             /* its size */
    uint32_t rt_size;              /* a further size the game sets */
} NvnQueueBuilder;
_Static_assert(sizeof(NvnQueueBuilder) <= 56, "NvnQueueBuilder");

typedef struct {
    uint32_t magic;                /* NVN_QUEUE_MAGIC */
    uint32_t slot;                 /* in the queue table */
    void *dev;                     /* the device it was made on */
    uint64_t submits;              /* calls that submitted work */
} NvnQueue;
_Static_assert(sizeof(NvnQueue) <= 40, "NvnQueue");

/* ======== memory pools and mappings ======== */

#define NVN_POOL_MAGIC NVN_MAGIC('O', 'P', 'O', 'L')

/* NVNmemoryPoolFlags */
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

typedef struct {
    void *dev;                     /* the NvnDev */
    void *mem;                     /* storage from the game */
    uint64_t size;                 /* of that storage */
    uint32_t flags;                /* NVN_POOL_* */
} NvnPoolBuilder;
_Static_assert(sizeof(NvnPoolBuilder) <= 32, "NvnPoolBuilder");

typedef struct {
    uint32_t magic;                /* NVN_POOL_MAGIC */
    uint32_t flags;                /* NVN_POOL_* */
    uint8_t *mem;                  /* the storage, seen by the CPU */
    uint64_t size;                 /* in bytes */
    uint32_t slot;                 /* in the pool table */
    uint32_t reserved;             /* unused */
} NvnPool;
_Static_assert(sizeof(NvnPool) <= 40, "NvnPool");

/* NVNmappingRequest, laid out by the game: map size bytes from offset poff of
   the physical pool phys to offset voff of a virtual pool. phys NULL: that
   range becomes unmapped. */
typedef struct {
    const NvnPool *phys;           /* source */
    int64_t poff;                  /* offset in the source */
    int64_t voff;                  /* offset in the virtual pool */
    uint64_t size;                 /* bytes */
    int32_t storage_class;         /* kind of storage */
    int32_t reserved;              /* padding */
} NvnMapRequest;
_Static_assert(sizeof(NvnMapRequest) == 0x28, "NvnMapRequest");

/* ======== buffers ======== */

#define NVN_BUF_MAGIC NVN_MAGIC('O', 'B', 'U', 'F')

typedef struct {
    void *dev;                     /* the NvnDev */
    const NvnPool *pool;           /* where the buffer lies */
    int64_t off;                   /* and from where in it */
    uint64_t size;                 /* bytes */
} NvnBufBuilder;
_Static_assert(sizeof(NvnBufBuilder) <= 32, "NvnBufBuilder");

/* off and size sit where NVN keeps them, because engines move an initialized
   buffer by storing new values there (their ring allocators do that). */
typedef struct {
    uint32_t magic;                /* NVN_BUF_MAGIC */
    uint32_t reserved0;            /* unused */
    const NvnPool *pool;           /* from the builder */
    uint8_t reserved[8];           /* keeps off at 0x18 */
    int64_t off;                   /* offset in the pool */
    uint64_t size;                 /* bytes */
} NvnBuf;
_Static_assert(offsetof(NvnBuf, off) == 0x18 && offsetof(NvnBuf, size) == 0x20, "NvnBuf layout");
_Static_assert(sizeof(NvnBuf) <= 40, "NvnBuf");

/* ======== textures, views and samplers ======== */

#define NVN_DPOOL_MAGIC NVN_MAGIC('O', 'D', 'P', 'L')
#define NVN_TEX_MAGIC NVN_MAGIC('O', 'T', 'E', 'X')
#define NVN_SAMPLER_MAGIC NVN_MAGIC('O', 'S', 'M', 'P')

/* NVNtextureFlags */
#define NVN_TEX_DISPLAY 0x1u
#define NVN_TEX_VIDEO_DECODE 0x2u
#define NVN_TEX_IMAGE 0x4u
#define NVN_TEX_COMPRESSIBLE 0x8u
#define NVN_TEX_LINEAR 0x10u
#define NVN_TEX_SPARSE 0x20u
#define NVN_TEX_LINEAR_RENDER_TARGET 0x40u
#define NVN_TEX_MINIMAL_LAYOUT 0x200u

/* texture targets */
enum {
    NVN_TARGET_1D,                 /* line */
    NVN_TARGET_2D,                 /* picture */
    NVN_TARGET_3D,                 /* volume */
    NVN_TARGET_1D_ARRAY,           /* lines in layers */
    NVN_TARGET_2D_ARRAY,           /* pictures in layers */
    NVN_TARGET_2D_MULTISAMPLE,     /* several samples a texel */
    NVN_TARGET_2D_MULTISAMPLE_ARRAY, /* the same in layers */
    NVN_TARGET_RECTANGLE,          /* unnormalized coordinates */
    NVN_TARGET_CUBEMAP,            /* six faces */
    NVN_TARGET_CUBEMAP_ARRAY,      /* sets of six faces */
    NVN_TARGET_BUFFER              /* texels of a buffer */
};

/* The NVNformat values the code names; nvn_fmt.c lists all of them. */
enum {
    NVN_FORMAT_NONE = 0x0,
    NVN_FORMAT_RGBA8 = 0x25,
    NVN_FORMAT_RGBA8_SRGB = 0x38,
    NVN_FORMAT_BGRA8 = 0x9A,
    NVN_FORMAT_COUNT = 0x9D        /* one past the last */
};

/* A texture or sampler pool: n descriptors inside a memory pool. */
typedef struct {
    const NvnPool *pool;           /* the memory pool */
    int64_t off;                   /* offset of the first descriptor */
    int32_t n;                     /* descriptors */
    uint32_t magic;                /* NVN_DPOOL_MAGIC */
} NvnDescPool;
_Static_assert(sizeof(NvnDescPool) <= 24, "NvnDescPool");

typedef struct {
    void *dev;                     /* the NvnDev */
    uint32_t flags, target, format; /* NVN_TEX_*, NVN_TARGET_*, format */
    int32_t width, height, depth, levels, samples; /* shape */
    const NvnPool *pool;           /* storage */
    int64_t off;                   /* offset in it */
    int64_t stride;                /* row pitch of linear textures */
    uint8_t layout[8];             /* layout of a packaged texture */
    uint8_t has_layout;            /* layout[] was set */
    uint8_t swizzle[4];            /* channel order */
    uint8_t has_swizzle;           /* swizzle[] was set */
    uint8_t dsmode;                /* depth or stencil reads */
    uint8_t reserved;              /* padding */
    const void *pkg_data;          /* packaged contents */
    uint32_t gl_name;              /* kept for the getter alone */
    uint32_t reserved2;            /* padding */
} NvnTexBuilder;
_Static_assert(sizeof(NvnTexBuilder) <= 96, "NvnTexBuilder");

/* Newer SDKs allow 0x80 bytes. The deko3d image itself is in NvnTexHost. */
typedef struct {
    uint32_t magic;                /* NVN_TEX_MAGIC */
    uint32_t slot;                 /* in the texture table */
    uint32_t flags, target, format; /* from the builder */
    int32_t width, height, depth, levels, samples; /* shape */
    const NvnPool *pool;           /* storage */
    int64_t off;                   /* offset in it */
    int64_t stride;                /* row pitch of linear textures */
    uint64_t storage_size;         /* bytes taken */
    uint64_t gpu;                  /* GPU address of the storage, 0 if none */
    uint8_t layout[2];             /* packaged layout, what is kept */
    uint8_t has_layout;            /* layout[] was set */
    uint8_t swizzle[4];            /* channel order */
    uint8_t has_swizzle;           /* swizzle[] was set */
    uint8_t dsmode;                /* depth or stencil reads */
    uint8_t cut;                   /* levels of the game's skipped by texture_size */
    uint16_t full_w, full_h;       /* size before it was remade smaller, or 0 */
    uint8_t reserved2[2];          /* padding */
} NvnTex;
_Static_assert(sizeof(NvnTex) <= 0x80, "NvnTex");

/* which fields of a view the game has set (NvnView.set) */
#define NVN_VIEW_LEVELS 0x01u
#define NVN_VIEW_LAYERS 0x02u
#define NVN_VIEW_FORMAT 0x04u
#define NVN_VIEW_TARGET 0x08u
#define NVN_VIEW_SWIZZLE 0x10u
#define NVN_VIEW_DSMODE 0x20u

/* Newer SDKs allow 16 bytes, and a game keeps one in such a stack slot. */
typedef struct {
    uint8_t set;                   /* NVN_VIEW_* */
    uint8_t target;                /* NVN_TARGET_* */
    uint8_t base_level;            /* first mip level */
    uint8_t nlevels;               /* how many */
    uint16_t format;               /* NVN_FORMAT_* */
    uint16_t min_layer;            /* first layer */
    uint16_t nlayers;              /* how many */
    uint8_t swizzle[4];            /* channel order */
    uint8_t dsmode;                /* depth or stencil reads */
    uint8_t reserved;              /* padding */
} NvnView;
_Static_assert(sizeof(NvnView) <= 16, "NvnView");

typedef struct {
    uint8_t min_filter, mag_filter, wrap_s, wrap_t, wrap_r, compare_mode, compare_func, reduction;
    float lod_min, lod_max, lod_bias, aniso; /* level of detail, anisotropy */
    float border[4];               /* colour outside */
} NvnSamplerParams;
_Static_assert(sizeof(NvnSamplerParams) == 40, "NvnSamplerParams");

typedef struct {
    void *dev;                     /* the NvnDev */
    NvnSamplerParams p;            /* the state so far */
} NvnSamplerBuilder;
_Static_assert(sizeof(NvnSamplerBuilder) <= 48, "NvnSamplerBuilder");

/* Games compare two samplers byte by byte from offset 8, so every piece of
   state has to be in the object. */
typedef struct {
    uint32_t magic;                /* NVN_SAMPLER_MAGIC */
    uint32_t zero;                 /* always 0 */
    NvnSamplerParams p;            /* all of the state */
} NvnSampler;
_Static_assert(offsetof(NvnSampler, p) == 8 && sizeof(NvnSampler) <= 48, "NvnSampler");

/* ======== shaders and programs ======== */

#define NVN_PROG_MAGIC NVN_MAGIC('O', 'P', 'R', 'G')

/* shader stages */
enum {
    NVN_STAGE_VERTEX,
    NVN_STAGE_FRAGMENT,
    NVN_STAGE_GEOMETRY,
    NVN_STAGE_TESS_CONTROL,
    NVN_STAGE_TESS_EVALUATION,
    NVN_STAGE_COMPUTE,
    NVN_STAGES                     /* count */
};

/* One stage as the game hands it over. */
typedef struct {
    uint64_t data;                 /* code, a GPU address */
    const void *control;           /* control section, for the CPU */
} NvnShaderData;

/* NVN2 nvnProgramSetShadersExt: ext may be NULL, else 24 bytes per stage that
   the Switch 2 driver copies into the program. Their meaning is unknown. */
typedef struct {
    NvnShaderData sd;              /* as above */
    const uint64_t *ext;           /* the extra bytes */
} NvnShaderDataExt;
_Static_assert(sizeof(NvnShaderDataExt) == 24, "NvnShaderDataExt");

typedef struct {
    uint32_t magic;                /* NVN_PROG_MAGIC */
    uint32_t slot;                 /* in the program table */
    uint32_t nstage;               /* stages set */
    uint32_t reserved;             /* unused */
} NvnProg;
_Static_assert(sizeof(NvnProg) <= 112, "NvnProg");

/* ======== syncs and events ======== */

#define NVN_SYNC_MAGIC NVN_MAGIC('O', 'S', 'Y', 'N')
#define NVN_EVENT_MAGIC NVN_MAGIC('O', 'E', 'V', 'T')

/* result of waiting for a sync */
enum {
    NVN_SYNC_ALREADY_SIGNALED,
    NVN_SYNC_CONDITION_SATISFIED,
    NVN_SYNC_TIMEOUT_EXPIRED,
    NVN_SYNC_FAILED
};

typedef struct {
    uint32_t magic;                /* NVN_SYNC_MAGIC */
    uint32_t slot;                 /* in the sync table */
    uint64_t reserved;             /* unused */
} NvnSync;
_Static_assert(sizeof(NvnSync) <= 16, "NvnSync");

/* An event's value is one 32-bit word inside a memory pool. */
typedef struct {
    const NvnPool *pool;           /* holds the word */
    int64_t off;                   /* at this offset */
} NvnEventBuilder;
_Static_assert(sizeof(NvnEventBuilder) <= 16, "NvnEventBuilder");

typedef struct {
    uint32_t magic;                /* NVN_EVENT_MAGIC */
    uint32_t reserved;             /* unused */
    const NvnPool *pool;           /* from the builder */
    int64_t off;                   /* from the builder */
} NvnEvent;
_Static_assert(sizeof(NvnEvent) <= 24, "NvnEvent");

/* ======== window ======== */

#define NVN_WIN_MAGIC NVN_MAGIC('O', 'W', 'I', 'N')
#define NVN_WINDOW_TEXTURES 4

/* result of acquiring an image */
enum { NVN_WINDOW_ACQUIRE_SUCCESS, NVN_WINDOW_ACQUIRE_ERROR };

typedef struct {
    void *dev;                     /* the NvnDev */
    void *native;                  /* the game's native window */
    int32_t ntex, interval;        /* images given, present interval */
    const NvnTex *tex[NVN_WINDOW_TEXTURES]; /* the images */
    int32_t nactive;               /* images in use */
    int32_t color_space;           /* for the getter alone, output is SDR */
} NvnWinBuilder;
_Static_assert(sizeof(NvnWinBuilder) <= 64, "NvnWinBuilder");

typedef struct {
    uint32_t magic;                /* NVN_WIN_MAGIC */
    uint32_t slot;                 /* in the window table */
    int32_t ntex, interval;        /* from the builder */
    int32_t crop[4];               /* part of the image shown */
    uint64_t presents;             /* presents so far */
    void *native;                  /* from the builder */
    int32_t nactive;               /* images in use */
    uint32_t reserved;             /* unused */
} NvnWin;
_Static_assert(sizeof(NvnWin) <= 168, "NvnWin");

/* ======== commands ======== */

/* A box of texels for copy calls. */
typedef struct {
    int32_t x, y, z, width, height, depth;
} NvnCopyRegion;

/* NVNcopyFlags */
#define NVN_COPY_LINEAR_FILTER 0x1u
#define NVN_COPY_ENGINE_2D 0x2u
#define NVN_COPY_MIRROR_X 0x4u
#define NVN_COPY_MIRROR_Y 0x8u
#define NVN_COPY_MIRROR_Z 0x10u

/* nvnCommandBufferBarrier bits. Only bit 8 touches the L2 cache: for it the
   Switch 1 driver sends SetReference and L2SysmemInvalidate, preceded by
   L2FlushDirty when its device has a certain flag set. deko3d sends both with
   DkInvalidateFlags_L2Cache. */
#define NVN_BARRIER_ORDER_PRIMITIVES 0x1u
#define NVN_BARRIER_ORDER_FRAGMENTS 0x2u
#define NVN_BARRIER_ORDER_FRAGMENTS_TILED 0x4u
#define NVN_BARRIER_ORDER_INDIRECT_DATA 0x8u
#define NVN_BARRIER_INVALIDATE_TEXTURE 0x10u
#define NVN_BARRIER_INVALIDATE_SHADER 0x20u
#define NVN_BARRIER_INVALIDATE_TEXTURE_DESCRIPTOR 0x40u
#define NVN_BARRIER_INVALIDATE_ZCULL 0x80u
#define NVN_BARRIER_INVALIDATE_L2_CACHE 0x100u

/* ======== state objects ======== */

/* Filled by src/common/nvn_state.c. Where deko3d's own struct for a state fits
   (DkColorState, DkColorWriteState, DkBlendState, DkDepthStencilState,
   DkVtxAttribState, DkVtxBufferState) the object has those bytes, so replay
   copies them; the remaining layouts are described at each type. */
typedef struct {
    uint32_t words[1];             /* DkColorState */
} NvnColorState;
_Static_assert(sizeof(NvnColorState) <= 4, "NvnColorState");

typedef struct {
    uint32_t masks;                /* write masks of the targets */
} NvnChannelMaskState;
_Static_assert(sizeof(NvnChannelMaskState) <= 4, "NvnChannelMaskState");

/* target: bits 0-2 the colour target, the only part replay reads. Bits 8-15
   hold the advanced blend mode (deko3d has none), 16-17 its overlap, 18 source
   premultiplied, 19 destination normalized. */
typedef struct {
    uint32_t target;               /* as above */
    uint32_t state;                /* DkBlendState */
} NvnBlendState;
_Static_assert(sizeof(NvnBlendState) <= 8, "NvnBlendState");

typedef struct {
    uint32_t words[2];             /* DkDepthStencilState */
} NvnDepthStencilState;
_Static_assert(sizeof(NvnDepthStencilState) <= 8, "NvnDepthStencilState");

/* The Switch 2 driver's bit layout: 0-1 cull face, 2 front face, 3-4 polygon
   mode (3 fills rectangles), 15-18 which polygon offsets are on. */
typedef struct {
    uint32_t words[1];
} NvnPolygonState;
_Static_assert(sizeof(NvnPolygonState) <= 4, "NvnPolygonState");

#define NVN_MS_COV2COLOR_ON 0x80u  /* in coverage_to_color */

/* coverage_to_color: bits 0-2 name the output. flags: 1 programmable sample
   locations, 2 with a grid, 4 coverage truncation. */
typedef struct {
    uint8_t enable, samples, alpha_to_coverage, a2c_dither,
            raster_samples, coverage_modulation, coverage_to_color, flags;
} NvnMultisampleState;
_Static_assert(sizeof(NvnMultisampleState) <= 10, "NvnMultisampleState");

typedef struct {
    uint32_t words[1];             /* DkVtxAttribState */
} NvnVertexAttribState;
_Static_assert(sizeof(NvnVertexAttribState) <= 4, "NvnVertexAttribState");

typedef struct {
    uint32_t stride, divisor;      /* DkVtxBufferState */
} NvnVertexStreamState;
_Static_assert(sizeof(NvnVertexStreamState) <= 8, "NvnVertexStreamState");
