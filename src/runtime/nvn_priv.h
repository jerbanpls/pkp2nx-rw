/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What nvn.c (the game's NVN calls, on its threads), nvn_dk.c (the service
 * thread: replay and all of deko3d) and the files around them share: the
 * recorded commands, the calls to the service thread and the tables behind
 * the game's NVN objects. */

#pragma once

#include <deko3d.h>
#include <stdbool.h>
#include <stdint.h>

#include "o2n/codemark.h"
#include "o2n/gfx.h"
#include "o2n/held.h"
#include "o2n/nvn_abi.h"
#include "o2n/nvn_cmd.h"
#include "o2n/nvn_profile.h"
#include "o2n/pgate.h"
#include "o2n/spanset.h"
#include "o2n/spin.h"
#include "o2n/upscale.h"

/* --- how many there can be --------------------------------------------------------
 *
 * Objects go by slot, counted from 1: that number is in the game's object and
 * in the records, and 0 means none. */
enum {
    NVN_MAX_WINDOWS = 2,
    NVN_MAX_QUEUES  = 8, /* a game makes one to three */
    NVN_MAX_SYNCS   = 4096,
    NVN_MAX_POOLS   = O2N_NVN_MAX_POOLS,
    /* Textures and programs come in blocks of so many, made as they are needed. */
    NVN_TEX_BLOCK   = 1024,
    NVN_TEX_BLOCKS  = 64,
    NVN_PROG_BLOCK  = 1024,
    NVN_PROG_BLOCKS = 32,
    NVN_SC_IMAGES_MAX = 4, /* a swapchain's */
    NVN_SH_MAX_BIND = 32, /* textures of a shader: deko3d's DK_NUM_TEXTURE_BINDINGS */
    NVN_RESERVED_DESCRIPTORS = 256, /* at a descriptor pool's start, the NVN driver's own */
    /* Rows of tables that are only for the log. */
    NVN_TEX_CALLERS  = 4, /* return addresses kept of who makes a texture */
    NVN_CENSUS_POOLS = 8,
    NVN_CENSUS_SIDES = 6,
    NVN_TOP_KINDS    = 64,
    NVN_TEXEL_SITES  = 32
};

/* --- the recording -----------------------------------------------------------------
 *
 * What the game records becomes records of ours in its own command memory:
 * nvn.c writes them, nvn_dk.c replays them. Each has an OP_* and one of the
 * Rec structs. */

/* The operations. A new one goes before OP_COUNT. */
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

/* What an OP_UNSUPPORTED is about: its first word. */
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

/* What an OP_STATE sets: its first word. The values follow, one word each
   (floats as their bits), but for blend color (4), outer and inner tessellation
   levels (4, 2), the coverage table (16), the subpixel bias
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

/* In all records a texture or program is its slot, 0 for none, and an address is
   the GPU's. */

typedef struct RecTarget {
    uint32_t tex;
    uint32_t reserved; /* 0, like all that only fills up */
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
    uint32_t rgba[4]; /* floats or integers, as the target's format has it */
} RecClearColor;

typedef struct RecClearDs {
    float    depth;
    uint32_t depth_mask;
    uint32_t stencil;
    uint32_t stencil_mask;
} RecClearDs;

typedef struct RecProgram {
    uint32_t prog;
    uint32_t stages; /* NVN's bits for them */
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
    uint64_t handle; /* of the texture and its sampler, as the game has it */
} RecHandle;

/* A command whose values are read at the submit. The record it becomes, of
   type op, follows; nvn.c defer_snapshot copies n bytes from the game's src
   to its byte at. queued: NvnPost.head after the last submit with it, 0: there
   was none. */
typedef struct RecDefer {
    uint32_t op;
    uint16_t at;
    uint16_t n;
    uint64_t src;
    uint32_t queued;
    uint32_t reserved;
} RecDefer;

/* NVN2's push constants: one group for all graphics stages and one for compute,
   each of 8 blocks. Shaders read them as constant bank 24. */
