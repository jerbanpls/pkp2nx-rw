/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What nvn.c (the game's NVN calls, on its threads), nvn_dk.c (the service
 * thread: replay and all of deko3d) and the files around them share: the
 * recorded commands, the calls to the service thread and the tables behind
 * the game's NVN objects. */

#pragma once

#include <stdint.h>
#include <stdbool.h>

#include <deko3d.h>

/* What the game's side of NVN is made of. */
#include "o2n/nvn_abi.h"
#include "o2n/nvn_cmd.h"
/* Parts these files share with others. */
#include "o2n/upscale.h"
#include "o2n/spin.h"
#include "o2n/spanset.h"
#include "o2n/pgate.h"
#include "o2n/held.h"
#include "o2n/gfx.h"

/* Object table capacities (1-based slots in game records; 0 means none). */
#define NVN_MAX_WINDOWS  2
#define NVN_MAX_QUEUES   8
#define NVN_MAX_SYNCS    4096
#define NVN_MAX_POOLS    O2N_NVN_MAX_POOLS
/* Textures and programs come in blocks, made as they are needed. */
#define NVN_TEX_BLOCK    1024
#define NVN_TEX_BLOCKS   64
#define NVN_PROG_BLOCK   1024
#define NVN_PROG_BLOCKS  32

/* Service RPC deadline and wait polling slice. */
#define NVN_RPC_MS        20000u
#define NVN_WAIT_SLICE_NS 2000000ull

/* NVN2 push constants: one group for all graphics stages and one for compute,
   each of 8 blocks. Shaders read them as constant bank 24. */
#define O2N_PUSH_BLOCK 0x100u
#define O2N_PUSH_GROUP 0x800u

/* RecCopyT2T.mark: who made the copy. */
#define REC_T2T_COPY 0u /* the game */
#define REC_T2T_DLSS 1u /* nvn.c for DLSS: an upscaler may do it instead */

/* The GPU's share of a pool is mapped in windows of 2 MiB, where something of
   the game's is used by the GPU: pools can be larger than the memory there is.

   A pool with shader code gets a made-up GPU address outside the 40 bits the
   GPU has, so it can never be taken for a real one. The game's code does not
   run, so for shaders it is only a name. But a Switch 2 game has data in such
   a pool too. That is mapped in windows as in any other, and its address is
   changed to the real one when it goes to the GPU (nvn.c data_addr). */
#define NVN_RANGE_SHIFT        21
#define NVN_SHADER_POOL_GPU(s) ((1ull << 40) + ((uint64_t)(s) << 32))
#define NVN_SHADER_POOL_LO     NVN_SHADER_POOL_GPU(1)
#define NVN_SHADER_POOL_HI     NVN_SHADER_POOL_GPU((uint64_t)NVN_MAX_POOLS + 1)
/* NC_RANGE a[4]: use a stand-in block if there is no memory; map data of a
   shader code pool. */
#define NVN_RANGE_STANDIN      1u
#define NVN_RANGE_DATA         2u

/* Pool census and registration directory sizing. */
#define NVN_CENSUS_POOLS  8
#define NVN_CENSUS_SIDES  6
#define NVN_REG_IDS       (1u << 20)
#define NVN_REG_PAGE_BITS 8u
#define NVN_REG_PAGE      (1u << NVN_REG_PAGE_BITS)
#define NVN_REG_TEX_PAGES 512u
#define NVN_REG_IMG_PAGES 128u

/* Diagnostics and shader binding limits. */
#define NVN_TOP_KINDS   64
#define NVN_TEXEL_SITES 32
#define NVN_SH_MAX_BIND 32

/* Queue replay state flags. */
#define NVN_DIRTY_GFX     1u
#define NVN_DIRTY_COMPUTE 2u
#define NVN_VSTATE_NONE   0xFFu

/* Swapchain, descriptors, async post ring, and span sentinel. */
#define NVN_SC_IMAGES_MAX       4
#define NVN_RESERVED_DESCRIPTORS 256
#define NVN_SUBMIT_UNSHOWN      0x1u
#define NVN_PRESENT_PACK(h, s)  ((uint64_t)((uint32_t)(h) & 0xFFu) | ((uint64_t)((uint32_t)(s) & 0xFFu) << 8))
#define NVN_PRESENT_HOLD(a)     ((uint32_t)((a) & 0xFFu))
#define NVN_PRESENT_STEPS(a)    ((uint32_t)(((a) >> 8) & 0xFFu))
#define NVN_FT_NUS(n, us)       ((((uint32_t)(n) > 255u ? 255u : (uint32_t)(n)) << 24) | \
                                 ((uint32_t)(us) > 0xFFFFFFu ? 0xFFFFFFu : (uint32_t)(us)))
#define NVN_TEX_CALLERS         4
#define NVN_POST_SLOTS          64u
#define NVN_POST_HANDLES        256u
#define NVN_POST_CTL            65536u
#define NVN_POST_PRESENTS_AHEAD 2u
#define NVN_SPAN_OFF_NONE       UINT32_MAX