enum {
    O2N_PUSH_BLOCK = 0x100,
    O2N_PUSH_GROUP = 8 * O2N_PUSH_BLOCK
};
typedef struct RecPush {
    uint16_t compute; /* 1: that group, 0: the graphics one */
    uint16_t offset; /* in the group; like size in whole words */
    uint32_t size;
    uint8_t  data[]; /* begins at a multiple of 8, as do those below */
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
    uint8_t  data[]; /* size bytes for the buffer from off on */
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
    uint64_t addr; /* of the first descriptor */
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

/* RecCopyT2T.mark, who made the copy: the game, or nvn.c for DLSS, which an
   upscaler may do in its place. */
#define REC_T2T_COPY 0u
#define REC_T2T_DLSS 1u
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

/* --- memory pools ------------------------------------------------------------------- */

struct NvnXImg;
struct NvnVPool;

/* The GPU's share of a pool is mapped in windows of 2 MiB, where something of
   the game's is used by the GPU: pools can be larger than the memory there is.

   A pool with shader code gets a made-up GPU address outside the 40 bits the
   GPU has, so it can never be taken for a real one. The game's code does not
   run, so for shaders it is only a name. But a Switch 2 game has data in such
   a pool too. That is mapped in windows as in any other, and its address is
   changed to the real one when it goes to the GPU (nvn.c shader_pool_data). */
#define NVN_RANGE_SHIFT        21 /* the size of a window, log2 */
#define NVN_SHADER_POOL_GPU(s) ((1ull << 40) + ((uint64_t)(s) << 32))
#define NVN_SHADER_POOL_LO     NVN_SHADER_POOL_GPU(1)
#define NVN_SHADER_POOL_HI     NVN_SHADER_POOL_GPU(NVN_MAX_POOLS + 1)
/* NC_RANGE a[4]: use a stand-in block if there is no memory; map data of a
   shader code pool. */
enum { NVN_RANGE_STANDIN = 1 << 0, NVN_RANGE_DATA = 1 << 1 };

/* A block over some windows of a pool: lo and hi are offsets in it. The service
   thread makes it; game threads find it in NvnPoolHost.part.win. ximg: the
   runtime's own mappings for textures, when the block has none of deko3d's
   (image). */
typedef struct NvnRange {
    uint64_t         lo;
    uint64_t         hi;
    DkMemBlock       mb;
    uint64_t         gpu;
    bool             image;
    struct NvnXImg  *ximg;
    struct NvnRange *next; /* in NvnPoolHost.part.list */
} NvnRange;

typedef struct NvnPoolHost {
    uint32_t used;  /* the slot is; the end of nvnMemoryPoolFinalize gives it back */
    uint32_t flags; /* the game's NVN_POOL_* */
    uint8_t *cpu;   /* the game's memory, NULL for a virtual pool */
    uint64_t size;
    uint64_t lr;     /* where the game made it */
    uint32_t serial; /* one more for each pool in this slot */
    uint32_t state;  /* 0 no mb yet, 1 gpu is good (made up for shader code), 2 failed */
    uint64_t gpu;
    DkMemBlock mb;        /* over the whole pool */
    DkMemBlock premap;    /* made early (gpu_pool_premap); nobody has its address yet */
    struct NvnXImg *ximg; /* the runtime's image mappings, if mb is without deko3d's */
    bool noimage;         /* it is */
    bool warned;
    bool cmdmem;       /* has command memory */
    uint32_t prekeyed; /* nvn.c code_pool_prekey was here */
    O2nCodeMarks seen; /* shader code: what of it has a key */
    struct {           /* blocks over parts of it, where there is no mb */
        NvnRange *list; /* all of them */
        NvnRange **win; /* the largest one over each window, or NULL */
        uint32_t n, nwin;
        uint64_t bytes;     /* with what overlaps counted twice */
        uint64_t win_bytes; /* of the windows that have one */
    } part;
    struct { /* a virtual pool (nvn_vpool.c) */
        struct NvnVPool *pool;
        uint64_t asked[2];  /* a bit for each of the first 128 windows asked for */
        uint64_t largest;   /* range asked for */
        uint32_t pending;   /* runs to be mapped at their first use */
        uint8_t told;       /* the game has an address, so runs are mapped at once */
        uint32_t alias;     /* page mapping does not work: it is this pool, */
        uint64_t alias_off; /* from here on */
    } virt;
    struct { /* memory that went back to the system */
        uint64_t dropped;        /* bytes, data and all */
        uint64_t at_start;       /* bytes when it was made (o2n/giveback.h) */
        uint64_t cut_lo, cut_hi; /* texture_size: that of levels left out */
    } back;
} NvnPoolHost;

/* o2n_nvn_space_note: what came into the GPU's address space, and what went. */
enum {
    O2N_SPACE_BLOCK    = 0,
    O2N_SPACE_XGENERIC = 1,
    O2N_SPACE_XDEPTH   = 2,
    O2N_SPACE_BLOCK_GONE,
    O2N_SPACE_XIMG_GONE
};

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

/* --- textures and what binds them --------------------------------------------------- */

typedef struct NvnTexHost {
    uint32_t used;
    uint32_t ok; /* it has an image */
    uint32_t gen; /* one more for each texture in this slot */
    uint8_t fini; /* finalized, and kept for commands that may still use it */
    /* As the game made it. */
    uint32_t format;
    uint32_t pool; /* its slot, 0: none */
    uint32_t width;
    uint32_t height;
    uint32_t layers;
    uint8_t levels;
    uint8_t samples;
    uint8_t target;
    uint8_t dsmode;
    uint8_t has_swizzle;
    uint8_t swizzle[4];
    bool buffer; /* texels in a row */
    uint8_t tbuf_bpp; /* bytes a texel, then */
    uint64_t bytes;
    /* Its image, which may lack the first levels (texture_size). */
    DkImage img;
    uint64_t gpu;
    uint64_t ibytes;
    int64_t poff;    /* where in the pool */
    uint8_t cut;     /* levels left out; full_w and full_h are of the first */
    uint8_t skip;    /* levels after those that never get data (nvn.c tex_skip) */
    uint16_t full_w;
    uint16_t full_h;
    uint16_t tiled;    /* its number among those that may bring Switch 2 tiled data (nvn.c) */
    uint16_t top_kind; /* its row in g_nvn_top, 1-based, and that row's gen then */
    uint16_t top_gen;
    struct { /* reads by the CPU (nvn.c bl_check) */
        uint8_t state;
        uint8_t tile_h; /* its block height, log2 */
        uint8_t tries;
        uint8_t why;
    } read;
} NvnTexHost;

/* The log's list of the largest kinds of texture (nvn_dk.c), by row: which
   list a row is of (gen), and how many of its textures were finalized since. */
typedef struct NvnTopGone {
    uint64_t freed_bytes[NVN_TOP_KINDS];
    uint32_t gen[NVN_TOP_KINDS];
    uint32_t freed[NVN_TOP_KINDS];
} NvnTopGone;

/* A place in the game that reads or writes texels, for the log. */
typedef struct NvnTexelSite {
    uint32_t state; /* nvn.c texel_site: free, being filled, ready */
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
    uint64_t calls_all; /* since the start; pacing.c zeroes the three above */
} NvnTexelSite;

/* The descriptor pools' ids: a directory by id >> NVN_REG_PAGE_BITS gives the
   page (1-based) with the entry of an id that is in use. */
enum {
    NVN_REG_IDS = 1 << 20, /* a handle has 20 bits for the texture */
    NVN_REG_PAGE_BITS = 8,
    NVN_REG_PAGE = 1 << NVN_REG_PAGE_BITS,
    /* Ids past these pages have no entry. Draws look textures up here, as does the log. */
    NVN_REG_TEX_PAGES = 512,
    NVN_REG_IMG_PAGES = 128
};
typedef struct NvnRegEntry {
    uint32_t slot;
    NvnView  view;
} NvnRegEntry;

/* What an id without a texture or sampler shows. */
typedef struct NvnDummy {
    bool ok; /* the two are made */
    DkSamplerDescriptor sampler;
    DkImageDescriptor texture;
} NvnDummy;

/* --- syncs, and what threads wait for ------------------------------------------------- */

/* A fence as the GPU writes it: *sem gets `value`. */
typedef struct NvnFencePoint {
    volatile uint32_t *sem;
    uint32_t value;
    uint32_t queue; /* it was put on */
} NvnFencePoint;

typedef struct NvnSyncHost {
    uint32_t used;
    uint32_t state;      /* 0 no fence, 1 fence, 2 signalled, 3 present_at has to run */
    uint32_t present_at; /* a window texture's: free once this present has run */
    uint32_t cmd_fenced; /* its fence is in a command buffer */
    uint32_t posted;     /* fences queued by game threads, */
    uint32_t done;       /* and those the service thread is through with */
    uint32_t ahead;      /* gpu_sync_ahead: the last was of a shown frame */
    DkFence fence;       /* the service thread's alone */
    /* For waits in the game's threads: the last fence and the one before. A
       reader takes both whole, as point_seq is odd while they are written. */
    uint32_t point_seq;
    uint32_t last_number; /* the last one's, of its queue (fences_published) */
    NvnFencePoint last;
    NvnFencePoint before;
} NvnSyncHost;

/* The waits of the game's frame, for the frame pacing report. A bin counts
   waits by their length (nvn.c wait_bin). */
typedef struct NvnFeedStat {
    struct { /* for the sync that is waited for longest */
        uint64_t n, ticks;
        uint64_t tid, tls; /* the last thread that did */
    } wait;
    struct { /* from the end of such a wait to the next fence on that sync */
        uint64_t n, gap_ticks;
        uint64_t gap_bins[6];
        uint64_t tid; /* the last thread that queued one */
    } fence;
    struct { /* in nvnWindowAcquireTexture */
        uint64_t ticks;
        uint64_t bins[6];
        uint64_t tid, tls;
    } window;
    uint64_t pair_bins[8]; /* a window wait and the fence wait after it, together */
} NvnFeedStat;

/* What game threads waited in all, in ticks. */
typedef struct NvnWaited {
    uint64_t ticks[2]; /* in calls of the service: for the GPU or display; for it */
    uint64_t longest;  /* of those calls */
    uint64_t windows;  /* waits for a window texture, */
    uint64_t window_ticks;
} NvnWaited;

/* gpu_frame_ahead: a wait for the game's frame sync is answered before the GPU
   is there, and the next submit settles that. nvn.c answers, nvn_dk.c settles;
   seq is odd while sem and value are written, which is before pending. */
typedef struct NvnFrameAhead {
    uint32_t on;
    uint32_t slot;    /* the sync, 0: not found yet */
    uint32_t pending; /* the sync whose early answer is not settled, or 0 */
    uint32_t seq;
    volatile uint32_t *sem; /* the fence that was answered early */
    uint32_t value;
    /* For the log: early answers; waits that the fence before held up, or that
       had no fence of the frame right before; settles. */
    uint64_t answers, prev_waits, later;
    uint64_t settles, settle_ticks;
} NvnFrameAhead;

/* GPU timestamps the game's threads asked for, and up to which they are
   written: counts, and `done` is slept on. */
typedef struct NvnTimestamps {
    uint32_t want, done;
} NvnTimestamps;

/* --- programs ------------------------------------------------------------------------ */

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
    DkStage           dk_stage;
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
    uint16_t          img_fmt[8];  /* of each image, as last noted for the log */
    uint32_t          pitch_noted; /* a bit per texture already logged */
    uint16_t          bisect;      /* its number for gpu_bisect, 0 none */
    uint8_t           skip, kept;
    uint32_t          attr_in;
    uint32_t          attr_out;
    uint8_t           gs_pt;
    uint8_t           gs_short;
    NvnC2Tex          c2tex[];
} NvnShader;

typedef struct NvnProgHost {
    uint32_t   used, n;            /* n stages, in the game's order */
    uint8_t    keyed[NVN_STAGES];  /* the stage has a key, */
    uint64_t   key[NVN_STAGES];    /* and this is it */
    uint32_t   state;
    uint32_t   tries;              /* loads that failed, but may work later; */
    uint64_t   again;              /* no other before this tick */
    uint32_t   dk_mask;
    uint8_t    pg_keep;            /* passes.c: 0 not asked, 1 yes, 2 no */
    uint64_t   c1[NVN_STAGES];     /* where the CPU finds the shader's own constants, */
    uint32_t   c1n[NVN_STAGES];    /* and how many bytes */
    NvnShader *sh[NVN_STAGES];     /* once loaded */
} NvnProgHost;

/* --- queues -------------------------------------------------------------------------- */

/* NvnReplayState.dirty: what of the stages is to be bound again. */
enum { NVN_DIRTY_GFX = 1 << 0, NVN_DIRTY_COMPUTE = 1 << 1 };
/* NvnReplayState.vtx.nattr_sent, nstream_sent: nothing sent that still counts. */
#define NVN_VTX_UNSENT 0xFFu

/* The state the commands of a queue have set up so far. Arrays of six go by
   NVN stage; bits and arrays of DkStage_MaxGraphics by deko3d stage. */