/* Recorded command opcodes. A new one goes before OP_COUNT. */
enum {
    /* what is drawn into, and clears of it */
    OP_RENDER_TARGETS = 1, OP_VIEWPORTS, OP_DEPTH_RANGES, OP_SCISSORS,
    OP_CLEAR_COLOR, OP_CLEAR_DS,
    /* the program and what it reads */
    OP_PROGRAM, OP_UBO, OP_SSBO, OP_TEXTURE, OP_IMAGE,
    OP_VBUF, OP_VATTRIB, OP_VSTREAM,
    /* fixed function state */
    OP_BLEND, OP_COLOR, OP_CHMASK, OP_DEPTH_STENCIL, OP_POLYGON, OP_MULTISAMPLE,
    OP_TEX_POOL, OP_SAMP_POOL,
    /* draws and dispatches */
    OP_DRAW, OP_DRAW_IDX, OP_DRAW_INDIRECT, OP_DRAW_IDX_INDIRECT, OP_DISPATCH,
    /* order on the GPU, copies */
    OP_BARRIER, OP_FENCE, OP_WAIT,
    OP_COPY_BUF, OP_COPY_B2T, OP_COPY_T2T,
    /* more state */
    OP_PRIM_RESTART, OP_PATCH_SIZE, OP_POLY_OFFSET, OP_STENCIL, OP_RAST_DISCARD,
    OP_COUNTER, OP_DEPTH_BOUNDS,
    OP_UNSUPPORTED,
    OP_COPY_T2B,
    OP_STATE,
    OP_CLEAR_TEX,
    OP_DISPATCH_INDIRECT,
    OP_UPDATE_UBO,
    OP_REPORT_VALUE,
    OP_RESOLVE,
    OP_EVENT,
    OP_CLEAR_BUF,
    OP_MULTI_DRAW_COUNT,
    OP_SEP_TEXTURE,
    OP_SEP_SAMPLER,
    OP_DEFER,
    OP_PUSH_CONST,
    OP_COUNT
};

/* Unsupported command identifiers (OP_UNSUPPORTED payload words[0]). */
enum {
    U_XFB_BEGIN = 1,
    U_XFB_END,
    U_XFB_BIND,
    U_XFB_DRAW,
    U_XFB_PAUSE,
    U_XFB_RESUME,
    U_DRAW_TEXTURE,
    U_SUBROUTINES,
    U_CONDITIONAL,
    U_COUNT
};

/* Small dynamic state tags (OP_STATE payload words[0]). The values follow, one
   word each (floats as their bits), but for blend color (4), outer and inner
   tessellation levels (4, 2), the coverage table (16), the subpixel bias
   (x, y), viewport swizzles (first, n, and for each viewport a word with x, y,
   z, w in its bytes) and the render condition (NVN's mode, the address's low
   and high word). */
enum {
    ST_ALPHA_REF = 1,
    ST_BLEND_COLOR,
    ST_LINE_WIDTH,
    ST_POINT_SIZE,
    ST_SAMPLE_MASK,
    ST_CONSERVATIVE,
    ST_DILATE,
    ST_SUBPIXEL_BIAS,
    ST_DEPTH_CLAMP,
    ST_TESS_OUTER,
    ST_TESS_INNER,
    ST_COVERAGE_TABLE,
    ST_VIEWPORT_SWIZZLE,
    ST_RENDER_ENABLE,
    ST_COMPUTE_ENABLE,
    ST_COPY_ENABLE,
    ST_DISCARD_COLOR,
    ST_DISCARD_DS,
    ST_RESOLVE_DEPTH,
    ST_PROVOKING,
    ST_RENDER_COND
};

/* Frame trace service events. */
enum {
    NVN_FT_SV_ACQUIRE = 1,
    NVN_FT_SV_REPLAY  = 2,
    NVN_FT_SV_CPU     = 3,
    NVN_FT_SV_GPU     = 4,
    NVN_FT_SV_LOAD    = 5,
    NVN_FT_SV_FRAME   = 6
};

/* Graphics service RPC operation codes. */
enum {
    NC_DEVICE = 1,
    NC_POOL_BLOCK,
    NC_QUEUE_INIT,
    NC_QUEUE_FINI,
    NC_SUBMIT,
    NC_QUEUE_FENCE,
    NC_QUEUE_WAIT,
    NC_QUEUE_FINISH,
    NC_SYNC_POLL,
    NC_TEX_INIT,
    NC_TEX_FINI,
    NC_SAMPLER_DESC,
    NC_WIN_INIT,
    NC_WIN_FINI,
    NC_PRESENT,
    NC_PROG_FREE,
    NC_PROG_BLOCK,
    NC_DEVICE_RESET,
    NC_GUARD_TEST,
    NC_TEXELS,
    NC_RANGE,
    NC_SYNC_SIGNAL,
    NC_SHADER_SEEN,
    NC_SHADER_POOL,
    NC_VMAP,
    NC_SYNC_FINI
};

/* GPU address-space mapping kinds. */
enum {
    O2N_SPACE_BLOCK    = 0,
    O2N_SPACE_XGENERIC = 1,
    O2N_SPACE_XDEPTH   = 2
};

/* --- Recorded command payload structures --- */
/* Textures and programs by their slots, 0 for none; addresses are the GPU's. */

typedef struct RecTarget {
    uint32_t tex;
    uint32_t reserved;
    NvnView  view;
} RecTarget;

typedef struct RecRenderTargets {
    uint32_t  ncolor, reserved;
    RecTarget depth, color[8];
} RecRenderTargets;

typedef struct RecFloats {
    uint32_t first;
    uint32_t n;
    float    v[];
} RecFloats;

/* Scissors. nvn.c writes them as RecFloats, which is the same but for the type. */
typedef struct RecInts {
    uint32_t first;
    uint32_t n;
    int32_t  v[];
} RecInts;

typedef struct RecClearColor {
    uint32_t index;
    uint32_t mask;
    uint32_t rgba[4];
} RecClearColor;

typedef struct RecClearDs {
    float    depth;
    uint32_t depth_mask;
    uint32_t stencil;
    uint32_t stencil_mask;
} RecClearDs;