typedef struct NvnReplayState {
    uint32_t dirty;
    uint8_t sbuf_missing; /* NVN_DIRTY_*: a storage buffer a shader needs is not bound */
    union { /* rare: all of these at once, looked at before each command */
        uint64_t rare;
        struct {
            uint8_t render_off;
            uint8_t compute_off;
            uint8_t copy_off;
            uint8_t unshown; /* the submit is of a frame that is not shown */
            uint8_t pgate;
            uint8_t rare_pad[3];
        };
    };
    struct { /* the programs, and their shaders as a draw needs them */
        uint32_t gfx[DkStage_MaxGraphics];
        uint32_t compute;
        NvnShader *shader[DkStage_MaxGraphics];
        uint8_t over[DkStage_MaxGraphics]; /* needs more scratch than the queue has: no draws */
        uint8_t check_gs; /* new since the last draw: look at the geometry shader */
        uint8_t ready; /* shader[] and the keys are those of gfx[], at ready_gen */
        uint32_t ready_gen;
        uint64_t key_vs, key_ps;
        uint8_t dirty;   /* a bit for each stage to bind again */
        uint8_t raw;     /* stages that read raw tables, */
        uint32_t raw_seen; /* of this build */
        uint8_t no_sbuf; /* stages in sbuf_missing */
    } prog;
    struct { /* vertex buffers and attributes as the game set them; then as sent */
        uint64_t addr[16];
        uint32_t attr[32], nattr;
        uint8_t ok;
        uint32_t attr_sent[32];
        uint32_t stream_sent[32];
        uint8_t nattr_sent;
        uint8_t nstream_sent;
    } vtx;
    struct { /* buffers and handles by NVN stage and slot */
        uint64_t ubo[6][16][2];
        uint64_t ssbo[6][16][2]; /* address and size, as in ubo */
        uint64_t tex[6][32];
        uint64_t img[6][8];
        uint32_t sep_tex[6][128]; /* NVN2's separate ones */
        uint32_t sep_samp[6][128];
        uint16_t c2_lo[6]; /* the words of bank 2 that are to be sent again */
        uint16_t c2_hi[6];
        uint64_t tex_pool[2];
        uint64_t samp_pool[2];
    } bound;
    struct { /* the constant buffers the runtime fills itself (c0, c2, push constants) */
        uint64_t gpu;                              /* 0: none yet */
        uint32_t rows[DkStage_MaxGraphics][16][4]; /* what c0 holds now, */
        uint8_t rows_count[DkStage_MaxGraphics];   /* if this is set */
        uint32_t base_instance;
        uint8_t support_sent; /* a bit for each stage that has its c0 constants */
        uint8_t push_cs[O2N_PUSH_GROUP]; /* the compute group */
    } own;
    struct {
        DkRasterizerState state; /* as set; discard is put in when it is sent */
        uint32_t discard;
        uint8_t depth_clamp;
        uint8_t provoking; /* 1 first vertex, 2 last, 0 not set */
    } rast;
    struct {
        DkDepthStencilState state;
        uint8_t set; /* the game gave one */
        uint8_t bounds;
        uint8_t stencil_mask[2];
        uint8_t stencil_ref[2];
        uint8_t stencil_vmask[2];
    } depth;
    struct {
        DkViewport port[16];
        uint16_t port_set; /* a bit for each the game gave */
        uint32_t swizzle[16];
        DkScissor scissor[16];
        DkScissor scissor0; /* the last one sent for viewport 0 */
        uint8_t scissor0_set;
    } view;
    struct { /* render targets */
        RecRenderTargets last; /* those bound, and their textures' generations */
        uint32_t last_gen[9];
        uint8_t set;
        uint8_t written; /* since the last barrier for them */
        uint8_t layered;
    } rt;
    struct { /* conditional rendering */
        uint8_t mode;
        uint64_t addr;
    } cond;
    struct { /* the render pass, in frames that are not shown (unshown_leaves_out) */
        uint8_t drop;
        uint32_t gen;
        uint64_t key;
        uint64_t rt_key;
    } pass;
    O2nHeld held; /* state not sent yet (o2n/held.h) */
} NvnReplayState;

typedef struct NvnQueueHost {
    uint32_t used, flags;
    DkQueue q;
    DkCmdBuf cb;       /* the list being made */
    NvnReplayState rs; /* the state the game's commands have set up */
    uint64_t submits;
    uint64_t records;
    uint64_t draws;
    uint64_t skipped_draws;
    uint32_t scratch;  /* of the deko3d queue, for each warp */
    bool main;         /* it has the shader pack's graphics scratch */
    uint32_t in_error; /* seen at a submit; for nvnQueueGetError */
    uint8_t ev_wait;   /* waits for an event: bit 0 the list being made, 1 the last sent */
    struct {           /* diagnostics: the stretch of compute work */
        bool open;     /* some since the last barrier that waits for it */
        uint32_t bits; /* what barriers in it waited for */
        uint64_t keys[8]; /* the shaders in it */
        uint8_t nkeys;
    } compute;
} NvnQueueHost;

/* --- windows and presents -------------------------------------------------------------- */

typedef struct NvnWinHost {
    uint32_t    used;
    int32_t     ntex;
    uint32_t    tex[NVN_WINDOW_TEXTURES]; /* by slot */
    int32_t     next, interval; /* the texture taken next; the present interval asked for */
    int32_t     crop[4];        /* x, y, width, height; all 0: the whole texture */
    DkSwapchain sc;             /* on images in mem, made at the first present */
    DkMemBlock  mem;
    DkImage     images[NVN_SC_IMAGES_MAX]; /* room for what gpu_swapchain_images can ask for */
    uint32_t    nimg;
    int32_t     sc_interval; /* what the swapchain has now */
    uint32_t    img_w;
    uint32_t    img_h;
    uint32_t    width; /* the part of the images that is shown */
    uint32_t    height;
    uint64_t    presents; /* so far */
    int32_t     shown_interval;
    int32_t     shown_crop[4]; /* as they were at the present that is shown */
    uint32_t    present_seq[NVN_WINDOW_TEXTURES]; /* the number of each one's last present; 0: none */
} NvnWinHost;

/* NVN_SUBMIT_UNSHOWN, in a submit's flags: it is of a frame the present gate does
   not show. */
#define NVN_SUBMIT_UNSHOWN 1u
/* How a present goes on the display: held for `hold` refreshes, or as long as
   its frame's rate asks; and how many steps of the game the frame had. */
#define NVN_PRESENT_PACK(h, s)                                                                     \
    ((uint64_t)((uint32_t)(h) & 0xFFu) | ((uint64_t)((uint32_t)(s) & 0xFFu) << 8))
#define NVN_PRESENT_HOLD(a)  ((uint32_t)((a) & 0xFFu))
#define NVN_PRESENT_STEPS(a) ((uint32_t)(((a) >> 8) & 0xFFu))

/* The present gate: one frame in k is shown (nvn_dk.c chooses k, nvn.c counts).
   keep: the shaders whose passes run in all frames (present_gate_keep). */
typedef struct NvnGate {
    uint32_t k;
    uint32_t k_max; /* the most frames the game can skip, + 1 */
    uint32_t nkeep;
    uint64_t keep[O2N_PGATE_KEEP_MAX];
} NvnGate;

/* So far: groups that waited for a frame the game shows itself, and frames
   that were shown because the group was full. */
typedef struct NvnGateCounts {
    uint64_t waited, forced;
} NvnGateCounts;

/* Frames of several steps of the game (frame_steps): by their number of steps,
   and breaks in their row; and the limits in use. */
typedef struct NvnStepCounts {
    uint64_t by_k[O2N_PGATE_KMAX + 1u];
    uint64_t gaps;
    uint32_t k_min, k_max;
} NvnStepCounts;

/* Why frames had one step: the places the profile's code gave (32 bits with
   O2N_STEPS_ASK_ONE; 0: a free entry). */
#define NVN_STEP_PLACES 16u
typedef struct NvnOneStep {
    uint32_t place[NVN_STEP_PLACES], count[NVN_STEP_PLACES];
    uint32_t none, other; /* it gave none; one that has no entry */
    uint32_t hidden;      /* the present gate had begun them as not shown */
} NvnOneStep;

/* The GPU time of a frame, for the game's own resolution controller
   (scene_gpu_time) and the runtime's (scene_size live). */
typedef struct NvnGpuTime {
    uint64_t ns;       /* the time, 0: none yet (these three: service thread) */
    uint64_t of;       /* which present it is of */
    uint64_t next;     /* the number of the next present */
    uint32_t fps;      /* the fps limit it is for, 0: off */
    uint32_t aim;      /* scene_aim */
    uint64_t reads;    /* by the game's hook, with a time to give */
    uint64_t holds[2]; /* other times given in its place: after heavy, light frames */
} NvnGpuTime;

/* scene_size live: the size the game renders with. */
typedef struct NvnLive {
    _Alignas(8) uint64_t size; /* width, height << 32: the game's code reads both at once */
    uint64_t moves[2];         /* steps down, up */
    uint32_t on;               /* it can move */
} NvnLive;

/* The frame trace: events of the service thread, and how a count and a time
   go into one of an event's words. */