typedef struct RecProgram {
    uint32_t prog;
    uint32_t stages;
} RecProgram;

typedef struct RecBuffer {
    uint32_t stage;
    uint32_t slot;
    uint64_t addr;
    uint64_t size;
} RecBuffer;

typedef struct RecHandle {
    uint32_t stage;
    uint32_t slot;
    uint64_t handle;
} RecHandle;

/* A command whose values are read at the submit. The record it becomes, of
   type op, follows; nvn.c defer_snapshot copies n bytes from the game's src
   to its byte at. */
typedef struct RecDefer {
    uint32_t op;
    uint16_t at;
    uint16_t n;
    uint64_t src;
} RecDefer;

typedef struct RecPush {
    uint16_t compute;
    uint16_t offset; /* in the group; like size in whole words */
    uint32_t size;
    uint8_t  data[];
} RecPush;

typedef struct RecWords {
    uint32_t n;
    uint32_t reserved;
    uint32_t words[];
} RecWords;

typedef struct RecClearTex {
    RecTarget     dst;
    NvnCopyRegion r;
    uint32_t      mask;
    uint32_t      reserved;
    uint32_t      rgba[4];
} RecClearTex;

typedef struct RecUpdateUbo {
    uint64_t ubo;
    uint32_t ubo_size;
    uint32_t off;
    uint32_t size;
    uint32_t reserved;
    uint8_t  data[];
} RecUpdateUbo;

typedef struct RecResolve {
    RecTarget src;
    RecTarget dst;
} RecResolve;

typedef struct RecEvent {
    uint64_t gpu;
    uint32_t wait; /* or signal it */
    uint32_t mode;
    uint32_t loc;
    uint32_t value;
} RecEvent;

typedef struct RecClearBuf {
    uint64_t dst;
    uint64_t size;
    uint32_t value;
    uint32_t reserved;
} RecClearBuf;

typedef struct RecMultiDraw {
    uint32_t prim;
    uint32_t type; /* ~0: no indices */
    uint64_t ib;
    uint64_t indirect;
    uint64_t count;
    uint32_t max;
    uint32_t stride;
} RecMultiDraw;

typedef struct RecPool {
    uint64_t addr;
    uint32_t n;
    uint32_t reserved;
} RecPool;

typedef struct RecDraw {
    uint32_t prim;
    uint32_t first;
    uint32_t count;
    uint32_t base_instance;
    uint32_t instances;
    uint32_t reserved;
} RecDraw;

typedef struct RecDrawIdx {
    uint32_t prim;
    uint32_t type;
    uint32_t count;
    uint32_t base_instance;
    uint32_t instances;
    int32_t  base_vertex;
    uint64_t ib;
} RecDrawIdx;

typedef struct RecDrawIndirect {
    uint32_t prim;
    uint32_t type;
    uint64_t ib;
    uint64_t indirect;
} RecDrawIndirect;

typedef struct RecCopyBuf {
    uint64_t src;
    uint64_t dst;
    uint64_t size;
    uint32_t flags;
    uint32_t reserved;
} RecCopyBuf;

typedef struct RecCopyB2T {
    uint64_t      src;
    int64_t       row;
    int64_t       image;
    RecTarget     dst;   /* the texture, and the view of it */
    NvnCopyRegion r;     /* in texels of that view's level */
    uint32_t      flags; /* the game's NVN_COPY_* */
} RecCopyB2T;

typedef struct RecCopyT2T {
    RecTarget     src;
    RecTarget     dst;
    NvnCopyRegion sr;
    NvnCopyRegion dr;
    uint32_t      flags;
    uint32_t      mark;
} RecCopyT2T;

typedef struct RecCopyT2B {
    RecTarget     src;
    NvnCopyRegion r;
    uint32_t      flags;
    uint32_t      reserved;
    uint64_t      dst;
    int64_t       row;
    int64_t       image;
} RecCopyT2B;

/* --- Host table structures --- */

struct NvnXImg;
struct NvnVPool;

/* A block over some windows of a pool: lo and hi are offsets in it. Made by the
   service thread; game threads find it in NvnPoolHost.win. ximg: the runtime's
   own mappings for textures, when the block has none of deko3d's (image). */
typedef struct NvnRange {
    uint64_t         lo;
    uint64_t         hi;
    DkMemBlock       mb;
    uint64_t         gpu;
    bool             image;
    struct NvnXImg  *ximg;
    struct NvnRange *next;
} NvnRange;

typedef struct NvnPoolHost {
    uint32_t         used, flags; /* flags: the game's NVN_POOL_* */
    uint8_t         *cpu;         /* the game's memory, NULL for a virtual pool */
    uint64_t         size;
    DkMemBlock       mb; /* over the whole pool */
    DkMemBlock       premap; /* made early (gpu_pool_premap); nobody has its address yet */
    uint32_t         premap_frame;
    uint64_t         gpu;
    uint32_t         state; /* 0 no mb yet, 1 gpu is good (made up for shader code), 2 failed */
    uint32_t         serial;
    NvnRange        *ranges; /* all partial blocks */
    NvnRange       **win; /* the largest one over each window, or NULL */
    uint32_t         nwin, nranges; /* how many of both */
    uint64_t         range_bytes;
    uint64_t         win_bytes; /* of windows with a block; range_bytes counts overlaps twice */
    uint64_t        *seen; /* shader code: a bit for each 256 bytes with a key */
    uint64_t         dropped; /* bytes whose memory went back, data and all */
    uint32_t         prekeyed; /* nvn.c code_pool_prekey was here */
    uint64_t         lr; /* where the game made it */
    uint64_t         vwin[2]; /* virtual: a bit for each of the first 128 windows asked for */
    uint64_t         vbig; /* virtual: the largest range asked for */
    uint64_t         gb_bytes; /* memory given back when it was made (o2n/giveback.h) */
    uint64_t         cut_lo; /* texture_size: what is given back of left out levels */
    uint64_t         cut_hi;
    uint32_t         vpend; /* virtual: runs to be mapped at their first use */
    bool             noimage; /* mb is without deko3d's image mappings: see ximg */
    struct NvnXImg  *ximg;
    uint8_t          vraw; /* virtual: the game has an address, so map runs at once */
    bool             warned;
    bool             cmdmem; /* has command memory */
    struct NvnVPool *vp; /* virtual: nvn_vpool.c */
    uint32_t         alias; /* virtual, but page mapping does not work: it is this pool */
    uint64_t         alias_off;
} NvnPoolHost;