enum {
    NVN_FT_SV_ACQUIRE = 1, /* the wait for a swapchain image, and which */
    NVN_FT_SV_REPLAY,      /* a submit was replayed */
    NVN_FT_SV_CPU,         /* CPU time in it, waits for the ring */
    NVN_FT_SV_GPU,         /* lists given to the GPU, blocks made */
    NVN_FT_SV_LOAD,        /* shaders loaded, reads of the pack */
    NVN_FT_SV_FRAME   = 6
};
#define NVN_FT_NUS(n, us)       ((((uint32_t)(n) > 255u ? 255u : (uint32_t)(n)) << 24) | \
                                 ((uint32_t)(us) > 0xFFFFFFu ? 0xFFFFFFu : (uint32_t)(us)))

/* --- calls to the service thread ------------------------------------------------------ */

/* How long a call waits for that thread, and a sleep in a wait for the GPU. */
#define NVN_RPC_MS        20000u
#define NVN_WAIT_SLICE_NS 2000000ull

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

typedef struct NvnCall {
    uint32_t op;     /* NC_* */
    uint32_t result; /* what the service thread answers */
    uint64_t a[6];   /* numbers, in and out, as each op has them */
    const void *p[4]; /* what it reads of the caller's */
    void *out[2];
} NvnCall;

/* NC_SHADER_SEEN: the key of a shader, found before the game used it. */
typedef struct NvnPrekey {
    uint64_t cpu;
    uint32_t ncode;
    uint32_t c1a;
    uint64_t key;
} NvnPrekey;

/* One request of nvnMemoryPoolMapVirtual: size bytes of pool pslot (0: none,
   unmap) from poff on, shown at voff of the virtual pool. */
typedef struct NvnVmapReq {
    uint32_t pslot;         /* the physical pool, by slot */
    int32_t  storage_class; /* the page kind the game asks for */
    int64_t  poff, voff;
    uint64_t size;
} NvnVmapReq;

/* Calls that are queued, so that the game's thread need not wait: a ring of
   entries, and one for the control memory of their command lists. */
enum {
    NVN_POST_SLOTS = 64, /* this and the next: powers of 2, as the counts wrap */
    NVN_POST_CTL = 1 << 16, /* control entries */
    NVN_POST_HANDLES = 256, /* command lists of one submit */
    NVN_POST_PRESENTS_AHEAD = 2 /* presents that wait in it at a time */
};
typedef struct NvnPostEntry {
    NvnCall c;
    const uint64_t *handles;
    uint32_t ctl_end; /* the control ring is free up to here after it */
    uint32_t need;    /* the present that has to run first */
} NvnPostEntry;

typedef struct NvnPost {
    uint32_t lock;
    uint32_t on;
    uint32_t head;
    uint32_t tail;
    uint32_t presents_posted;
    uint32_t presents_run;
    uint32_t ctl_head;
    uint32_t ctl_tail;
    struct { /* for the log */
        uint64_t queued[5];     /* by kind (nvn.c post) */
        uint64_t not_queued;    /* calls that waited all the same; of those, submits */
        uint64_t too_long;      /* with a list too long to copy, */
        uint64_t broken;        /* one that does not read, */
        uint64_t no_room;       /* more than the ring can ever hold */
        uint64_t full_waits;    /* waits for room */
        uint64_t present_waits; /* waits as too many presents were in it */
        uint32_t presents_most; /* that were in it at once */
        uint32_t longest;       /* list, in pieces */
    } stat;
    NvnPostEntry e[NVN_POST_SLOTS];
    uint64_t ctl[NVN_POST_CTL];
} NvnPost;

/* --- what is shared ------------------------------------------------------------------- */

typedef struct NvnState {
    O2nSpin lock; /* taking a free slot in the tables */
    bool device_up;
    uint32_t origin; /* the NVN modes dev was made with */
    uint32_t depth;
    DkDevice dev;
    /* The game's objects by slot; textures and programs in blocks, NULL until used. */
    NvnPoolHost pools[NVN_MAX_POOLS]; /* up to pools_top were in use */
    uint32_t pools_top;
    NvnTexHost *tex[NVN_TEX_BLOCKS];
    NvnProgHost *prog[NVN_PROG_BLOCKS];
    uint32_t fences_published[NVN_MAX_QUEUES]; /* on each queue, for its syncs */
    NvnQueueHost queues[NVN_MAX_QUEUES];
    NvnSyncHost syncs[NVN_MAX_SYNCS];
    NvnWinHost wins[NVN_MAX_WINDOWS];
    /* For the log. */
    uint64_t pool_bytes;
    uint32_t programs;
    uint32_t unsupported[OP_COUNT];
} NvnState;

/* What the self-test at boot found out: 0 not tested, 1 works, 2 does not, 3 the
   test is at it; and force_noimage, a switch of its own. */
typedef struct NvnTested {
    uint8_t vpool;        /* virtual pools by page mapping, */
    uint8_t rekind;       /* with another page kind over a depth texture */
    uint8_t giveback;     /* memory given back under a pool */
    uint8_t ximg;         /* the runtime's own image mappings, */
    uint8_t ximg_offpage; /* also off a page boundary */
    uint8_t cut;          /* textures without their first levels, */
    uint8_t cut_cpu;      /* also in pools the CPU sees */
    uint8_t force_noimage;
} NvnTested;

/* Addresses that were not found at once: how many, how many of them by a walk
   over all pools, and the ticks it took. */
typedef struct NvnAddrStat {
    uint64_t slow, walks, ticks;
} NvnAddrStat;