/* What the game has put in a pool, by its slot (0: all from NVN_CENSUS_POOLS
   on), for the log. Only ever added to. The service thread counts textures
   made, game threads the rest. side_bytes: by the largest side, up to 256,
   512 and so on to 4096, and more. *_high: where the last one ends. */
typedef struct NvnCensus {
    uint64_t tex;
    uint64_t tex_bytes;
    uint64_t tex_mipped_bytes;
    uint64_t tex_compressible_bytes;
    uint64_t side_bytes[NVN_CENSUS_SIDES];
    uint64_t tex_high;
    uint64_t tex_freed;
    uint64_t tex_freed_bytes;
    uint64_t buf;
    uint64_t buf_bytes;
    uint64_t buf_freed;
    uint64_t buf_freed_bytes;
    uint64_t buf_high;
} NvnCensus;

typedef struct NvnRegEntry {
    uint32_t slot;
    NvnView  view;
} NvnRegEntry;

typedef struct NvnFeedStat {
    uint64_t waits;
    uint64_t wait_ticks;
    uint64_t fences;
    uint64_t gap_ticks;
    uint64_t bins[6];
    uint64_t feed_tid;
    uint64_t wait_tid;
    uint64_t wait_tls;
    uint64_t win_bins[6];
    uint64_t win_ticks;
    uint64_t win_tid;
    uint64_t win_tls;
    uint64_t ctl_bins[8];
} NvnFeedStat;

typedef struct NvnTexelSite {
    uint32_t state;
    uint32_t slot;
    uint32_t kind;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t rw;
    uint32_t rh;
    uint64_t lr;
    uint64_t calls;
    uint64_t texels;
    uint64_t ns;
    uint64_t calls_all;
} NvnTexelSite;

typedef struct NvnTexHost {
    uint32_t used;
    uint32_t ok;
    uint32_t format;
    uint32_t pool;
    uint32_t width;
    uint32_t height;
    bool     buffer;
    uint8_t  raw;
    uint8_t  tbuf_bpp;
    uint8_t  bl_state;
    uint8_t  bl_tile_h;
    uint8_t  bl_tries;
    uint8_t  bl_why;
    uint8_t  swizzle[4];
    uint8_t  has_swizzle;
    uint8_t  dsmode;
    uint8_t  samples;
    uint8_t  target;
    uint8_t  cut;
    uint8_t  skip;
    uint8_t  fini;
    DkImage  img;
    uint64_t gpu;
    uint64_t bytes;
    uint64_t ibytes;
    int64_t  poff;
    uint16_t top_kind;
    uint16_t top_gen;
    uint16_t full_w;
    uint16_t full_h;
    uint8_t  levels;
    uint32_t layers;
    uint32_t gen;
} NvnTexHost;

typedef struct NvnSyncHost {
    uint32_t           used;
    uint32_t           state;
    uint32_t           present_at;
    DkFence            fence;
    uint32_t           posted;
    uint32_t           done;
    uint32_t           cmd_fenced;    /* its fence is in a command buffer */
    uint32_t           wseq, wval;    /* for waits: odd while wsem and wval are written */
    volatile uint32_t *wsem;
    uint32_t           pval;          /* the fence before: its value and semaphore */
    volatile uint32_t *psem;
    uint32_t           wpub;
    uint32_t           wq;
    uint32_t           pq;
    uint32_t           ahead;
} NvnSyncHost;

typedef struct NvnBind {
    uint8_t binding;
    uint8_t slot;
} NvnBind;

typedef struct NvnC2Tex {
    uint8_t  binding;
    uint8_t  kind;
    uint16_t tex;
    uint16_t samp;
} NvnC2Tex;

typedef struct NvnShader {
    DkShader          shader;
    uint32_t          dk_stage;
    uint32_t          scratch;
    uint64_t          key;
    uint8_t           ncbuf;
    uint8_t           ntex;
    uint8_t           nimg;
    uint8_t           nsbuf;
    uint8_t           nc2tex;
    NvnBind           cbuf[16];
    NvnBind           tex[NVN_SH_MAX_BIND];
    NvnBind           img[8];
    NvnBind           sbuf[16];
    uint64_t          c1_gpu;
    uint32_t          c1_size;     /* the shader's own constants, at c1_gpu */
    uint16_t          img_fmt[8];
    uint32_t          pitch_noted; /* a bit per texture already logged */
    uint16_t          bisect;
    uint8_t           skip, kept;
    uint32_t          attr_in;
    uint32_t          attr_out;
    uint8_t           gs_pt;
    uint8_t           gs_short;
    NvnC2Tex          c2tex[];
} NvnShader;