extern NvnState g_nvn;
extern NvnPost g_nvn_post;
extern NvnTested g_nvn_tested;
extern bool g_nvn_present_game;      /* gpu_present_wait = game */
extern uint32_t g_nvn_vp_runs;       /* mapped or waiting runs of all virtual pools */

/* The registrations (nvn/descriptors.c), looked up with nvn_reg_find. */
extern uint16_t g_nvn_reg_tex_dir[NVN_REG_IDS >> NVN_REG_PAGE_BITS];
extern uint16_t g_nvn_reg_img_dir[NVN_REG_IDS >> NVN_REG_PAGE_BITS];
extern NvnRegEntry g_nvn_reg_tex[NVN_REG_TEX_PAGES * NVN_REG_PAGE];
extern NvnRegEntry g_nvn_reg_img[NVN_REG_IMG_PAGES * NVN_REG_PAGE];
extern NvnDummy g_nvn_dummy;

extern NvnFrameAhead g_nvn_fa;
extern NvnTimestamps g_nvn_ts;

extern NvnGate g_nvn_gate;
extern NvnGpuTime g_nvn_gpu_time;
extern NvnLive g_nvn_live;
extern O2nSpanSet g_nvn_gpu_spans;   /* the GPU blocks, tagged with their pools */

/* For the log. */
extern NvnCensus g_nvn_census[NVN_CENSUS_POOLS];
extern NvnTopGone g_nvn_top;
extern NvnTexelSite g_nvn_texel_sites[NVN_TEXEL_SITES];
extern uint64_t g_nvn_texel_sites_full;
extern NvnFeedStat g_nvn_feed;
extern NvnWaited g_nvn_waited;
extern NvnAddrStat g_nvn_addr;

/* --- look-ups ------------------------------------------------------------------------- */

static inline const NvnRegEntry *nvn_reg_find(bool image, uint32_t id) {
    if (id >= NVN_REG_IDS) return NULL;
    const uint16_t *dir = image ? g_nvn_reg_img_dir : g_nvn_reg_tex_dir;
    uint16_t pg = __atomic_load_n(&dir[id >> NVN_REG_PAGE_BITS], __ATOMIC_ACQUIRE);
    if (!pg) return NULL;
    const NvnRegEntry *tbl = image ? g_nvn_reg_img : g_nvn_reg_tex;
    const NvnRegEntry *e = &tbl[(uint32_t)(pg - 1u) * NVN_REG_PAGE + (id & (NVN_REG_PAGE - 1u))];
    return __atomic_load_n(&e->slot, __ATOMIC_ACQUIRE) ? e : NULL; /* the view is there with it */
}

static inline const NvnRegEntry *nvn_reg_find_image(uint32_t id) {
    const NvnRegEntry *const e = nvn_reg_find(true, id);
    return e ? e : nvn_reg_find(false, id); /* some games register it as a texture */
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

/* --- functions ------------------------------------------------------------------------ */

/* What the replay is to do for a record besides its commands, in one word that
   any thread may change: o2n_nvn_rx_put sets the flags of mask that are in
   bits and clears its others (nvn_dk/capture.c). */
#define RX_DIAG 1u  /* diagnostics: the destination-alpha watch, captures, the pass summary */
#define RX_FIRST 2u /* the game has registered its first image: the diagnostics start there */
#define RX_DD 4u    /* the draw dump wants all records (dd_record, dd_gated), */
#define RX_DD_VB 8u /* or, armed, only the vertex buffer bindings */
#define RX_FR 16u   /* the flight recorder keeps records: the log takes info lines */
void     o2n_nvn_rx_put(uint32_t mask, uint32_t bits);

/* When pictures reach the screen (nvn_fgpace.c), service thread. Measured while
   frame generation runs, and with picture_timing for every present of the game. */
void           o2n_fgpace_images(uint32_t n);      /* of the swapchain */
void           o2n_fgpace_drawn(DkCmdBuf cb);      /* behind the game's own frame */
void           o2n_fgpace_start(DkDevice dev);
void           o2n_fgpace_asked(void); /* a present of the game begins */
void           o2n_fgpace_picture(DkCmdBuf cb, bool generated); /* after its copy */
void           o2n_fgpace_hold(bool patient);      /* the next image is the game's behind a generated one:
                                               the display gets it a refresh after that one */
void           o2n_fgpace_hand_over(void); /* before anything else goes to the display */
void           o2n_fgpace_queued(void);
void           o2n_fgpace_break(void); /* a present without frame generation */
void           o2n_fgpace_log(bool split);
void           o2n_fgpace_turns_log(uint32_t turns); /* O2N_FG_TURNS_* of these frames */

/* The present gate, several steps a frame, the frame trace (nvn.c). */
bool     nvn_ft_active(void);
void     nvn_ft_service(uint32_t event, uint32_t a, uint32_t b);
bool     nvn_steps_on(void);
NvnStepCounts nvn_steps_counts(void);
void     nvn_steps_one_take(NvnOneStep *out); /* since the last call */
bool     nvn_pgate_on(void);
NvnGateCounts nvn_pgate_counts(void);

/* The service thread (nvn_dk.c), and deko3d objects made through it. */
uint32_t   o2n_nvn_service(void *call); /* runs an NvnCall, for o2n_gfx_run */
DkMemBlock o2n_nvn_memblock(const DkMemBlockMaker *maker);
void       o2n_nvn_queues_wait(void); /* until the game's queues are idle */
uint32_t   o2n_nvn_dk_errors(void); /* that deko3d has reported */
uint64_t   o2n_nvn_submits_all(void);
uint32_t   o2n_nvn_ts_mode(void);
/* Registers deko3d does not write (third_party/deko3d/o2n_dk_extra.cpp): the
   layers of a colour target, behind its bind, and a render condition. */
void       o2nCmdBufSetColorTargetLayer(DkCmdBuf cb, uint32_t id, uint32_t first, uint32_t count);
void       o2nCmdBufSetRenderCondition(DkCmdBuf cb, DkGpuAddr addr, uint32_t mode);
bool       o2n_dk_fence_semaphore(const DkFence *fence, volatile uint32_t **sem, uint32_t *value);

/* Which pool a GPU address is in, what was there, and lines about it. */
void o2n_nvn_gpu_span_add(uint32_t slot, uint64_t gpu, uint64_t bytes, uint64_t off);
void o2n_nvn_space_note(uint32_t kind, uint32_t slot, uint64_t gpu, uint64_t bytes, uint64_t maker);
void o2n_nvn_space_explain(void *cpu, uint32_t size);
void o2n_nvn_kind_log(uint64_t gpu);

/* Pools the CPU has cached, and the runtime's own image mappings. */
bool            o2n_nvn_pool_cpu_cached(uint32_t flags);
void            o2n_nvn_cached_pool_left(void);
bool            o2n_nvn_pool_gpu_uncached(uint32_t flags);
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

/* The upscaler (nvn_upscale.c): presents, the scene, the DLSS stand-in. The
   last two are asked first whether they are ready for a work. */
typedef struct NvnUpPicture {
    const DkImage *img;
    uint32_t format; /* NVN's */
    uint32_t w, h;
    O2nUpRect part; /* of it, that is read or drawn */
} NvnUpPicture;
typedef struct NvnUpWork {
    uint32_t mode; /* O2N_UP_* */
    bool fxaa;     /* first; not for presents */
    NvnUpPicture from, to; /* of a scene the same */
} NvnUpWork;
/* It waits for `before`, and `done` is signalled after it. */
typedef struct NvnUpFences {
    DkFence before, done;
} NvnUpFences;
bool o2n_up_wants(uint32_t mode, O2nUpRect src, O2nUpRect dst, uint32_t nvn_format);
bool o2n_up_present(const NvnUpWork *w, NvnUpFences *f);
bool o2n_up_scene_ready(const NvnUpWork *w);
bool o2n_up_scene(const NvnUpWork *w, NvnUpFences *f);
bool o2n_up_dlss_ready(const NvnUpWork *w);
bool o2n_up_dlss(const NvnUpWork *w, NvnUpFences *f);
void o2n_up_failed(void);
void o2n_up_fini(void);
void o2n_up_window_log(uint64_t frames);

/* Pool memory that goes back to the system, or already did. */
bool     o2n_nvn_may_drop(uint64_t addr);
bool     o2n_nvn_code_gone(uint64_t addr, uint64_t bytes);
void     o2n_nvn_code_told(uint64_t addr, uint32_t *given, uint64_t *stale);
bool     o2n_nvn_gb_out(uint64_t at);
uint64_t o2n_nvn_lost_zero(const uint8_t *mem, uint64_t bytes);
void     o2n_nvn_drop_check(uint32_t slot, uint32_t flags, const void *mem, uint64_t bytes);
bool     o2n_nvn_fin_drop_wanted(const NvnPoolHost *h);
void     o2n_nvn_nocpu_pool_gone(uint32_t slot);
void     o2n_nvn_nocpu_sweep(void);

/* Addresses and textures as the game's side sees them (nvn.c). */
int            o2n_nvn_gpu_pool(uint64_t gpu); /* a slot, 0 none, -1 not known */
const uint8_t *o2n_nvn_gpu_to_cpu(uint64_t gpu, uint64_t bytes);
void           o2n_nvn_block_size(uint32_t format, uint32_t *w, uint32_t *h);
bool           o2n_nvn_layout(const NvnTex *t, DkImageLayout *out);
/* The same without the levels that are left out (texture_size). */
bool           o2n_nvn_layout_cut(const NvnTex *t, DkImageLayout *out);
bool           o2n_nvn_view(uint32_t tex, const NvnView *v, DkImageView *out);
uint32_t       o2n_nvn_texture_size(void);
void           o2n_nvn_set_texture_size(uint32_t longest);
void           nvn_use_profile(const O2nNvnProfile *p);
bool           o2n_nvn_premap_offer(void); /* has the service thread time to map a new pool now */
/* For the reports. */
uint32_t       o2n_nvn_feed_pick(uint64_t *ticks); /* the sync waited for most since last asked */
bool           o2n_nvn_present_pacing(void);
void           o2n_nvn_shader_cache_stats(uint32_t *used, uint32_t *full);

/* A line the first time a place is reached, and then never. Its flag is not atomic: it is for
 * code that one thread runs. */
#define ONCE_WITH(LOG, ...)                                                                        \
    do {                                                                                           \
        static bool seen_;                                                                         \
        if (seen_)                                                                                 \
            break;                                                                                 \
        seen_ = true;                                                                              \
        LOG(__VA_ARGS__);                                                                          \
    } while (0)