typedef struct NvnProgHost {
    uint32_t   used, n;            /* n stages, in the game's order */
    uint64_t   key[NVN_STAGES];    /* what each one's translation is found by */
    uint8_t    keyed[NVN_STAGES];  /* it has a key */
    uint32_t   state;
    uint32_t   dk_mask;
    NvnShader *sh[NVN_STAGES];     /* once loaded */
    uint64_t   c1[NVN_STAGES];     /* where the CPU finds their constants, */
    uint32_t   c1n[NVN_STAGES];    /* and how many bytes */
    uint8_t    pg_keep;
} NvnProgHost;

typedef struct NvnReplayState {
    uint64_t            ubo[6][16][2];
    uint64_t            ssbo[6][16][2], tex[6][32], img[6][8];
    uint32_t            septex[6][128];
    uint32_t            sepsamp[6][128];
    uint16_t            c2_lo[6];
    uint16_t            c2_hi[6];
    uint32_t            gprog[DkStage_MaxGraphics];
    uint32_t            cprog;
    uint32_t            dirty;
    uint64_t            tex_pool[2];
    uint64_t            samp_pool[2];
    DkViewport          vp[16];
    DkRasterizerState   rast; /* as set; rast_discard is put in when it is sent */
    uint32_t            rast_discard;
    uint8_t             stencil_mask[2];
    uint8_t             stencil_ref[2];
    uint8_t             stencil_vmask[2];
    uint8_t             gover[DkStage_MaxGraphics];
    uint8_t             gs_check, gready;
    uint32_t            gready_gen;
    uint64_t            gkey_vs;
    uint64_t            gkey_ps;
    NvnShader          *gsh[DkStage_MaxGraphics];
    uint8_t             gdirty, graw;
    uint32_t            raw_seen;
    uint8_t             gsbuf_miss;
    /* vertex buffers and attributes as the game set them; below, as sent */
    uint64_t            vbuf_addr[16];
    uint32_t            vattr[32], nvattr;
    uint8_t             vtx_ok;
    uint32_t            vattr_sent[32];
    uint32_t            vstream_sent[32];
    uint8_t             vattr_nsent;
    uint8_t             vstream_nsent;
    uint8_t             support_sent;
    /* the constant buffers the runtime fills itself (c0, c2, push constants), and
       what c0 holds now */
    uint64_t            c0_gpu;                                /* 0: none yet */
    uint32_t            c0_rows[DkStage_MaxGraphics][16][4];
    uint8_t             c0_valid[DkStage_MaxGraphics];         /* those rows count */
    uint32_t            c0_base_instance;
    uint8_t             rt_layer, push_cs[O2N_PUSH_GROUP];
    union { /* rare: all of these at once, looked at before each command */
        uint64_t rare;
        struct {
            uint8_t render_off;
            uint8_t compute_off;
            uint8_t copy_off;
            uint8_t unshown;
            uint8_t pgate;
            uint8_t rare_pad[3];
        };
    };
    /* depth clamp, conditional rendering, provoking vertex */
    uint8_t             depth_clamp, cond_mode;
    uint64_t            cond_addr;
    uint8_t             provoking, pass_drop;
    uint32_t            pass_gen;
    uint64_t            rt_key;
    uint64_t            pass_key;
    uint8_t             have_rt;
    uint8_t             have_sc0;
    RecRenderTargets    last_rt; /* the targets bound, and their textures' generations */
    uint32_t            last_rt_gen[9];
    DkScissor           sc0, sc[16];
    uint16_t            vp_set;  /* a bit per viewport the game gave */
    uint32_t            vp_swz[16];
    uint8_t             have_ds;
    uint8_t             depth_bounds;
    DkDepthStencilState ds;
    uint8_t             sbuf_missing, rt_written;
    O2nHeld             held;    /* state not sent yet (o2n/held.h) */
} NvnReplayState;

typedef struct NvnQueueHost {
    uint32_t       used, flags;
    DkQueue        q;
    DkCmdBuf       cb; /* the list being made */
    NvnReplayState rs; /* the state the game's commands have set up */
    uint64_t       submits;
    uint64_t       records;
    uint64_t       draws;
    uint64_t       skipped_draws;
    uint32_t       scratch; /* of the deko3d queue, for each warp */
    bool           main; /* it has the shader pack's graphics scratch */
    uint32_t       in_error; /* seen at a submit; for nvnQueueGetError */
    bool           cs_open; /* diagnostics: compute since the last barrier that waits for it */
    uint32_t       cs_bits;
    uint64_t       cs_keys[8];
    uint8_t        cs_nkeys;
    uint8_t        ev_wait; /* waits for an event: bit 0 the list being made, 1 the last sent */
} NvnQueueHost;

typedef struct NvnWinHost {
    uint32_t    used;
    int32_t     ntex;
    uint32_t    tex[NVN_WINDOW_TEXTURES];
    int32_t     next, interval; /* the texture taken next; the present interval asked for */
    int32_t     crop[4];
    DkSwapchain sc;             /* on images in mem, made at the first present */
    DkMemBlock  mem;
    DkImage     images[NVN_SC_IMAGES_MAX];
    uint32_t    nimg;
    int32_t     sc_interval; /* what the swapchain has now */
    uint32_t    img_w;
    uint32_t    img_h;
    uint32_t    width; /* the part of the images that is shown */
    uint32_t    height;
    uint64_t    presents;
    uint32_t    present_seq[NVN_WINDOW_TEXTURES]; /* NvnPost.presents_posted at its last, or 0 */
    int32_t     shown_crop[4]; /* as they were at the present that is shown */
    int32_t     shown_interval;
} NvnWinHost;

typedef struct NvnState {
    O2nSpin      lock; /* taking a free slot in the tables */
    bool         device_up;
    uint32_t     origin; /* the NVN modes dev was made with */
    uint32_t     depth;
    DkDevice     dev;
    NvnPoolHost  pools[NVN_MAX_POOLS];
    uint32_t     pools_top;
    /* the other objects by slot; textures and programs in blocks, NULL until used */
    NvnQueueHost queues[NVN_MAX_QUEUES];
    NvnSyncHost  syncs[NVN_MAX_SYNCS];  /* also those of window textures */
    NvnWinHost   wins[NVN_MAX_WINDOWS];
    NvnTexHost  *tex[NVN_TEX_BLOCKS];   /* nvn_tex_host finds one by slot */
    NvnProgHost *prog[NVN_PROG_BLOCKS];
    uint64_t     pool_bytes;
    uint32_t     pools_made;
    uint32_t     textures;
    uint32_t     programs;
    uint32_t     programs_missing;
    uint32_t     unsupported[OP_COUNT];
} NvnState;

typedef struct NvnCall {
    uint32_t    op, result; /* one of NC_*; what the service thread answers */
    uint64_t    a[6];       /* numbers, in and out, as each op has them */
    const void *p[4];       /* what it reads of the caller's */
    void       *out[2];
} NvnCall;

typedef struct NvnPrekey {
    uint64_t cpu;
    uint32_t ncode;
    uint32_t c1a;
    uint64_t key;
} NvnPrekey;

typedef struct NvnPostEntry {
    NvnCall         c;
    const uint64_t *handles;
    uint32_t        ctl_end;
    uint32_t        need;
} NvnPostEntry;

typedef struct NvnPost {
    uint32_t     lock;
    uint32_t     on;
    uint32_t     head;
    uint32_t     tail;
    uint64_t     posts[5];
    uint32_t     presents_posted;
    uint32_t     presents_run;
    uint32_t     presents_most;
    uint64_t     present_waits;
    uint64_t     sync_calls;
    uint64_t     sync_long;
    uint64_t     sync_broken;
    uint64_t     sync_ring;
    uint32_t     long_most;
    uint64_t     full_waits;
    uint32_t     ctl_head;
    uint32_t     ctl_tail;
    NvnPostEntry e[NVN_POST_SLOTS];
    uint64_t     ctl[NVN_POST_CTL];
} NvnPost;

/* One request of nvnMemoryPoolMapVirtual: size bytes of pool pslot (0: none,
   unmap) from poff on, shown at voff of the virtual pool. */
typedef struct NvnVmapReq {
    uint32_t pslot;         /* the physical pool, by slot */
    int32_t  storage_class; /* the page kind the game asks for */
    int64_t  poff, voff;
    uint64_t size;
} NvnVmapReq;

/* --- Shared globals --- */

extern NvnState            g_nvn;
extern NvnCensus           g_nvn_census[NVN_CENSUS_POOLS];
extern NvnRegEntry         g_nvn_reg_tex[NVN_REG_TEX_PAGES * NVN_REG_PAGE];
extern NvnRegEntry         g_nvn_reg_img[NVN_REG_IMG_PAGES * NVN_REG_PAGE];
extern uint16_t            g_nvn_reg_tex_dir[NVN_REG_IDS >> NVN_REG_PAGE_BITS];
extern uint16_t            g_nvn_reg_img_dir[NVN_REG_IDS >> NVN_REG_PAGE_BITS];
extern volatile uint32_t   g_nvn_first_image;
extern uint64_t            g_nvn_wait_ticks[2];
extern uint64_t            g_nvn_wait_max;
extern NvnFeedStat         g_nvn_feed;
extern uint32_t            g_nvn_sync_pub[NVN_MAX_QUEUES];
extern uint32_t            g_nvn_fa_on;
extern uint32_t            g_nvn_fa_slot;
extern uint32_t            g_nvn_fa_pending;
extern uint32_t            g_nvn_fa_seq;
extern uint32_t            g_nvn_fa_val;
extern volatile uint32_t  *g_nvn_fa_sem;
extern uint64_t            g_nvn_fa_answers;
extern uint64_t            g_nvn_fa_prev_waits;
extern uint64_t            g_nvn_fa_settles;
extern uint64_t            g_nvn_fa_settle_ticks;
extern uint64_t            g_nvn_fa_later;
extern uint32_t            g_nvn_top_freed[NVN_TOP_KINDS];
extern uint32_t            g_nvn_top_gen[NVN_TOP_KINDS];
extern uint64_t            g_nvn_top_freed_bytes[NVN_TOP_KINDS];
extern NvnTexelSite        g_nvn_texel_sites[NVN_TEXEL_SITES];
extern uint64_t            g_nvn_texel_sites_full;
/* What an id without a texture or sampler shows; there once _ok is set. */
extern bool                g_nvn_dummy_ok;
extern DkSamplerDescriptor g_nvn_dummy_samp;
extern DkImageDescriptor   g_nvn_dummy_tex;
extern uint32_t            g_pg_k;
extern uint32_t            g_pg_kmax;
extern uint64_t            g_pg_keep[O2N_PGATE_KEEP_MAX];
extern uint32_t            g_pg_nkeep;
extern uint64_t            g_sgt_ns;
extern uint64_t            g_sgt_of;
extern uint64_t            g_sgt_now;
extern uint64_t            g_sgt_reads;
extern uint64_t            g_sgt_holds[2];
extern uint32_t            g_sgt_fps;
extern uint32_t            g_sgt_aim;
extern uint64_t            g_live_word;
extern uint64_t            g_live_moves[2];
extern uint32_t            g_live_on;
extern NvnPost             g_nvn_post;
extern bool                g_nvn_present_game;
extern uint64_t            g_nvn_acquire_waits;
extern uint64_t            g_nvn_acquire_wait_ticks;
extern uint32_t            g_nvn_ts_want;
extern uint32_t            g_nvn_ts_done;
extern O2nSpanSet          g_nvn_gpu_spans;
extern uint64_t            g_nvn_addr_slow;
extern uint64_t            g_nvn_addr_walks;
extern uint64_t            g_nvn_addr_ticks;
/* Set by the self-test at boot: what works, and one switch for its own use. */
extern uint8_t             g_nvn_force_noimage;
extern uint8_t             g_nvn_ximg_offpage, g_nvn_ximg_test;
extern uint8_t             g_nvn_gb_test;
/* Virtual pools and textures cut to fit, likewise. */
extern uint8_t             g_nvn_cut_test, g_nvn_cut_cpu_test;
extern uint8_t             g_nvn_vp_mode, g_nvn_vp_rekind;
extern uint32_t            g_nvn_vp_runs;

/* --- Inline lookup helpers --- */

static inline const NvnRegEntry *nvn_reg_find(bool image, uint32_t id) {
    if (id >= NVN_REG_IDS) return NULL;
    const uint16_t *dir = image ? g_nvn_reg_img_dir : g_nvn_reg_tex_dir;
    uint16_t pg = __atomic_load_n(&dir[id >> NVN_REG_PAGE_BITS], __ATOMIC_ACQUIRE);
    if (!pg) return NULL;
    const NvnRegEntry *tbl = image ? g_nvn_reg_img : g_nvn_reg_tex;
    const NvnRegEntry *e = &tbl[(uint32_t)(pg - 1u) * NVN_REG_PAGE + (id & (NVN_REG_PAGE - 1u))];
    return __atomic_load_n(&e->slot, __ATOMIC_ACQUIRE) ? e : NULL;
}

static inline const NvnRegEntry *nvn_reg_find_image(uint32_t id) {
    const NvnRegEntry *e = nvn_reg_find(true, id);
    return e ? e : nvn_reg_find(false, id);
}

static inline NvnCensus *nvn_census(const NvnPool *p) {
    uint32_t s = (p && p->magic == NVN_POOL_MAGIC) ? p->slot : 0u;
    return &g_nvn_census[s < NVN_CENSUS_POOLS ? s : 0u];
}

static inline uint32_t nvn_pools_top(void) {
    return __atomic_load_n(&g_nvn.pools_top, __ATOMIC_ACQUIRE);
}

static inline NvnTexHost *nvn_tex_host(uint32_t slot) {
    if (!slot || slot > NVN_TEX_BLOCK * NVN_TEX_BLOCKS) return NULL;
    uint32_t idx = slot - 1u;
    NvnTexHost *blk = __atomic_load_n(&g_nvn.tex[idx / NVN_TEX_BLOCK], __ATOMIC_ACQUIRE);
    return blk ? &blk[idx % NVN_TEX_BLOCK] : NULL;
}

static inline NvnProgHost *nvn_prog_host(uint32_t slot) {
    if (!slot || slot > NVN_PROG_BLOCK * NVN_PROG_BLOCKS) return NULL;
    uint32_t idx = slot - 1u;
    NvnProgHost *blk = __atomic_load_n(&g_nvn.prog[idx / NVN_PROG_BLOCK], __ATOMIC_ACQUIRE);
    return blk ? &blk[idx % NVN_PROG_BLOCK] : NULL;
}

static inline DkImageFormat nvn_window_raw_format(uint32_t nvn_format) {
    switch (nvn_format) {
    case 0x37u: return DkImageFormat_RGBX8_Unorm;
    case 0x38u: return DkImageFormat_RGBA8_Unorm;
    case 0x9Bu: return DkImageFormat_BGRX8_Unorm;
    case 0x9Cu: return DkImageFormat_BGRA8_Unorm;
    default:    return DkImageFormat_None;
    }
}

/* --- Function prototypes --- */

uint32_t o2n_nvn_ts_mode(void);
void     o2n_nvn_rx_first_image(void);
uint32_t o2n_nvn_feed_pick(uint64_t *ticks);

/* The present gate, several steps a frame, the frame trace (nvn.c). */
bool     nvn_ft_active(void);
void     nvn_ft_service(uint32_t event, uint32_t a, uint32_t b);
bool     nvn_steps_on(void);
void     nvn_steps_counts(uint64_t by_k[O2N_PGATE_KMAX + 1], uint64_t *gaps, uint32_t *k_min, uint32_t *k_max);
uint32_t nvn_steps_where_take(uint32_t *where, uint32_t *n, uint32_t max, uint32_t *none, uint32_t *other, uint32_t *skipped);
bool     nvn_pgate_on(void);
uint32_t nvn_pgate_group(void);
void     nvn_pgate_cycle(uint64_t *waited, uint64_t *forced);

/* The service thread (nvn_dk.c), and deko3d objects made through it. */
uint32_t   o2n_nvn_dk_errors(void);
DkMemBlock o2n_nvn_memblock(const DkMemBlockMaker *maker);
uint32_t   o2n_nvn_service(void *call);
uint64_t   o2n_nvn_submits_all(void);
bool       o2n_dk_fence_semaphore(const DkFence *fence, volatile uint32_t **sem, uint32_t *value);

/* Which pool a GPU address is in, what was there, and lines about it. */
void o2n_nvn_gpu_span_drop(uint32_t slot);
void o2n_nvn_gpu_span_add(uint32_t slot, uint64_t gpu, uint64_t bytes, uint64_t off);
void o2n_nvn_space_note(uint32_t what, uint32_t slot, uint64_t gpu, uint64_t bytes);
void o2n_nvn_gone_note(uint32_t slot, uint64_t gpu, uint64_t bytes);
void o2n_nvn_kind_log(uint64_t gpu);

/* Pools the CPU has cached, and the runtime's own image mappings. */
void            o2n_nvn_cached_pool_left(void);
bool            o2n_nvn_pool_gpu_uncached(uint32_t flags);
bool            o2n_nvn_pool_cpu_cached(uint32_t flags);
bool            o2n_nvn_own_images(void);
struct NvnXImg *o2n_nvn_ximg_create(uint32_t slot, DkMemBlock mb, uint8_t *cpu, uint64_t size, uint32_t flags);
bool            o2n_nvn_ximg_tex(DkImage *img, const DkImageLayout *l, uint32_t slot, struct NvnXImg *x, uint64_t pitch_gpu, uint64_t off);
const char     *o2n_nvn_ximg_find(const struct NvnXImg *own, uint64_t gpu, uint64_t *off, bool near);
void            o2n_nvn_ximg_destroy(struct NvnXImg *own);

/* Virtual pools (nvn_vpool.c). The numbers returned are results, 0 for good. */
void     o2n_nvn_vpool_device_reset(void);
uint32_t o2n_nvn_vpool_reserve(uint32_t vslot);
uint32_t o2n_nvn_vpool_ensure(uint32_t vslot, uint64_t off, uint64_t bytes);
void     o2n_nvn_vpool_destroy(uint32_t vslot);
uint32_t o2n_nvn_vmap(uint32_t vslot, const NvnVmapReq *list, uint32_t n);
bool     o2n_nvn_vtex_kind_kept(const DkImageLayout *l, uint32_t vslot, uint64_t off);
bool     o2n_nvn_vtex(DkImage *img, const DkImageLayout *l, uint32_t vslot, uint64_t off);

/* Lazy memory under a pool: gives [addr, addr + bytes) its pages; how many of
   those bytes have none. */
uint32_t o2n_nvn_commit(NvnPoolHost *h, uint32_t slot, uint64_t addr, uint64_t bytes);
uint64_t o2n_nvn_uncommitted(uint64_t addr, uint64_t bytes);

/* The upscaler (nvn_upscale.c): presents, the scene, the DLSS stand-in. */
bool o2n_up_wants(uint32_t mode, O2nUpRect src, O2nUpRect dst, uint32_t nvn_format);
bool o2n_up_present(uint32_t mode, const DkFence *before, const DkImage *src, uint32_t src_nvn_format,
                    uint32_t tex_w, uint32_t tex_h, O2nUpRect crop, const DkImage *target,
                    uint32_t target_w, uint32_t target_h, O2nUpRect dst, DkFence *done);
bool o2n_up_scene_ready(uint32_t mode, bool fxaa, uint32_t nvn_format, uint32_t w, uint32_t h);
bool o2n_up_scene(uint32_t mode, bool fxaa, const DkFence *before, const DkImage *scene,
                  uint32_t w, uint32_t h, O2nUpRect part, DkFence *done);
bool o2n_up_dlss_ready(uint32_t mode, bool fxaa, uint32_t in_format, uint32_t out_format,
                       uint32_t w, uint32_t h, uint32_t fx_w, uint32_t fx_h);
bool o2n_up_dlss(uint32_t mode, bool fxaa, const DkFence *before,
                 const DkImage *low, uint32_t low_format, uint32_t low_w, uint32_t low_h,
                 O2nUpRect part, const DkImage *full, uint32_t full_format, uint32_t full_w,
                 uint32_t full_h, O2nUpRect dst, DkFence *done);
void o2n_up_window_log(uint64_t frames);
void o2n_up_failed(void);
void o2n_up_fini(void);

/* Pool memory that goes back to the system, or already did. */
bool     o2n_nvn_may_drop(uint64_t addr);
bool     o2n_nvn_code_gone(uint64_t addr, uint64_t bytes);
bool     o2n_nvn_gb_out(uint64_t addr);
uint64_t o2n_nvn_lost_zero(const uint8_t *mem, uint64_t bytes);
void     o2n_nvn_drop_check(uint32_t slot, uint32_t flags, const void *mem, uint64_t bytes);
bool     o2n_nvn_fin_drop_wanted(uint32_t flags, const void *mem, uint64_t bytes);
void     o2n_nvn_nocpu_pool_gone(uint32_t slot);
void     o2n_nvn_nocpu_sweep(void);

/* Addresses and textures as the game's side sees them (nvn.c). */
int            o2n_nvn_gpu_pool(uint64_t gpu);
const uint8_t *o2n_nvn_gpu_to_cpu(uint64_t gpu, uint64_t bytes);
void           o2n_nvn_block_size(uint32_t format, uint32_t *w, uint32_t *h);
uint32_t       o2n_nvn_texture_size(void);
bool           o2n_nvn_layout_cut(const NvnTex *t, DkImageLayout *out);
bool           o2n_nvn_layout(const NvnTex *t, DkImageLayout *out);
bool           o2n_nvn_premap_offer(void);
void           o2n_nvn_shader_cache_stats(uint32_t *used, uint32_t *full);
bool           o2n_nvn_view(uint32_t tex, const NvnView *v, DkImageView *out);
